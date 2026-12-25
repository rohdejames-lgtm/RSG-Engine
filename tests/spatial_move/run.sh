#!/bin/sh
# ISpatial::Move with the lock only for objects that leave their node, against one thread, under Address,
# UndefinedBehavior and ThreadSanitizer (without them where the compiler has none); that nodes kept for
# the next use give the same tree, and their cost; then the engine before the change, for the number of locks.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../..; old=${OLD_COMMIT:-9bc2fb68}
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cut() {
	mkdir -p "$2"; cp "$here"/*.cpp "$2"
	$1 src/xrCDB/ISpatial.h | tr -d '\r' > "$2/h"; $1 src/xrCDB/ISpatial.cpp | tr -d '\r' > "$2/c"
	sed -n '/^\tstruct SpatialData/,/^\t};/p' "$2/h" > "$2/spatial_data.h"
	grep '^const float c_spatial_bounds' "$2/h" > "$2/spatial_const.h" || true # none before the tree could grow
	# the queries of the class are only declared
	sed -n '/^class ISpatial_NODE$/,/^};/p;/^class XRCDB_API ISpatial_DB$/,/^};/p' "$2/h" | grep -v 'q_ray\|q_box\|q_sphere\|q_frustum' > "$2/spatial_classes.h"
	{ sed -n '/^Fvector c_spatial_offset/,/^};/p;/^int g_spatial_node_reuse/p' "$2/c"
	  sed -n '/^BOOL ISpatial::spatial_inside/,/^}/p;/^BOOL verify_sp/,/^}/p;/^void ISpatial::\(Register\|Unregister\|Move\)/,/^}/p' "$2/c"
	  sed -n '/^void ISpatial_NODE::/,/^}/p;/^ISpatial_DB::/,/^}/p;/^\(void\|float\|ISpatial_NODE\*\) ISpatial_DB::/,/^}/p' "$2/c"; } > "$2/spatial_part.h"
}
now() { cat "$root/$1"; }
before() { git -C "$root" show "$old:$1"; }
cxx="${CXX:-g++} -std=c++17 -O1 -g -Wall -pthread"
cut now "$out/now"
for checks in address,undefined thread; do
	$cxx -fsanitize=$checks "$out/now/spatial_move_test.cpp" -o "$out/now/test" 2>/dev/null || { echo "no $checks sanitizer here"; $cxx "$out/now/spatial_move_test.cpp" -o "$out/now/test"; }
	"$out/now/test"
done
cut before "$out/before"
$cxx -DOLD "$out/before/spatial_move_test.cpp" -o "$out/before/test"; echo "before the change:"; "$out/before/test"
