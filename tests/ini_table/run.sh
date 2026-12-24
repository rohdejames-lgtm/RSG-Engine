#!/bin/bash
# Relation tables filled by the first who asks: many threads at once. OLD=1 takes the loader as it was before the repair.
set -e
cd "$(dirname "$0")/../.."; out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
if [ -n "$OLD" ]; then git show 3ca98a8c:src/xrGame/ini_table_loader.h | sed 's/convert<typename T_ITEM>/convert<T_ITEM>/; s/^\(\s*\)T_INI_LOADER::index_type cur/\1typename T_INI_LOADER::index_type cur/' > "$out/ini_table_loader.h"
else cp src/xrGame/ini_table_loader.h "$out/"; fi
b="clang++ -std=c++17 -w -pthread -fms-extensions -I$out tests/ini_table/test.cpp"
$b -O2 -o "$out/fast" & $b -O1 -g -fsanitize=thread -o "$out/tsan" & wait
timeout 60 nice -n 19 "$out/fast" 20000
timeout 60 nice -n 19 "$out/tsan" 1500
