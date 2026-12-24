#!/bin/sh
# bench.sh: time per call of the evaluators, script against engine, with an optimised LuaJIT and luabind
set -e
here=$(cd "$(dirname "$0")" && pwd)
game=${GAME:-"$here/../../../game"}
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
JOBS=${JOBS:-2} TESTS="$here" "$here/../luabind_calls/build.sh" "$out" evaluators_test.cpp
"$out/evaluators_test" "${MERGED:-"$(ls -td "$game"/test-*-full | head -1)/gamedata/scripts"}" "${BASE:-"$game/unpacked/scripts"}" bench
