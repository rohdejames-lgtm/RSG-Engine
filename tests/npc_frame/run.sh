#!/bin/sh
# Builds the NPC frame snapshot data with g++ and tests it, also under ThreadSanitizer.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$here"/../../src/xrGame/npc_frame.h "$out"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra npc_frame_test.cpp -o test -pthread
./test
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=thread -Wall npc_frame_test.cpp -o test_tsan -pthread
./test_tsan
