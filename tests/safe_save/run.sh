#!/bin/sh
# How saves are written (xrCore/safe_file.h and disk_files.h), with failures in every step.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$here"/*.h "$src/xrCore/safe_file.h" "$src/xrCore/disk_files.h" "$out"
: > "$out/io.h"; mkdir "$out/saves"
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -I"$out" "$out/safe_save_test.cpp" -o "$out/test"
"$out/test" "$out/saves"
