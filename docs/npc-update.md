# The per-frame update of an NPC

What `CAI_Stalker::UpdateCL` does, what may move to other cores and what was changed. Paths are
under `src/xrGame` unless they start with another folder. Nothing here was timed in the game; use
`ai_counters 1` (last section).

## Who is updated, and when

`CObjectList::Update` (`xrEngine/xr_object_list.cpp`) walks the "crows": objects that called
`MakeMeCrow` since the last frame. An object updates its parent first, so a weapon's update pulls in
the NPC that holds it. The loop is serial, on the main thread, and objects are destroyed after it.

`CObject::UpdateCL` asks for the next frame only within 30 m of the camera, or within 60 m if the
object was drawn. All other NPCs come back only when their `shedule_Update` makes them crows
(100-250 ms). So the engine already thins far NPCs; what is left is everybody within 30 m, seen or not.

## Stages of CAI_Stalker::UpdateCL, in order

| Stage | Reads | Writes | Lua? | Needed |
|---|---|---|---|---|
| `update_object_handler` (`ai_stalker.cpp`) | own planner, inventory, best weapon, `can_kill_*` rays | own planner; weapon state, fire, reload, item events | yes: best weapon, weapon callbacks | while acting with an item |
| danger running sound | own movement | own sound player | no | on change |
| `CCustomMonster::UpdateCL`: base classes | own transform | spatial tree (exclusive lock), particles, script attachments | attachments | when moved |
| sound player | bone positions | `Device.seqParallel` push without lock (`mtSoundPlayer`) | no | while sounding |
| `update_path`, `move_along_path` | own path, level graph, restrictions | own path and position | no | while walking |
| doors (`doors_manager.cpp`) | door tree | shared `m_nearest_doors`, door states | no | near doors; runs every frame for every stalker |
| static obstacles (`moving_objects_static.cpp`) | spatial tree, positions of physics objects | shared scratch lists, own query, may rebuild the path | no | while walking |
| `CMovementManager::move_along_path` | spatial tree (again only after 0.25 m) | physics character: `TryPosition`, `Calculate`, `SetPosition` | collision callbacks | while walking |
| grass benders | own position | shared bender list, `::Random` | no | every 10-35 frames |
| `SelectAnimation` | own state | own animation, `::Random` | yes: script animation callback | on change; tracks each frame |
| `eye_pp_s0`, transform | head bone, own position | own eye matrix, `XFORM` | no | each frame when moved |
| `in_UpdateCL` (`CharacterPhysicsSupport.cpp`) | physics shell | shell, IK tracks (the solve runs in the bones task) | no | dead, or seen and near |
| `sight().update`, `Exec_Look` | positions and bones of others, cover values | own head and body angles | no | each frame |
| `CStepManager::update` | own animation time | sounds, particles, `::Random` | yes: foot step callback | within 50 m |
| `weapon_shot_effector` | own state | own state | no | while shooting |

The NPC's weapon is an object of its own (`Weapon.cpp`, `WeaponMagazined.cpp`): it fires bullets,
calls Lua and pushes its sounds to `seqParallel` without a lock. `feel_touch_update` is not here but in
`shedule_Update`.

## Why the whole update stays serial

There is one Lua state, and three stages can enter it. ODE is not safe for two threads. The spatial
tree is written under an exclusive lock. `::Random` is one shared sequence. `seqParallel` is a plain
vector. An NPC later in the loop sees the new positions of those before it. A parallel loop would
need a lock around most of what it does.

Moved out already, by other work: vision (`ai_sense_batch`), fire rays (`mt_fire_rays`), bones and IK.

## What changed

### Always on, same results

- **`SetLessCoverLook`** (`sight_manager_target.cpp`) tries 37 or 61 directions, every frame, for an
  NPC looking out of cover or searching. The search depends only on the body and head yaw, the field
  of view, the largest turn and the cover values of one or two graph nodes, which never change. The
  last input is kept and compared bit by bit; the same input takes the stored angle.
- **`CPhysicObject::is_ai_obstacle`** looked its setting up in `system.ltx` by two strings, for every
  physics object around every walking NPC, every frame. It is now read when the object loads. The one
  difference: a script that rewrites `is_ai_obstacle` in `system_ini()` or reloads that file in
  mid-game no longer affects objects already loaded. No Anomaly or G.A.M.M.A. script names the setting.

### Switches, all 0 = as before

