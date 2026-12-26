#!/bin/sh
# The tree of the cover points with small blocks, and the marks of the search spaces of mt_paths as untouched pages.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src/xrGame
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$src/quadtree.h" "$src/quadtree_inline.h" "$src/path_stamps.h" "$here/test.cpp" "$out"
: > "$out/profiler.h"
grep '^static const u32 TREE_' "$src/cover_manager.cpp" > "$out/sizes.h"
cd "$out"
case "$(uname)" in MINGW*|MSYS*) lib=-lpsapi;; esac
${CXX:-g++} -std=c++17 -O2 -w -fpermissive $FLAGS test.cpp -o test $lib
./test
