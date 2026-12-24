#!/bin/sh
# The two files of a save stay together (xrGame/save_pair.h), whatever fails and wherever the game ends.
set -e
here=$(cd "$(dirname "$0")" && pwd); src=$here/../../src
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$here"/../safe_save/*.h "$src/xrCore/safe_file.h" "$src/xrCore/disk_files.h" "$out"
tr -d '\r' < "$src/xrGame/save_pair.h" | sed 's|"../xrCore/|"|' > "$out/save_pair.h"
: > "$out/io.h"; mkdir "$out/saves"
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-parentheses -I"$out" "$out/save_pair_test.cpp" -o "$out/test"
"$out/test" "$out/saves"