- **`ai_obstacle_clear_time`** (ms, 0-2000; try 300). A walking NPC looks for physics objects around
  the metre or so ahead of it every frame. With the switch it looks 2 m wider; if that is empty it
  does not look again until the time is over or it leaves the sphere. If something is there, the exact
  query runs each frame as before and the wide one is tried again after the time.
  Visible effect: an object thrown or spawned in its way is noticed up to that much later.
- **`mt_npc_gather`** (0/1). Gather: at the start of `CLevel::OnFrame`'s object update, before any task of
  the frame runs, the obstacle lists of all NPCs that looked last frame are filled by
  `xr_parallel_for`. Each worker writes the list of one NPC only and reads the spatial tree and
  settings, which nobody writes then. The main thread works along and waits at the end of the loop.
  Apply: the old serial update takes objects from its list, tests them against where they are *now*,
  and goes on in the old order. If the NPC has moved too far for its list it asks as before. The one
  difference: an object that comes more than 0.5 m closer, or appears, within the frame is seen a
  frame later. Fewer than 4 NPCs: no batch.
  With `ai_obstacle_clear_time` on, only NPCs among obstacles are left for it, so it may not pay for
  waking the threads; compare the two with the counters.
- **`ai_unseen_update_ms`** (0-100) and **`ai_unseen_update_dist`** (metres, default 10). A living NPC not
  drawn in the last frames, farther than the distance, without enemy or danger, without script or
  movement-controlling animation and not pushed by physics skips the whole update until that many ms
  have passed. The next one covers the time (`client_update_delta`, at most 100 ms, hence the limit).
  Visible effect: the shadow of an NPC outside the view may move in steps; foot step sounds and script
  animation callbacks come up to that much later. The NextRay fork thins
  updates in a similar way; no code was taken from it.

### Friend in the line of fire

`rx_ff.script` asks for each fighting NPC whether the actor or any online stalker is in its line of
fire: a Lua loop with some twenty engine calls and several new vectors for each friend it sees.
`npc_friend_in_fire_line(npc, enemy, actor, ids)` (`friend_fire_export.cpp`) gives the same answer in one
call. It tests the geometry first, then alive, relation and seen; none of these changes anything, so
the order does not matter for the answer. It reads bone positions when asked and keeps no per-frame
copy: that costs one name search and one matrix product per stalker, and a copy could differ from
what the script sees later in the frame. The add-on is `examples/friend_in_fire_line`.

## Left alone, and why

- **Doors.** Every stalker searches the door tree each frame, standing or not. The search prunes
  approximately, so a remembered "no door near" could not be proven to give the same answer. Look at
  `npc_doors` first.
- **The second spatial query** in `CMovementManager::move_along_path`: already only after 0.25 m.
- **Sight actions, animation choice:** they read positions the loop writes, use `::Random` or call Lua.
- **`aimers_weapon.cpp`** searches settings and bones by name every frame, but only in smart covers.
- **`seqParallel.push_back`**: safe while the update is serial; it needs a lock before anything here runs
  in parallel.
- **Monsters** get the counters only.

## Measuring

`ai_counters 1` writes calls and ms per frame to the log every ten seconds. Times include what is nested:
`level_objects` (all objects) > `npc_update` > `npc_handler`, `npc_move` (> `npc_doors`,
`npc_obstacles`), `npc_animation`, `npc_physics`, `npc_sight` (> `npc_cover_look`), `npc_steps`.
`npc_move` and `npc_animation` include monsters. `npc_gather` is the batch, outside `level_objects`.
`evaluator_script` holds the friend-in-fire question.

Tests: `tests/npc_update/run.sh`, `tests/friend_fire/run.sh`.

## The scheduled update (thinking): what was changed on branch xray-mt/think

Profile `gamma-200f` (200 NPCs, full GAMMA): 28.6 ms a frame in `CSheduler::UpdateDeferred`, 0.86 ms an update. About 20 ms
of it is inside script calls (evaluators 6.3, visibility 3.9, heard sounds 4.1, binder 3.9, enemy question 2.0). 1.9 ms is
engine work that depends on nothing the update's scripts do (vision). The rest (cover search 1.4, combat planner 0.8,
memory about 1.5) is engine work that reads what the scripts of the same update have just changed.

- Always on, same answers: the class of an object in view is asked from the object (`cast_entity_alive()` and the
  like) instead of a search through its class tree; `CAgentLocationManager::suitable` takes a member's combat bit from
  its place in the list instead of looking the member up for every cover point.
