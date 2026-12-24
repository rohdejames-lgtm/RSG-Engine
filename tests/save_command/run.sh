#!/bin/sh
# save(), finish_save() and what belongs to them, cut out of the engine: at once and beside the game (mt_save).
# Then the same killed at any moment, some hundred times.
set -e
here=$(cd "$(dirname "$0")" && pwd); src=$here/../../src
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$here"/../safe_save/windows_files.h "$src/xrCore/safe_file.h" "$src/xrCore/disk_files.h" "$src/xrGame/save_worker.h" "$out"
tr -d '\r' < "$src/xrGame/save_pair.h" | sed 's|"../xrCore/|"|' > "$out/save_pair.h"
tr -d '\r' < "$src/xrGame/alife_storage_manager.cpp" | sed -n '/^int g_mt_save/,/^void CALifeStorageManager::show_save_text/p' | sed '$d' > "$out/save_part.h"
tr -d '\r' < "$src/xrGame/alife_storage_manager.cpp" | sed -n '/^CALifeStorageManager::~CALifeStorageManager/,/^void CALifeStorageManager::load(void/p' | sed '$d' >> "$out/save_part.h"
: > "$out/io.h"; mkdir "$out/saves"
for check in address,undefined thread; do
	${CXX:-g++} -std=c++17 -O1 -g -fsanitize=$check -Wall -Wextra -Wno-parentheses -pthread -I"$out" "$out/save_command_test.cpp" -o "$out/test"
	rm -f "$out"/saves/*; "$out/test" "$out/saves/"
done
${CXX:-g++} -std=c++17 -O2 -g -w -pthread -I"$out" "$out/save_command_test.cpp" -o "$out/test"
rm -f "$out"/saves/*; "$out/test" "$out/saves/" killed
