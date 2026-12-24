# Splitting the main thread

What a frame is made of, who waits for whom, and what can run beside what. Labels: **M** measured,
**R** read from the code, **E** estimated from measured numbers.

Source of the measured numbers unless noted: one sampling profile (`game/bench/prof/first.prof`, one
sample per ms, 30 s, 4171 frames) of a fight of 52 NPCs, build `all`, `r2_mt_render 1`, Ryzen 9
5900X under Proton: 139 fps, mean frame 7.19 ms, median 6.28, 95% 13.79. It is one run, so differences of
a few hundredths of a ms mean nothing. No speed gain of anything built here has been measured yet.

## The answer in short

- The engine already has two "main threads": the main thread draws while GameThread does the AI,
  scripts and sound. The main thread waits 2.40 ms of 7.19 for it (M).
- The critical path is FrameMove, then GameThread, then the Lua collector. Drawing is mostly not on it.
- A render thread one frame behind would gain at most 0.28 ms (4%) now, 0.1 ms in frames over 10 ms (E).
- 57% of the path is Lua, 75% in slow frames. It has one state and cannot be split; it can be avoided
  (script workers, fewer calls) or made cheaper (luabind).
- For 200 NPCs the scheduler's work, 0.48 of a core now, becomes 1.8 cores or more (E). No arrangement
  of threads fixes that while the work is Lua on one thread.

## A. Timeline of a frame

`CRenderDevice::on_idle` in `xrEngine/device.cpp`, `GameThread` in `xrEngine/EngineThreading.cpp`.

### 1. Main thread, with nothing of the game or the drawing beside it

| Stage | ms (M) | Reads / writes | Lua |
|---|---|---|---|
| `FrameMove` in all | 1.42 | | 0.31 |
| - input | 0.07 | DirectInput, key callbacks | on keys |
| - `CGamePersistent::OnFrame`: environment, `UpdateRT` | 0.32 | weather; the actor's `shedule_Update` and binder | 0.26 |
| - `CObjectList::Update`: stalkers | 0.66 | see `npc-update.md` | little |
| - same: actor 0.13, weapons, monsters, grenades 0.10 | 0.23 | own state, physics, spatial tree | callbacks |
| - rest: bullets' results, network and game events, HUD | 0.14 | everything | conditions, 0.03 |
| destroy queue, matrices, starting tasks ("other") | 0.15 | models marked for deletion, camera | no |
| snapshot, script workers (`OnAfterFrameMove`) | off | reads all NPCs | no |

### 2. Beside each other

| Main thread | ms (M) | GameThread | ms (M) |
|---|---|---|---|
| drawing, running | 1.88 | scheduler (`ProcessStep`), with the collector's steps in it | 3.43 |
| drawing, waiting for its own tasks | 1.34 | sound (`CSoundRender_Core::update`) | 0.84 |
| | | `net_Update`: object states to the server | 0.22 |
| | | `seqParallel` (bullets, ALife, map, paths), sound events, physics, rest | 0.30 |
| **total** | **3.22** | **total** | **4.79** |

Beside both, on pool workers (R): bones, particles, rain, occlusion, grass, the render's own tasks.

### 3. The joins, in order (R; times M)

1. Inside the render: tasks for calculation, sun, rain, static scene, details: 1.34 ms of waiting.
2. Bones, then the particle task: too short to see.
3. GameThread: 2.40 ms together with 4.
4. `secondary_tasks`: GameThread's last act is to start `LuaGC` on a pool worker. It always does one step
   and goes on while the main thread draws. **After GameThread's last sample the main thread waited
   another 0.49 ms on average, 1.85 ms in frames of 12 ms and more** (M). That this is `LuaGC` is read
   from the code: the profile has no samples of pool workers. With `mt_game_thread 1` the two waits are
   separate in the code and `mt_frame_log` shows GameThread's own end, so it can be checked.

Locks both sides take (R): spatial tree (shared to ask, exclusive to move), `renderable_lock` of an
object, `UCalc_Mutex` of a skeleton, HUD and UI locks, wallmarks, model pool, string pool. GameThread
waited 0.02 ms a frame in all (M). Removing locks is not worth work now.

### 4. Critical path

`FrameMove 1.42 + other 0.15 + GameThread 4.79 + LuaGC 0.49 = 6.85 of 7.19 ms`. The main thread waits for the game
side in 66% of the frames and in 99% of those over 10 ms. What the path consists of:

