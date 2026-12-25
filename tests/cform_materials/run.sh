#!/bin/sh
# CLevel::Load_GameSpecific_CFORM as it is against the one with a search per triangle (62dbd7e6), on made-up material lists.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../..
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
part() { sed -n '/^struct translation_pair/,/^void CLevel::BlockCheatLoad/p' | sed '$d'; }
cat "$root/src/xrGame/Level_load.cpp" | part > "$out/now.h"
(cd "$root" && git show 62dbd7e6:src/xrGame/Level_load.cpp) | part > "$out/before.h"
grep -q xr_change_in_blocks "$out/now.h" && grep -q lower_bound "$out/before.h"
cp "$here/test.cpp" "$root/src/xrCore/block_ranges.h" "$out"
cp "$root/tests/level_tables/threads.h" "$out/_thread_types.h"
cd "$out"
${CXX:-g++} -std=c++17 -O2 -w -pthread test.cpp -o test
./test
