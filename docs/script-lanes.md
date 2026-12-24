# Script lanes (`lua_lanes`)

Console: `lua_lanes 0` off (default until the game tests), `1` lanes answer, `2` the scripts answer and every
lane answer is held against the script's (`ai_compare 1` writes the differences to its csv). Numbers:
`lua_workers_dump`.

## What it is

A lane is a Lua state of the engine's own (no JIT, so every thread count gives the same bits). A lane file,
`gamedata\scripts_lanes\<name>.lua`, holds a copy of one hot script function. The engine asks it **at the
moment it needs the answer, on the thread that needs it**: nothing is prepared ahead, there is no snapshot
and no age. The game's Lua state is not entered.

- What the function reads from the engine it asks through accessor functions (`alive`, `see`, `memory_time`,
  `threshold`, `luminocity`, `torch`, `time`): plain engine reads for the pair in question.
- What it reads from other scripts, the game's scripts publish once a frame (`lua_lanes.on_sync`, called from
  `CLevel::OnAfterFrameMove`): numbers per object (`fact`), per frame (`frame`), and the tables the function
  itself writes (`reg`). Only changes are told.
- What it writes comes back with the answer. `commit` on the game thread, in the order the script would have
  been asked, makes it count; luabind puts it into the scripts' tables in front of the next call into the
  game's Lua state (`luabind::detail::pcall_before`).
- luabind has one `pcall_before` for all Lua states, and the renderer's shader scripts (`ResourceManager_Scripting.cpp`)
  have a state of their own. A shader made while answers wait must leave them alone (`script_side::lives_in`): writing
  into that state ended the lanes with "attempt to call a nil value".
- No answer (a fact missing, a table this copy does not understand, the function gave up): the script is
  called as before. What it may have written is "unknown" for the lanes until the next sync, and answers that
  depend on it are refused.

The mod keeps the last word: the game side (`zzzzzzzzzzz_gamma_perf_lanes.script` of the add-on) switches a
kind on only while the function in place is the version the lane is a copy of (fingerprint) or the add-on's
own replacement of it. Wrapped or unknown: `kind_on(false)`, the script runs.

## What counts one frame late

Changes other scripts make to what the function reads (for `visible`: an NPC gets marked by a hit, a scheme
changes to guard, settings, outfit numbers) reach the lanes at the next sync. The function's own tables
(`vision_memory`, `actor_marked`) are exact.

## Files

- `src/xrGame/script_workers_lanes_core.h`: the lane set, engine-free.
- `src/xrGame/script_workers_lanes_api.h`: the table `lua_lanes` for the game's scripts, engine-free.
- `src/xrGame/script_workers_lanes.{h,cpp}`: engine side: console variable, files, accessors, kind `visible`,
  compare mode, lifetime (called from `script_workers.cpp`).
- `docs/patches/script-lanes-visible-hook.patch`: the call site in `visual_memory_manager.cpp`.
- Tests: `tests/script_lanes/run.sh` (lane set and engine side, ASan+UBSan and TSan, 1 to 8 threads);
  in the add-on `tests/equality/lanes.sh` (the real `visible.lua` against the real scripts);
  `tests/script_lanes/bench.sh <lane file>` (cost of a question).

## Asking from a phase on several threads

`script_workers::lanes::visible_ask(..., answer, &row)` on any thread while no script runs: all questions of
one observer in their old order by one thread with one `row`. Later on the game thread, in the old order:
`commit(answer, value)`; false means "call the script" (everything needed for that has been done). The answers
are the same for every thread count. Before this is used from a phase: `accessor_luminocity` calls
`renderable_ROS()`, which creates the object's light record on first use, and `get_luminocity()` of the
renderer; `visible_now` and `memory_time` read the observer's own memory only.

## A new kind

A lane file returns `{ kind = "name", version = n, judge = function(observer_id, target_id, ...) ... end,
miss_regs = {...}, miss_keys = {...} }` and gets the lane API as `...` (see the head of
`script_workers_lanes_core.h`). The engine side needs an ask function like `ask_visible` and accessors for what
the function reads; the game side a sync function that publishes what it reads from scripts.
