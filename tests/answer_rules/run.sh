#!/bin/sh
# With the tree's LuaJIT and luabind, and sanitizers:
#   answer_rules_test: every answer of script_answer_rules.h against the same condition run as Lua code
#   evaluator_answers_test: evaluator_answers.cpp and script_property_evaluator_wrapper.cpp themselves, the engine around them
#   replaced by engine.h, with evaluators written in Lua
# bench: nanoseconds per answer and per call of the script, optimised build
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/../../src/xrGame" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
export ASAN_OPTIONS=detect_leaks=0 JOBS=${JOBS:-3} TESTS="$out/files"
mkdir "$TESTS" "$out/luabind_calls"
cp "$here/../luabind_calls/game.h" "$out/luabind_calls/"
real="evaluator_answers.cpp evaluator_answers.h script_answer_rules.h script_own_ref.h script_property_evaluator_wrapper.cpp
	script_property_evaluator_wrapper.h script_property_evaluator_wrapper_inline.h"
for f in $real; do cp "$src/$f" "$TESTS/"; done
cp "$here"/*.cpp "$here"/*.h "$TESTS/"
for f in $(cd "$TESTS" && sed -n 's/^#include "\([^"]*\)".*/\1/p' evaluator_answers.cpp script_property_evaluator_wrapper.cpp script_property_evaluator_wrapper.h); do
	[ -f "$TESTS/$f" ] && continue
	mkdir -p "$TESTS/$(dirname "$f")"
	printf '#pragma once\n#include <engine.h>\n' > "$TESTS/$f"
done
export CPATH="$TESTS"
tests="answer_rules_test.cpp evaluator_answers_test.cpp"
if [ "$1" = bench ]; then
	"$here/../luabind_calls/build.sh" "$out/fast" $tests
	for t in $tests; do "$out/fast/${t%.cpp}" bench; done
	exit
fi
LJFLAGS="-DLUA_USE_ASSERT" LBFLAGS="-O1 -fsanitize=address,undefined -fno-sanitize=vptr -fno-sanitize-recover=undefined" \
	"$here/../luabind_calls/build.sh" "$out/checked" $tests
for t in $tests; do "$out/checked/${t%.cpp}"; done
echo "tests/answer_rules: ok"