| ms per frame (M) | whole path, all frames | GameThread and tail, frames of 12 ms and more | grows with |
|---|---|---|---|
| Lua: script evaluators | 0.68 | 1.26 | NPCs; friend in the line of fire: pairs |
| Lua: "is it visible" question | 0.51 | 0.95 | pairs, at most 128 per NPC |
| Lua: "is it an enemy" question | 0.44 | 0.90 | pairs, at most 128 per NPC |
| Lua: heard sounds | 0.33 | 0.79 | NPCs x sounds |
| Lua: binders (0.18 of it on the main thread, mostly the actor's) | 0.47 | 0.50 | NPCs |
| Lua: other | 0.12 | 0.12 | |
| Lua: collector inside those calls | 0.90 | 3.07 | garbage made |
| Lua: collector afterwards (see joins) | 0.49 | 1.85 | garbage made |
| **Lua in all** | **3.94 (57%)** | **9.44 (75%)** | |
| sound | 0.84 | 1.72 | sources |
| C++ in the scheduler: memory 0.15, sight 0.15, think and rest 0.13 | 0.43 | 0.79 | NPCs; memory: pairs |
| C++ object updates | 0.88 | in FrameMove | NPCs near the camera |
| net update | 0.22 | 0.26 | online objects |
| other C++ | 0.53 | 0.34 | |

### 5. What is inside the Lua calls

| ms per frame, GameThread (M) | all | 12 ms and more |
|---|---|---|
| luabind and the Lua API: finding members, choosing overloads, converting | 1.21 | 2.35 |
| interpreter | 0.56 | 1.16 |
| collector | 0.46 | 1.61 |
| engine functions behind the calls | 0.44 | 0.85 |

So engine answers worked out before the calls can save **at most 0.44 ms**, in fact less. The largest
single entries are LuaJIT's trace recorder 0.09 (it records and gives up; compiled code runs 0.02 ms),
`auto_load` 0.06 (use of an unknown global name asks whether there is a script of that name),
`CheckObjectVisibility` 0.04, `GetRelationType` 0.02, `alife_object` 0.02, `GetObjectByName` 0.02. The
way into and out of the engine costs almost three times what the engine does there. So fewer calls help
(one call that answers a whole question, as `npc_friend_in_fire_line` does), and a cache behind each
call does not.

## B. The options

### 1. Render thread one frame behind

Now `T = F + max(R, G)`; one frame behind `T = max(R, F + G)`. Worked out for each measured frame (E),
without the `LuaGC` tail and without the cost of copying state:

| The game side is ... | now | one behind | gain |
|---|---|---|---|
| as measured | 6.75 | 6.47 | 0.28 |
| without sound | 6.17 | 5.73 | 0.43 |
| and without Lua collection | 5.43 | 4.89 | 0.54 |
| and enemy and visible questions answered elsewhere | 4.96 | 4.15 | 0.81 |
| and script evaluators answered elsewhere | 4.77 | 3.70 | 1.07 |

It becomes worth building after the game side is cut, not before. It also adds a frame of input delay.
What the renderer reads live from the game (R), all of which needs a copy: camera, matrices, time and
frame number; environment; lights; bone matrices, also the previous ones; visibility and
`renderable_Render` of actor, NPCs, weapons, torches, cars and attachments; particles; rain; grass
benders; tracers; HUD hands and scope; PDA, UI and ImGui, which run Lua while drawing; wallmarks; post
effects and colour maps; deletion of models. NextRay's `r__mt_decouple` did this with about 900 lines in
77 files; its change log lists crashes and flicker from it.

### 2. All Lua work on one thread, everything else off it

With all C++ gone from F and G the frame would be 4.47 ms instead of 6.75 (E): the floor of any split
that leaves the scripts as they are. With all Lua gone and the C++ staying it would be 4.57.

### 3. `UpdateCL` in phases

Stalkers 0.66 ms. The parts that can be asked before, in parallel, exist as switches: obstacles ahead 0.10
(`mt_npc_gather`), fire rays 0.12 (`mt_fire_rays`). The other 0.43 ms is spread over physics characters
(ODE, one thread at a time), planners, weapon callbacks and sight. `UpdateCL` cannot run beside the
scheduler: both write the same NPCs, and scripts read any of them.

### 4. Fewer waits

`LuaGC` at the end, 0.49 and 1.85 ms. The render's own waits, 1.34 ms, count only in frames where drawing
is the longer side. Start of GameThread: no delay visible at one sample per ms; `mt_frame_log` has it.

### 5. Placement of threads

Built (`mt_ccd`). It changes cache misses, not the amount of work, so it can only be measured.

### 6. C++ parts out of the chain

| Part | ms at 52 (M) | Way | State |
|---|---|---|---|
| sound | 0.84 | own thread | other branch |
| net update | 0.22 | `mt_net_update` | built here |
| obstacles, fire rays | 0.22 | `mt_npc_gather`, `mt_fire_rays` | switches exist |
| sight queries | 0.15 | `ai_sense_batch` | switch exists |
| memory of seen objects (`add_visible_object`) | 0.13 | index instead of a search through up to 128 entries | not done |

All together at most 1.56 ms of 6.85 (E); without sound 0.72.

### 200 NPCs (E, until a profile of 200 exists)

The scheduler gives each NPC its turn by time, not by frame, so its cost is a load: 3.43 ms x 139 fps =
0.48 of a core at 52 NPCs. Object updates, net update and sound are per frame. Sound and the collector's
tail are taken as constant here, which is too kind.

| | 52 (M) | 200, pairs grow as NPCs do (x 3.85) | 200, everybody knows everybody (pairs x 14.8) |
|---|---|---|---|
| scheduler load, cores | 0.48 | 1.8 | 3.3 |
| - of it the two pair questions | 0.13 | 0.51 | 1.95 |
| per frame outside the scheduler, ms | 3.4 | 6.0 | 6.0 |

With `T = P / (1 - load)` the chain stays under 14.3 ms (70 fps) up to **about 80 NPCs** as it is: the mean, not
the 95%. For 200 at 70 fps the load on GameThread must fall below about 0.6, a third of today's cost per NPC.
In the kinder column (x 3.85):

| Rank | Option | Takes away at 200 | Load left |
|---|---|---|---|
| 1 | script workers for enemy and visible questions | 0.5 cores (1.95 in the other column) | 1.3 |
| 2 | evaluators, binders, sound callbacks: fewer calls, or workers | at most 0.7 | 0.6 |
| 3 | less garbage | at most 0.4, and the tail | 0.2 |
| 4 | cheaper luabind calls, for every script of every mod | part of 1.21 of each 3.43 ms | |
| 5 | C++ out of the chain (table above) | 0.15 cores, 2.5 ms a frame | |
| 6 | render thread one frame behind | nothing until 1 to 3 are done | |
| 7 | placement | unknown | |

`ai_priority` holds the frame time meanwhile by letting NPCs think later; it does not make the work less.

## C. What was built

All switches are 0 = as before until the game tests show a gain.

- **`mt_ccd`** 1 = main thread and GameThread on different L3 caches, 2 = on the same. Finds the caches itself. CPU
  sets where the system has them (a wish), else an affinity mask for the whole CCD. Does nothing on
  processors with one L3 cache beyond keeping both on it; fastest cores only on hybrids; the larger cache
  first on X3D.
- **`mt_game_thread`** 1 = GameThread on a thread of its own instead of a pool worker. Implied by `mt_ccd`.
- **`mt_frame_log`** 1 = table of the frame's stages every ten seconds.
- **`mt_net_update`** 1 to 64 = `CLevel::ClientSend` hands object states to their server entities directly, on up
  to so many threads (64 = all the pool has; 1 = without packets, but on one thread). Join: at the end of the
  update, by GameThread, which works along. Each object is written and read by one thread; an object reads
  only itself (a torch also its owner), an entity writes only itself. Entities that could be Lua classes are
  done afterwards by GameThread. Single player only. It can gain at most the 0.22 ms above, about 0.8 at
  200 NPCs (E).

### Testing

1. `mt_frame_log 1` in every run. Placement: nothing, `mt_game_thread 1`, `mt_ccd 1`, `mt_ccd 2`; compare the last two
   with the second, not only with the first.
2. `ai_counters 1` and `mt_net_update` 0, 1, 2, 4, 6, 8, 64: line `net_update`. If 1 is already as fast as 4, waking the
   threads eats the rest. Then save, load, change level, and check ammunition and condition of items.
3. Threads for the whole engine: `-max-threads`.

Without the game: `tests/thread_split/run.sh`, `tests/net_update/run.sh`, both also under ThreadSanitizer. They test
the thread logic with stand-ins, not the engine's own classes.
