# Cost of calls between scripts and the engine

M = measured, R = read from code, E = estimated.

## Where the time went (M)

`first.prof` with `builds/all`, 52 NPCs, game thread, below the scheduler, without collector and engine functions.
ms per frame. The function named is the nearest one on the stack, so C library and Lua API time is with its caller.

| | all frames | 12 ms and more |
|---|---|---|
| `lj_meta_tget`, `lj_tab_get` called by the interpreter (metamethod, script table to `_G`) | 0.213 | 0.441 |
| objects made: converters, allocator (branch lua-gc) | 0.182 | 0.328 |
| member lookup on engine objects (`gettable`) | 0.166 | 0.320 |
| member lookup on objects of script classes (`lua_class_gettable`) | 0.148 | 0.241 |
| `function_dispatcher` itself | 0.120 | 0.246 |
| enum values (`static_class_gettable`) | 0.107 | 0.228 |
| trace recorder, nearly all of it the exception with which it gives up at a C function | 0.066 | 0.115 |
| `convert_to`, `implicit_cast` | 0.061 | 0.105 |
| `auto_load` with what it calls | 0.049 | |
| `do_call_member_selection` | 0.044 | 0.090 |
| `is_class_object`, matching | 0.038 | 0.056 |
| `weak_ref::get` | 0.019 | 0.046 |
| other | 0.187 | 0.369 |

The samples inside `function_dispatcher` sit on four loads: closure, method, overload list, function. These are cache
misses, not instructions.

## What was changed (always on)

- **Lookup without a call.** `lj_meta_tget` knows the three `__index` functions of luabind and `auto_load`
  (`luaJIT_setindex`). It asks luabind which tables they would search and searches them itself, by string address.
  Properties and enum values got Lua tables of their own instead of a `std::map` with `strcmp`. Whatever is unusual
  (`__ok`, key not a string, table with a metatable, call hook set) still calls the function.
- **The trace recorder** gives up at the lookup instead of at the C function behind it. Same reason, same penalty.
- **Direct calls.** The closure of a method with one overload points to a copy of its function in one cache line.
- **Casts remembered** per class (4 answers); holder types are compared only for classes that have a holder.
- **`is_class_object`** reads the mark by string address; **`weak_ref::get`** by registry number.
- **`auto_load`** keeps names without a script in a table of the Lua state, emptied in `CScriptEngine::unload`.
- **Penalty slots** of LuaJIT: 2048 instead of 64. With more than 64 functions that cannot be compiled each lost its slot
  before it was given up for good, so one of 73 calls started a recording, for ever.

`lua_trace_stats` in the console prints the counts of the trace recorder with the reasons to give up.

## Tests

`tests/luabind_calls/run.sh`: results and errors against `same.expected` (recorded before the change).
`tests/luabind_calls/bench.sh <older tree>`: nanoseconds per call, two trees side by side.
`tests/luabind_calls/patches.sh <older tree> <script folders>`: loads all real scripts with stand-ins for the engine's
classes, reads, patches and calls every member of every script class, and compares the output of two trees.

## From the review

- References made in a coroutine are released through the state of the finalizer, not through the coroutine, which can be
  gone (older fault; the new tables of a class would have made it more likely).
- A freed function takes its penalties with it. With 2048 slots the next function at its address inherited them.
- `buildvm.exe` is built every time. The sizes of `global_State` and `jit_State` are compiled into it.
- GAMMA's `_g_patches.script` replaces `__index` of `_G` by a Lua function that calls `auto_load`. The shortcut for unknown
  globals does not apply there, only the table of absent names is filled.
