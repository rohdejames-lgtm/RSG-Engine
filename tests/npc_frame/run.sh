#!/bin/sh
# Builds the NPC frame snapshot data with g++ and tests it, also under ThreadSanitizer.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$here"/../../src/xrGame/npc_frame.h "$here"/../../src/xrGame/npc_frame_parts.h "$out"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra npc_frame_test.cpp -o test -pthread
./test
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=thread -Wall npc_frame_test.cpp -o test_tsan -pthread
./test_tsan

${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra parts_test.cpp -o parts -pthread
./parts
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=thread -Wall parts_test.cpp -o parts_tsan -pthread
./parts_tsan threads
# How long the parts without the engine's own reads take (information only)
${CXX:-g++} -std=c++17 -O2 parts_test.cpp -o parts_time -pthread
./parts_time time
