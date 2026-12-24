#!/bin/sh
# ai_best_weapon_frame_cache 2 reports what 1 would have answered wrongly: the engine's own functions, cut out of ai_stalker_fire.cpp.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src/xrGame/ai/stalker
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$out"
tr -d '\r' < "$src/ai_stalker_fire.cpp" | sed -n '/^int g_ai_best_weapon_frame_cache/,/^void CAI_Stalker::update_best_item_info_impl/p' | sed '$d' > "$out/best_part.h"
tr -d '\r' < "$src/ai_stalker.h" | sed -n '/what was chosen then, only to compare with/,/} m_best_item_first;/p' > "$out/first_part.h"
grep -q 'compare_best_item_info' "$out/best_part.h" || { echo "the functions were not cut"; exit 1; }
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra best_weapon_frame_test.cpp -o test
./test
echo "tests/best_weapon_frame: ok"
