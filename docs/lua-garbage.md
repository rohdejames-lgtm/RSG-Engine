# Script garbage: who makes it, when it is collected

M = measured in the game, T = measured in the test world (`tests/luabind_gc`, Linux), C = computed, E = estimated.

## Who makes it (M)

LuaJIT takes a step for about every kilobyte allocated while a cycle runs, so the stack above a step tells who allocated, in
proportion to bytes. Profile `q-1-act` (200 NPCs, combo2), game thread, 5.31 ms of steps per frame:

| Engine side | share | what |
|---|---|---|
| `CEnemyManager::ask_script` (hearing 35.5, group 7.0) | 42.5% | "is this my enemy": two objects, two positions, one table |
| `CScriptEntity::process_sound_callbacks` | 24.3% | heard sounds: object, position; `obj:position()`, `npc:best_enemy()` |
| `CVisualMemoryManager::get_visible_value`, with the lookup of its function | 11.6% | two objects |
| script evaluators | 10.2% | objects, positions |
| binders of NPCs | 2.1% | |
| bullet tables | 1.3% | |
| all other | 8% | |

By kind: vectors 36%, game objects 33%, `alife()` 4%, tables, closures and strings of the scripts themselves 10%, the rest
steps charged to a string push or a function lookup right behind one of these. Five script lines make 59%:
`gamma_perf_hear:28`, `xr_danger:145`, `gamma_perf_enemy:551, 554, 555`.
A game object is 96 bytes, a vector 108 (C).

## Why collecting was so expensive (R, T)

- `lua_gc(LUA_GCSTEP)`, which the engine calls every frame (`lua_parallel_gc`), begins a new cycle as soon as the last one is
  over. LuaJIT's pause, "wait until the heap has doubled", never came. A cycle looks at everything that lives (about 53 MB
  after loading), for however little garbage.
- The game thread is the longest thread of these frames, so work after its end makes the frame longer all the same. Moving
  the steps behind the scripts alone gains nothing; fewer cycles do.

## `lua_gc_pace`

- **1**: a cycle begins when there is as much garbage as living memory (at least 8 MB, at most a quarter of the free arena of
  512 MB), and may take 64 MB more. Work is done after the scripts of a frame, 2 ms at most.
- **2**: also on another core, while the game thread is in the parallel loops of `mt_hearing` (2.2 ms a frame, M). Those loops
  run on several threads, so nothing in them can enter Lua. `lua_gc_beside.h` lends the state and takes it back: an offer
  nobody took is withdrawn, a running slice (about 10 us) is waited for, at worst the atomic phase, which the game thread
  had to do itself otherwise. Finalizers never run there. Not on fewer than 4 threads.

The parallel phases of `mt_npc_act` (about 0.3 ms each) are too short to be worth a second place.

Test world, 43 MB alive, 0.9 MB of garbage a frame, 1 ms of hearing (T; collector's part of the frame, us):

| | in scripts | after them | waited | together | most memory |
|---|---|---|---|---|---|
| as before | 3902 | 345 | | 4247 | 71 MB |
| 1 | 9 | 644 | | 653 | 173 MB |
| 2 | 0.4 | 69 | 35 | 104 | 150 MB |
| as before, `lua_object_cache 1` | 1163 | 248 | | 1411 | 73 MB |
| 1, `lua_object_cache 1` | 0.4 | 324 | | 325 | 141 MB |
| 2, `lua_object_cache 1` | 0 | 9 | 14 | 23 | 106 MB |

The first three rows are one run of 15,000 frames, the others of 1,500.

**Bound**: at most what lived after the last cycle, plus as much garbage, plus 64 MB; beyond that LuaJIT's own steps work
inside the scripts again, as without the switch. `pace` changes the level twice, dropping most of what lives without a full
collection, and fails if the heap goes above that or later levels need more than the first.

## Less garbage

- `npc:skip_fight_sounds(true)`: no sound callback while the NPC has a best enemy (`docs/script-help.md`). Always on in the
  add-on where the listeners are known; they return without a trace in that case.
- `npc:distance_to(other)`: the enemy question needs no vectors. 520 bytes a question become 304, with the object cache 112 (C).
- `lua_object_cache 1` also covers `alife()`. The add-on asks for `alife()` once a frame.

## Measuring

`ai_counters 1`: "script memory" gives KB a frame, KB in use, objects by kind and class, the script functions that make
most, cycles, the collector's time inside scripts and asked by the engine, and how much of the latter was on another core.
It costs time itself, so not in the runs whose frame time is compared.
