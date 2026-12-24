# The start of the frame (`CRenderDevice::FrameMove`)

The start runs on the main thread, with nothing beside it. After it, drawing and the game thread run side by side, so a
millisecond less here is a millisecond less per frame. M = measured, E = estimated from the profile and the code, not measured.
ms per frame: mean of `game/bench/prof/d-1-hear2`, `d-2-hear2`, `d-3-hear2` (200 NPCs, whole G.A.M.M.A., all switches of 24 December on).

## Order, and who needs what

| # | Block, in this order | M | Reads | Who needs it, and when |
|---|---|---|---|---|
| | the whole start | 6.35 | | |
| 1 | renderer, particle manager, application | under 0.05 | | |
| 2 | `CGamePersistent::OnFrame`: weather, then `CActor::shedule_Update` with all `actor_on_update` scripts | 1.48 | everything, where the last frame left it | weather: drawing. Scripts: 3 to 8 (they give orders to NPCs, spawn, hit, move markers) |
| 3 | input | 0.13 | Windows | the player, the windows |
| 4 | `BulletManager().CommitEvents`: hits, marks, sparks of the last frame's bullets | 0.41 | bones as they were at the hit | 5 (hits are sent as events), drawing (marks) |
| 5 | `ProcessGameEvents`, spawns | 0.18 | 2, 4 | 6: who is dead or hurt; Lua |
| 6 | `npc_act`: ahead 0.44, move 1.45, look 0.13, commit 0.12 | 2.23 | 2, 5, the others' places | 7: a weapon follows its owner; drawing: places, blends of the bones; game thread: places, enemies' places |
| 7 | other objects: weapons 0.29, the player with the camera 0.30, NPCs reached only through their weapon 0.17, fire points 0.10, grenades 0.08 | 1.03 | 6: the camera's body collides with NPCs, weapons read hands | drawing: camera. Game thread: bullets just fired |
| 8 | HUD 0.08, `level.add_call` conditions 0.10 | 0.18 | camera, 6, 7 | the windows; Lua |
| 9 | `CUIGameSP::OnFrame`: windows made by scripts | 0.66 | camera of 7, places of 6, what 2 noted | drawing (beside the game thread, so it must be ready) |

Rules that follow:

- **Lua.** 2 and 4 to 9 enter the main state, always on the main thread. The game thread starts after the start has ended, and only
  then enters it. Drawing does not, with one old exception: the end of an animation that the bones task is the first to notice
  (`CalculateBonesThread`). A task beside the start must not touch Lua, a script object, `::Random` or an object list: a script may
  change all of them at any moment. It gets a copy, made on the main thread between two blocks.
- **Camera.** It is final after `CActor::cam_Update` in 7, not before: what is seen cannot be worked out beside 2 to 6.
- **NPC places** are final after commit in 6, bones after the blends of 6.

## What can run beside the start

| Work | Needs nothing of the start? | |
|---|---|---|
| hearing: who hears which sound, with the rays (game thread, 1.31) | yes, from a copy of the places and sounds taken before 4 | done: `mt_hearing_ahead`, `hearing.md` |
| hearing: judging, giving out (2.9) | no: relations, memories, enemies, health and script answers are written by 2, 5 and 6 | stays |
| taking over the results of the sound task (0.06) | yes | done with `mt_hearing_ahead`, on the main thread |
| static visibility (drawing) | no: it needs the camera. From there 0.8 to 1.6 ms (E) of the start are left | possible: begin it after `ApplyDevice` in `CActor::cam_Update`, keep the camera with it, do it again if the matrix that is drawn differs (demo, car, fixed gun, pause). Nothing else of the start is read. In the renderer, not done here |
| physics step, `UpdateDeferred`, Lua collector on the main state | no: bodies, orders, the state itself | stays |
| the player before the NPCs, so that 3.5 ms (E) are left after the camera | changes the game: the camera collides with the NPCs of the last frame, and their fire rays see the player moved already | not done |

## Steps of NPCs and camera (`PHNearSearch.h`, always on)

A step (`CPHAICharacter::TryPosition`, 0.52) collides a body several times in a row, and each time asked the spatial tree for almost
the same box. Now one search, a little larger, serves all of them; each collision takes those of its own box, in the order of the
tree. The list is thrown away as soon as an object of the physics tree moves, comes or goes. Pairs whose boxes do not touch are left out before
`NearCallback`: ODE would do the same later. The same contacts in the same order, so the same places. E: 0.13 of the 0.52,
0.02 of the camera's collision, 0.07 while it is stuck.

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

## Left, and why

| | M | |
|---|---|---|
| player's scripts | 1.43 | 106 listeners. The HUD marker files take about 1.40 ms (M, own lines) of this and the next row together; nothing else is above 0.035. Add-on parts `hud_markers`, `marker_names`, `marker_prompts`, `marker_rest` (needs `game.hud_marker_sleep_far`) and `ended_markers`: the mod keeps every marker of the session on its callback lists, so this row grows with the time played. Which callback takes how long: "Scripts by caller" of `prof_report.py`. They read and write NPCs, so nothing that works on NPCs may run beside them |
| windows of scripts | 0.62 | the same marker files; the engine asks for a marker that is off the screen (`game.hud_marker_sleep`) or on it and too far away to show anything (`game.hud_marker_sleep_far`) |
| `TryPosition`, the rest | 0.39 (E) | NPCs push each other, one contact group for the world: the order is the result. Searching the tree in the phase before would save 0.08 (E) more |
| animation of the NPCs | 0.22 | about a microsecond per NPC in ten small pieces. In a parallel phase 0.15 less (E), but it draws from `::Random`, and ends of animations call the planner and Lua: other random choices, and each such NPC would have to be found and kept on the main thread |
| weapon planner | 0.30 | half of it is asking conditions: `ai_planner_answers` (branch audit-b) |
| marks on bodies | 0.26 | 0.17 is waiting for the workers, 0.09 the main thread's own share. If each mark were begun when it is noted, main would wait for the rest only. That needs a copy of the body's bones, as the start moves them. `SkeletonCustom.cpp` |
| weapons | 0.29 | shots: sounds, particles, recoil, Lua |
| camera's collision | 0.12 | up to 100 steps, their end is the place of the camera. `g_actor_camera_collision_mode` 1 or 2 asks a ray instead: another place |
| hits | 0.12 | a third is Lua |
| input | 0.13 | Wine's DirectInput |

`mt_npc_act_threads 16` instead of 8, one pair of profiles: ahead 0.35 instead of 0.46, `npc_act` 2.19 instead of 2.27 (M).

## Tests

`tests/near_search`, `tests/float_mode`, `tests/hearing` (`ahead`), `tests/ui_once/run.sh`, `tests/npc_act/run.sh`; `tests/wallmarks/run.sh`
(functions of the commit before against this tree, 1 to 8 threads, thread sanitizer; `time` for the cost of a mark).