- `ai_think_ahead` (the same variable as `ai_sense_batch`, default 0): the parallel phase. What the updates of a frame
  only read runs for all NPCs due in that frame on 2 to 8 threads (by the processor and `-max-threads`), joined before
  the first update; `src/xrEngine/xrShedulerAhead.h`. Today that is vision: the frustum query and the rays. A query
  made ahead is used only if the update would look through the same matrix, bit by bit. Cover search, planners and
  memory are not in it: their inputs are written by the scripts of the same update, so work done ahead would be thrown
  away or give another answer.
- `ai_priority_think_share` (default 1 = as before): under overload NPC thinking gets what the rest of the frame leaves
  of `ai_priority_target_ms`, at least this share of it, and an NPC that has waited 0.9 s runs in any case. With 1 the
  thinking alone may fill a whole target frame.
- `ai_priority` when even the longest waits do not fit under the ceiling: the waits go on growing step by step, background
  first (`squeeze_steps` in `xrShedulerPriority.h`): idle, low, normal out of sight to 0.9 s, then normal on screen (and
  companions, and who fights the player without a place in a top tier) to 0.65 s, then high to 0.35 s; only then beyond a
  second. Nothing changes as long as the work fits.
- `level.scheduler_flush(true)` ends by itself after 20 s of game time (log: `scheduler_flush was still on`). It switches
  `ai_priority` and the batch limit off; the script takes it back by a time event, and in the profile `q-1-zones` it was
  still on in the fight: 11.1 fps, 79 updates a frame, none put off, all through `CSheduler::ProcessStep`.
- `ai_counters 1` also writes a line `* ai_priority, ... frames` every 10 s: updates a frame, put off, overdue, longest wait
  of each class, and whether the flush is on.
- `planner:replace_evaluator` (docs/script-help.md), used by the script add-on for the state manager's evaluators.

Tests: `tests/scheduler/run.sh` (1, 2, 3, 4, 6, 8 lanes with the thread sanitizer; the share rule with the real
scheduler), `tests/ai_think_share/run.sh` (plan with share 1 against the plan before, random sets).

## Thinking less (branch xray-mt/think-less)

`ai_evaluator_rules 1` answers script evaluators from rules the add-on gives (docs/script-help.md, "Answers without a call"). 1986 evaluator calls
a frame with 200 NPCs (`ai_counters 1`). A call from the engine into Lua is cheap by itself, about 0.1 us in `tests/answer_rules/run.sh bench`, as
much as a rule set with two fields; what is saved are the engine calls and objects of the function: "weapon as wanted"
0.46 us by the script, 0.30 us by rules, on Linux with warm caches. Not measured in the game yet.
The loop "is a friend in my line of fire" can be one engine call (same file, "A friend in the line of fire").

## The update's own cost (profile t-3-14, build combo6: 7.3 ms a frame for about 14 updates)

- Always on, same answers: touch tests, the relation of two objects, "am I in an anomaly" and the enemy score ask the object for its class
  (`cast_custom_zone()` and the like). The class-tree searches of the whole update were 0.39 ms a frame.
- `ai_best_weapon_frame_cache` (0): 1 chooses the best weapon at most once per frame and once more for the thinking update, not in every query;
  the choice was 0.50 ms a frame, 0.23 of it in the binder. What a script or the game changes in between without telling the engine
  counts from the next frame. 2 chooses in every query and compares with the first choice: `ai_compare 1`, lines `best_weapon` in logs/ai_compare_*.csv.
- `ai_visible_native` (0): the engine works out the script's visible value (docs/script-help.md, "The visible value"); that was 0.71 ms a frame
  in script lanes. Needs the script add-on. It goes before `lua_lanes`. 2 compares.

- What is left of the script evaluators (combo7, `ai_counters 1`, compare run at 20 fps, us a frame): the weapon choice `_g.update_best_weapon`
  1090 in 304 calls, `xrs_facer` 430 in 28, `rx_ff` "friend in the line" 386 in 30, `xr_meet` contact 314 in 32. In the profile c-3-rules
  0.47 of the 3.26 ms of all script evaluators is the weapon choice, asked by the rules themselves as `@weapon`: `ai_best_weapon_frame_cache`
  belongs with `ai_evaluator_rules`. For the facer the add-on has the setting `facer_near_only` (changes behaviour, off).

The saving of none of them has been measured in the game yet. Looked at and left alone: the `npc_on_update` listeners that only wait for a time (grok_nes,
grok_dynamic_despawner: 0.02 ms together); the rest of the binder's Lua is spread over many functions of 0.01 to 0.06 ms.
