#!/bin/sh
# Builds the real ai_priority.cpp against stand-ins for the engine: facts, places, pins, hits, counters.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src="$here/../../src"
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
mkdir "$out/xrEngine" "$out/xrGame"
cp "$src/xrEngine/xrShedulerPriority.h" "$out/xrEngine"
cp "$src/xrGame/ai_priority.h" "$src/xrGame/ai_priority.cpp" "$here/stdafx.h" "$here/ai_priority_test.cpp" "$out/xrGame"
cd "$out/xrGame"
# Every other header is empty: the stand-ins are all in stdafx.h
sed -n 's/^#include "\(.*\)"/\1/p' ai_priority.cpp | while read -r header; do
	[ -e "$header" ] || { mkdir -p "$(dirname "$header")"; : > "$header"; }
done
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-parameter ai_priority_test.cpp ai_priority.cpp -o test
./test
