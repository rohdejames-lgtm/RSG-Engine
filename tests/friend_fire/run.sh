#!/bin/sh
# Builds the geometry of npc_friend_in_fire_line with g++ and tests it against a port of the script.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$here"/../../src/xrGame/friend_fire_line.h "$out"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -fno-sanitize=float-divide-by-zero -Wall -Wextra friend_fire_test.cpp -o test
./test
