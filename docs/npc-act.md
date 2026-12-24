# The per-frame update of the NPCs on several cores (`mt_npc_act`)

`mt_npc_act 1` cuts `CAI_Stalker::UpdateCL` into phases (`src/xrGame/npc_act_core.h`, `npc_act.cpp`). Default 1 since 24 December (3 of 3 profile pairs with 200 NPCs: game thread 48.8 -> 37.8 ms).
Read `npc-update.md` first: it says what the update does. Paths are under `src/xrGame`.

| Phase | Threads | What | May read | May write |
|---|---|---|---|---|
| ahead | 2 to 8 | fire rays, obstacles in the way, physics objects near the next position | the world as the last frame left it | lists and answers of the one NPC |
| move | main, old order | weapon planner, shooting, scripts, path, physics, animation | everything | everything |
| look | 2 to 8 | where to look and aim, turning, ground under a foot that comes down | all NPCs, which have all moved | the one NPC, except its body matrix |
| commit | main, old order | body matrix, foot steps, recoil; the whole look of NPCs that may not run on a worker | everything | everything |

Monsters, the player, weapons and all other objects follow, in the old order. A weapon still comes after
the NPC that holds it. Threads: `CPU::ParallelThreads(8)`, that is the processors of the process, at most
8 and at most `-max-threads`; the main thread is one of them. `mt_npc_act_threads` changes the 8 (1 to 16). It waits at the end of both parallel phases.

## Every step: cost and place

Cost in ms per frame from `game/bench/prof/gamma-200f.txt` (150 against 50 NPCs, 73 ms frames, one run, all
switches off; 0.02 is one or two samples in a hundred frames). `CAI_Stalker::UpdateCL` is 5.05 in all.

| Step | ms | Reads / writes | Phase | Why |
|---|---|---|---|---|
| fire rays (`update_can_kill_info`), asked by the weapon planner and by aiming | 2.02 | static mesh, spatial tree, others' shapes / own answer | ahead | the largest part, and only reads |
| aiming and turning, without rays | 0.49 | others' positions, matrices, head bones / own angles, own matrix | look, matrix in commit | others read the matrix |
| - of it copying the list of all visible objects to find one | 0.22 | own list | removed, always | `feel_vision_sees` |
| obstacles in the way | 0.21 | spatial tree / own list | ahead | as `mt_npc_gather` |
| physics objects near the next position | 0.08 | spatial tree / own list | ahead | asked again in move if the path changed by 0.25 m |
| ground under the foot | 0.09 | static mesh, shapes / own material | look | |
| `TryPosition` | 0.48 | ODE bodies, contacts of the neighbours | move | one contact group and one list of hits for the world; NPCs push each other, so the order is the result |
| animation choice and new blends | 0.26 | own state / own blends, `::Random`, script callback | move | the random sequence is shared, end-of-animation calls reach planner and scripts. At most 0.2 to gain |
| weapon planner without rays | 0.41 | own / weapon state, fire, reload, item events, Lua | move | it is the moment of the shot |
| foot step script callback, sound, particles | 0.29 | / Lua, sounds, `::Random` | commit | Lua |
| `CGameObject::UpdateCL` | 0.13 | / spatial trees | move | exclusive lock: workers would wait for each other |
| `in_UpdateCL` | 0.10 | / IK, blends with callbacks | move | too small |
| rest (path, doors, eye matrix, calls) | 0.49 | | move | spread over small pieces; doors are shared |

Not NPC updates, and unchanged: weapons 0.85 (shots, sounds, misfire script), the player 0.46.

## Rules for look

- It writes nothing another NPC reads in look. The body matrix is such a thing, so `turn()` works out the angles
  and `turn_matrix()` follows in commit.
- No Lua, no `::Random`, no bone callbacks. `CSightManager::begin_on_worker` sends NPCs with several sight actions,
  looking over cover, or aiming with bones (smart covers) to commit.
- `CalculateBBox` writes into the model: `begin_on_worker` has it done before for the player as a target.

## Collision shapes

`CCF_Skeleton` works out its shapes at the first ray of a frame. Two workers could meet there: one went on with
the shapes of an earlier frame, so the answer depended on timing (also with `mt_fire_rays` alone).
`wait_for_bones(true)` makes the second wait during the parallel phases. Nothing there holds the bones of a skeleton
while it asks, so nobody can wait in a circle. `BuildTopLevel` took a running average twice when two threads came
at once; now once, always. Attachments made by scripts (`CCF_Attachment_Skeleton`) are as before.

## What is different with 1

- An NPC sees and aims at the others where they are after everybody moved; before, half of them had not moved yet.
- The fire line and the obstacles are those of the start of the frame.
- The shapes bullets are tested against are more often those of the start of the frame: up to one frame of walking.
- NPCs come before all other objects of the frame.

## Measuring

`ai_counters 1`: `level_objects` holds everything. `npc_ahead` and `npc_look`: how long the main thread is in the two
parallel phases. `npc_update` is move only then, and `npc_sight` the sum over all threads.

Test: `tests/npc_act/run.sh`.
