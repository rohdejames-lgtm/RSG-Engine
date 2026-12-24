#!/bin/sh
# lua_trace_engine_calls: scripts give the same results with calls of the engine out of compiled code as without, for
# random scripts and events, normal and with LuaJIT's asserts and sanitizers; the switch; the scripts of the add-on "hear
# less" and of GAMMA, if they are there; the self test of the game, here and with the calling convention of Windows.
# About two minutes.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
export ASAN_OPTIONS=detect_leaks=0 TESTS="$here"
"$here/../luabind_calls/build.sh" "$out/fast" random.cpp modes.cpp selftest.cpp addon.cpp
"$out/fast/modes" | tail -1
"$out/fast/selftest"
"$out/fast/random" 1 60 2000
"$here/addon.sh" "$out/fast/addon" 1 4 40
LJFLAGS="-DLUA_USE_ASSERT" LBFLAGS="-O1 -fsanitize=address,undefined -fno-sanitize=vptr -fno-sanitize-recover=undefined" \
  "$here/../luabind_calls/build.sh" "$out/checked" random.cpp modes.cpp selftest.cpp addon.cpp
"$out/checked/modes" | tail -1
"$out/checked/selftest"
"$out/checked/random" 500 12 1500
"$here/addon.sh" "$out/checked/addon" 101 1 20
"$here/winabi.sh" "$out/win"
"$out/win/winabi"
echo "tests/engine_calls: ok"
