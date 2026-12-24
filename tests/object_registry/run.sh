#!/bin/sh
# The registry of the offline life by id, as it is and as it was (same answers, and the time of a walk over all ids).
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../..; old=${OLD_COMMIT:-9bc2fb68}
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cut() {
	mkdir -p "$2"; cp "$here"/*.cpp "$2"; $1 src/xrCore/wide_id.h > "$2/wide_id.h"
	$1 src/xrGame/alife_object_registry_inline.h | tr -d '\r' | sed -n '/^IC.*::\(add\|remove\|object\)(/,/^}/p' > "$2/registry_part.h"
	$1 src/xrGame/alife_object_registry.cpp | tr -d '\r' | sed -n '/::load(IReader/,/^}/p' > "$2/load_part.h"
}
now() { cat "$root/$1"; }
before() { git -C "$root" show "$old:$1"; }
cxx="${CXX:-g++} -std=c++17 -Wall -Wextra -Wno-unused-parameter -pthread"
cut now "$out/now"; sed 's|../xrCore/||' "$root/src/xrGame/object_id_table.h" > "$out/now/object_id_table.h"
$cxx -O1 -g -fsanitize=address,undefined "$out/now/object_registry_test.cpp" -o "$out/now/asan"; "$out/now/asan"
$cxx -O1 -g -fsanitize=thread "$out/now/object_registry_test.cpp" -o "$out/now/tsan"; "$out/now/tsan"
$cxx -O2 "$out/now/object_registry_test.cpp" -o "$out/now/test"; "$out/now/test" time
cut before "$out/before"
$cxx -O2 -DOLD "$out/before/object_registry_test.cpp" -o "$out/before/test"; echo "before the change:"; "$out/before/test" time
