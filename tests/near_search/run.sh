#!/bin/sh
# CPHNearSearch (PHNearSearch.h) against the search of the spatial tree itself (spatial_box_walker of ISpatial_q_box.cpp), and boxes_apart
# of Physics.cpp against ODE's own way through the geometries of two spaces. Both are taken from the engine as they are.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$src/xrPhysics/PHNearSearch.h" "$out"
sed -n '/^class _MM_ALIGN16 spatial_box_walker/,/^};/p' "$src/xrCDB/ISpatial_q_box.cpp" | tr -d '\r' > "$out/walker_part.h"
sed -n '/^IC static bool boxes_apart/,/^}/p' "$src/xrPhysics/Physics.cpp" | tr -d '\r' > "$out/apart_part.h"
sed -n '/^static void collideAABBs/,/^}/p' "$src/3rd party/ode/ode/src/collision_space_internal.h" | tr -d '\r' > "$out/ode_part.h"
sed -n '/^void dxSpace::computeAABB()/,/^}/p' "$src/3rd party/ode/ode/src/collision_space.cpp" | tr -d '\r' >> "$out/ode_part.h"
sed -n '/^void dSpaceCollide2 /,/^}/p' "$src/3rd party/ode/ode/src/collision_space.cpp" | tr -d '\r' >> "$out/ode_part.h"
grep -q 'walk(R' "$out/walker_part.h" && grep -q dGeomGetAABB "$out/apart_part.h" && grep -q 'AABBTest' "$out/ode_part.h" && grep -q collide2 "$out/ode_part.h"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra near_search_test.cpp -o test
./test
