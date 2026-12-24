#!/bin/sh
# CLocatorAPI::file_rename cut out of the engine: what a script's rename over an older save leaves when it fails.
set -e
here=$(cd "$(dirname "$0")" && pwd); src=$here/../../src
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$here"/../safe_save/windows_files.h "$src/xrCore/safe_file.h" "$src/xrCore/disk_files.h" "$out"
tr -d '\r' < "${LOCATOR:-$src/xrCore/LocatorAPI.cpp}" | sed -n '/^void CLocatorAPI::file_rename(/,/^}/p' > "$out/rename_part.h"
: > "$out/io.h"; mkdir "$out/files"
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -I"$out" "$out/file_rename_test.cpp" -o "$out/test"
"$out/test" "$out/files/"
