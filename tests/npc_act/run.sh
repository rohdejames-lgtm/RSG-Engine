#!/bin/sh
# Builds the phases of mt_npc_act and the pieces of the engine they use with g++ and tests them against the old code
# with 1, 2, 3, 4, 6 and 8 threads, under Address, UndefinedBehavior and ThreadSanitizer.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$src/xrGame/npc_act_core.h" "$out"
# From the engine as it is: a function from its first line to the closing brace of the same depth
sed -n '/^\t\tvoid feel_vision_get(/,/^\t\t}/p;/^\t\tbool feel_vision_sees(/,/^\t\t}/p' "$src/xrEngine/Feel_Vision.h" | tr -d '\r' > "$out/vision_part.h"
sed -n '/^bool CStepManager::step_due/,/^}/p' "$src/xrGame/step_manager.cpp" | tr -d '\r' > "$out/step_part.h"
grep -q feel_vision_sees "$out/vision_part.h" && grep -q step_due "$out/step_part.h"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra npc_act_test.cpp -o test -pthread
./test
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=thread -Wall npc_act_test.cpp -o test_tsan -pthread
./test_tsan short
