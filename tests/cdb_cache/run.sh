#!/bin/sh
# Builds the engine's collision tree cache file code with g++ and tests it.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$here"/../../src/xrCDB/cdb_tree_cache.h "$out"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall cdb_cache_test.cpp -o test
./test "$out/cache.tree"
