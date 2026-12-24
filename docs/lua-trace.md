# Compiled scripts that call the engine by themselves

M = measured, R = read from code, E = estimated.

## Why

LuaJIT compiles paths through a script ("traces"). It gives up at every C function, and with luabind already at the
lookup of the name. A script that asks an engine object anything is therefore interpreted, all of it, also its arithmetic.
Of the script time in the profiles d-1 to d-3 only 3 to 4 % (main thread) and 7 to 9 % (game thread) was compiled code (M).

## What is new

`lua_trace_engine_calls` (console):

| | |
|---|---|
| 0 | as before (default) |
| 1 | compiled code calls the functions of the table itself |
| 2 | the interpreter calls them as before; after each call the helper is asked the same, and the answers are compared and counted |

The table is in `src/xrGame/script_trace_calls.cpp`: 51 names (32 methods and 4 properties of `game_object`, x, y, z of
`vector`; `time_global()`, `time_continual()`, `time_delta`, `f_time_delta`, `frame` and `precache_frame` of `device()`; `playing()` of
sounds; `time_global` and four functions of `level`). Each has a **helper**, a small C++ function with
plain arguments and one answer. Above each stands what it reads. A list of names that look harmless and are not is there too
(`relation`, `has_info`, `weapon_strapped` ...).

A helper only has to know the usual case. In every other (object gone, wrong class, dead observer, no light record yet)
it answers "I do not know", the trace is left at the state before the call, and the interpreter makes the call as always,
with the same messages and errors.

## Why the results are the same

- **Who is called** is checked in the trace, not remembered: the object's class, that it has no own members, and the entry
  in the method table of the class. If a script replaces a method (`_g_patches.script` does) by any of the ways there are,
  the next run sees the new one. Nothing has to be thrown away and nobody has to report a change.
- **Functions are known by address**, not by name: a replaced or a script function is not in the table and is not called
  directly.
- **Only the game's Lua state** has a table. Script lanes and workers compile as before.
- **Dead objects:** `CScriptGameObject::live_object()` tests without a message what `object()` tests with one.
- Switching throws all traces away, between two frames (`CLevel::script_gc`).

With the switch on four limits of LuaJIT go up (maxtrace 1000 to 8000, maxmcode 512 to 16384 KB, maxirconst 500 to 2000,
maxside 100 to 200), because at a limit LuaJIT throws everything away and starts again. Off puts them back.

## A new name

1. Follow the function to its end in the C++. It must not write (also no value computed on demand, no reference count, no
   `shared_str` made), log, or run Lua. If in doubt, leave it out.
2. Write the helper, with `as<Class>(o)` for the object, and what it reads above it. Results: `number`, `yes_no`, `text`
   (only a text that stays). Arguments: the object, and one more: an object, a whole number or a text.
3. Add it in `opened()`. A name that is no engine function there is reported in the log and left alone.
4. Play with `lua_trace_engine_calls 2`. `lua_trace_stats` must show no line with "different".

`lua_trace_stats` with 1 on lists what stopped the compiler most often, by name: the next candidates.

## Windows x64

- LuaJIT makes the call as it does for its FFI: rcx, rdx, 32 bytes for the callee, result in xmm0 or rax (R).
- Compiled code has no unwind information. So no exception may leave a helper: `guarded` wraps each in `__try`, a fault
  becomes "I do not know" and is counted (`lua_trace_stats`: "faults caught"). It must be 0. The search for a handler begins at the innermost
  frame and ends at the helper, before it reaches compiled code (R).
- `lua_trace_selftest` (console) tries all of it in the running program, in a Lua state of its own: random scripts, all
  kinds of arguments and answers, and a helper that reads address 8. **Run it first in every new build.**

## Tests

`tests/engine_calls/run.sh`, a bit more than a minute:

- `random`: random scripts and events (objects destroyed, methods replaced and removed in four ways, own members, nil,
  wrong types, derived script classes, collections), transcript of 0 against 1 and 2, also with LuaJIT's asserts and
  the address and undefined behaviour sanitizers.
- `addon`: `get_visible_value`, `is_enemy`, the `on_enemy_eval` listeners and the line of fire check, of GAMMA and of the
  add-on "hear less", with engine objects behind luabind. Three sets of scripts.
- `modes`: switching while scripts exist, limits, a wrong helper is found, finalizers, coroutines, other states.
- `winabi`: the self test on Linux with LuaJIT and all C code built for the calling convention of Windows, and helpers that
  spoil everything a function may spoil there. Not covered: `__try`, that is what `lua_trace_selftest` is for.

## Speed (M)

`tests/engine_calls/bench.cpp`, ns per question with the call from C++, two runs. Cold: that much other memory touched
between two questions.

| | caches warm | 64 KB | 512 KB |
|---|---|---|---|
| visible value, 0 | 708, 721 | 939, 967 | 1584, 1671 |
| visible value, 1 | 266, 266 | 411, 424 | 792, 842 |
| smallest check, 0 | 127, 129 | 265, 262 | 579, 580 |
| smallest check, 1 | 81, 84 | 215, 200 | 452, 474 |

Switched off, against the tree before this change (0311117b), six runs each, caches warm: visible value 716 to 734
(before: 726 to 740), smallest check 121 to 123 (before: 124 to 129). So it costs nothing that can be measured.

This is the script and the calls, with engine functions that do next to nothing. What it brings in the game is not measured.

## Does it pay in the game?

Same scene, 0 and 1, `lua_trace_stats` and a profile each. At most 37.6 % of the script samples lie in functions of
which every engine name is in the table (from d-1 to d-3), so that is about the highest share this table can reach.

- `tools/prof/prof_report.py`, line "Scripts, all frames, ms per frame": "compiled" counts helpers called from compiled code too.
- `lua_trace_stats`: "engine calls compiled" must be in the hundreds or more, "all traces thrown away" must stand still after some minutes.
- **Stop** if compiled stays under 25 % of the script time, or interpreter + lookup + binding shrink by less than 7 %.

## Known limits

- LuaJIT 2.0.4 had faults in its compiler; the ones upstream has repaired are gone (docs/luajit-fixes.md). What compiled code
  and the interpreter do differently in every version is listed there too.
- `pairs` and `next` still end a trace, closures made in a loop and string joins too.
