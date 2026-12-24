# FrameMove in fights of 200 NPCs

`CRenderDevice::FrameMove` runs on the main thread before drawing and before the game thread, so it counts fully.
M = measured, E = estimated, R = read. ms per frame, profiles `game/bench/prof/q-1-act.prof` / `q-2-act.prof` (build combo2,
`mt_npc_act 1`, `mt_hearing 1`; frames 46.0 / 51.6 ms). A row of 0.05 is one sample in twenty frames.

| Block | M | What was done |
|---|---|---|
| FrameMove | 8.14 / 10.20 | |
| script dialogs (markers), first of two updates | 0.60 / 1.06 | dropped with `ui_script_dialogs_once 1` |
| script dialogs, second update | 0.42 / 0.87 | stays: it is what is drawn |
| marks of bullets on bodies | 0.76 / 0.83 | vertices skinned once (always on); all marks of a frame on several cores (`mt_wallmarks 1`) |
| `actor_on_update` listeners in Lua | 1.62 / 2.24 | list below; a second step, in the add-on |
| NPCs, parallel phases ahead and look | 0.58 / 0.71 | more threads: `mt_npc_act_threads` |
| NPCs, ordered phase | 1.50 / 1.68 | left, see below |
| NPCs reached only through their weapon, outside the phases | 0.23 / 0.20 | left: at most a third of it is rays and looking |
| weapons, player, grenades | 0.86 / 1.12 | left: shots, sounds, Lua |
| hits (`ProcessGameEvents`) | 0.36 / 0.34 | left: a third is Lua, the rest danger places and weapon choice |
| particles of shots and impacts | 0.19 / 0.17 | left: actions are read anew for every effect, a pool could save part of it |
| foot step callback in Lua | 0.15 / 0.15 | left: one listener, `z_npc_footsteps` |
| `level.add_call` conditions in Lua | 0.13 / 0.12 | left |
| input | 0.14 / 0.17 | left: 0.10 is Wine's DirectInput |

## Script dialogs (`ui_script_dialogs_once`)

`CUIGameSP::OnFrame` runs twice a frame: from `CHUDManager::OnFrame` and, last of nearly everything, from `Device.seqFrame`
(`hud_frequent_updates 1`, the default). Upstream took the second one away once and put it back for compatibility, so
`hud_frequent_updates 0` exists; it needs a new level and takes the update away from dialogs while the HUD is hidden.
With `ui_script_dialogs_once 1` the first of the two leaves out dialogs whose `Update` is Lua. The engine's own windows
keep both: some of them count time per update (sound of the zone detector, inertia of bars) and would run at half speed.

What is drawn is the state after the second update in both cases. A dialog that another one opens during its update is
updated once more before it is drawn, as before. What differs: a script that counts its updates instead of time counts
half as fast (a text search found none among the 69 `Update` functions of the G.A.M.M.A. scripts that are drawn over the game; the one
in `ui_main_menu` belongs to the main menu, which has one update). An engine bar with inertia inside a script dialog moves at
half the speed. With `mt_ui 1` nothing changes.

Always on: `CHUDManager` remembers whether it has put the interface into `seqFrame`. Before, `hud_frequent_updates 0` typed
during a level left a deleted interface in the list.

## Marks on bodies

A bullet that hits a body looks for the triangle it met and collects the triangles under the mark. Every triangle was
skinned on its own, up to four bones for each of three vertices, although neighbours share them.

- **`SkinnedVertexCache.h`, always on.** Within the faces of one bone a vertex is worked out once. A face is written down
  only when it lies under the mark. Same functions on the same numbers: same bits in the test. Foot IK and the exact hit
  test use the same search.
- **`mt_wallmarks 1`.** `CBulletManager::CommitEvents` notes the marks down and after its last event works them out on up to 8
  threads, the main thread among them; it waits there. Workers read models and write only their own mark. The marks are then
  added in the order of the hits. Nothing is left open when `CommitEvents` ends, long before `CWallmarksEngine::Render`.
  `ClearWallmarks` (model deleted, reused) also drops marks still noted down.
  Different: the random angle is drawn at the hit, also by a ray that then misses the mesh. A script that moves the bones
  of a body inside `bullet_on_impact` moves them before the mark is made. Not for DirectX 9: vertex buffers.

## The ordered phase of the NPCs

`TryPosition` 0.48 / 0.54: one ODE contact group and one result list for the world, and NPCs push each other, so the order is
the result. Two of its three searches ask the same box; remembering the first would save about 0.05 (E) and needs a counter
of changes in the spatial tree: not worth it. Weapon planner 0.32 / 0.35, animation 0.25 / 0.25, `in_UpdateCL` 0.11 / 0.10:
as in `npc-act.md`.

## Actor listeners

The profile counts Lua lines for the whole capture, not per thread, so these are sums per file; the split of the marker
files between dialogs and `actor_on_update` is the difference to the dialogs' own time (E). 106 script files listen.

| Files | ms, q-1 / q-2 |
|---|---|
| marker family: `utils_catspaw_hudmarks`, `ui_hud_dotmarks`, `utils_catspaw_common`: all | 1.60 / 2.88 |
| - of it below `actor_on_update` (E) | 0.6 / 1.1 |
| `zzz_player_injuries` | 0.06 / 0.05 |
| `arszi_psy` | 0.05 / 0.05 |
| `drx_da_main` | 0.04 / 0.03 |
| `dynamic_news_manager`, `tasks_mirage`, `actor_effects`, `liz_inertia_expanded`, `perk_based_artefacts` | 0.02 to 0.04 each |
| `bind_campfire`, `grok_dynamic_despawner`, `bed_bugs`, `ssfx_wetness`, `fluid_aim`, `ui_sidhud_mcm` | 0.01 to 0.02 each |
| the others, and the way through luabind and `SendScriptCallback` | the rest |

Second step (add-on): each marker is updated three times a frame, twice as a dialog and once from its own
`actor_on_update`, whose interval of 15 ms is shorter than a frame. The third is superfluous while the marker is drawn as a dialog.

## Tests

`tests/wallmarks/run.sh` (functions of the commit before against this tree, 1 to 8 threads, thread sanitizer; `time` for the
cost of a mark), `tests/ui_once/run.sh`, `tests/npc_act/run.sh`.

## Markers, second step

Profile `t-3-14` (combo6, one run, 25.8 ms frames, FrameMove 7.9). The marker family is the largest part of the 3.2 ms of Lua. Lua lines count both threads, so
these are sums per function (M): `marker_core_update_loop` 0.20, the chain from `marker_is_offscreen` to `world_to_ui` about 0.5, `HUDMarkerManager.Update` 0.12,
`import_metatable` (names of other scripts) 0.25, `InteractPrompt.actor_on_update` 0.12 and what it calls about 0.2.

- Add-on part `hud_markers`: one update per marker and frame, not two; `game.hud_marker_point` (this engine, `level_script.cpp`) answers "is it on the screen" in one call.
- Add-on part `marker_names`: a name of another script in one function call.
- Left: `InteractPrompt`, one listener per prompt, hidden ones too. It moves animations, tutorials and door hints on; what a skipped call would miss is spread over 20 functions.
- Left: the player's camera, 0.56. `collide_camera` pushes the camera body out of what it touches in up to 100 physics steps. The steps are the result, and the
  weapon and the view need it in the same frame. `g_actor_camera_collision_mode` 1 or 2 finds the place without steps, but it is another place: a choice for the player.
