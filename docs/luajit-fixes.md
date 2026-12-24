# LuaJIT 2.0.4 with the fixes that came after it

The engine's LuaJIT is the release 2.0.4 of May 2015. Upstream repaired its branch v2.0 until 2026. We merged that branch,
https://github.com/LuaJIT/LuaJIT, branch `v2.0`, commit `d7b8df8edd962bd5acb800c86be5ad88d407bd37`, into our copy (MIT licence, notice in
`luajit.h` and `COPYRIGHT`). It is always on: there is no switch, a program has one LuaJIT. `jit.version` still says 2.0.4.

## Why

`lua_trace_engine_calls` lets much more of the scripts be compiled, so faults of the compiler matter more. In 144,000 random
programs (`tests/luajit_fixes/random.lua`) 2.0.4 crashed in 10 of 12 processes and gave wrong results in others, most of
them around `string.sub` with a start behind the end. With the fixes: none. Endless recursion in compiled code could leave
2.0.4 hanging for ever; now it is an error message.

Before `lua_trace_engine_calls 1` may become a default, this merge has to be in. The fixes are not to be picked one by one: they
build on each other, and the random programs showed several faults at once. Those that matter most for compiled scripts here:
string.byte/sub/find (af9763a5, 89f268b3), select (1c6fd13d, 6ca58015, 92b89d00), variable arguments (e0388e6c, 2801500a, 62e362af and
others), new tables and their keys (d4c0c6e1, c7db8255, 9f452bbe, 7f9907b4, 1761fd2e, 64472364), exits patched in the wrong place
(73680a5f, f05280e4, e8ec6fe9), `__call` (d133d67c), stack overflow in compiled code (defe61a5, 811c5322, 86e7123b), keys lost by the
collector (046129db, de48d000).

## What stays as in 2.0.4 on purpose

Upstream also changed results. A mod that relies on the old one must not notice, so these stay, each with a comment in the code:

| What | 2.0.4 and here | upstream |
|---|---|---|
| `tonumber("-0")` | 0 | -0, shown as "-0" |
| `tonumber("1e2000000")`, exponents over a million | inf or 0 | nil |
| `math.ceil(-0.9)`, interpreter | 0 | -0 |
| `math.floor()`, `ceil()`, `min()`, `max()` without arguments, interpreter | takes what lies on the stack | error |
| `string.format("%c", 0)` | empty | a zero byte |
| `os.time{...}` for 1969-12-31 23:59:59 UTC and dates the C library refuses without `errno` | nil | -1 |
| `string.dump`: tables written in the source with values that are not constant | keys not written | keys written: other bytecode in 484 of 1174 scripts, other order of `pairs` after loading |
| text of a stack overflow | "file:line: stack overflow" | without file and line |

Not visible, but slower: upstream gives empty memory segments back after a collection. On Linux building 50,000 tables after
each collection then took 6 ms instead of 2.5 (fetching the memory again). `lj_alloc.c` keeps them, as 2.0.4 does. The
collector counts tables without a hash part a little smaller than before, so its steps do slightly more; `lua_gc_pace` goes by time
and does not notice.

The order of `pairs`, hashes of strings, the length of tables and the sizes of Lua's objects are the same in both.

What does differ from 2.0.4, all of it broken before: a table that lost a key after a collection (upstream 046129d, de48d00)
keeps it; `unpack` with limits as far apart as whole numbers go is an error (2.0.4 crashes); an error right after a compiled
piece of code now also calls the handler of `xpcall`; an error handler that runs out of stack itself gets "stack overflow"
without a position. One script of 1174 gets two registers exchanged.

## Known, and the same in every version

The compiler and the interpreter differ in: the sign of zero (`-(a - a)`), `string.sub` with fractional positions (the
interpreter cuts them off, compiled code rounds: `("abcdefgh"):sub(1.7, 3.6)` is "abc" or "bcd"), `math.max` and `min` with NaN, `bit.*` with
fractions or beyond 2^51.

## Test

`tests/luajit_fixes/run.sh`, about 20 seconds. `visible.txt` is the record of 2.0.4.

## The next merge

Merge upstream's newer state three-way against `d7b8df8e`, run the test, look at every line of `visible.txt` that differs.
The build needs nothing: no source file came or went, `gen_luajit_artifacts.bat` builds buildvm every time, and an old
`minilua.exe` writes the same `buildvm_arch.h`.
