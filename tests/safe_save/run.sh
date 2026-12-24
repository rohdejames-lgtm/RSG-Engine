#!/bin/sh
# How saves are written (xrCore/safe_file.h and disk_files of LocatorAPI.cpp), with failures in every step.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$src/xrCore/safe_file.h" "$out"
tr -d '\r' < "$src/xrCore/LocatorAPI.cpp" | sed -n '/^\tstruct disk_files/,/^\t};/p' > "$out/disk_part.h"
mkdir "$out/saves"
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra "$out/safe_save_test.cpp" -o "$out/test"
"$out/test" "$out/saves"
