#!/bin/sh
# compute_static_cover of cover_manager.cpp as it is, on many threads and on one: the same cover points in the same order.
# The type of the marks comes from cover_manager.h. MARKS="xr_vector<bool>" shows the fault that was there.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
sed -n '/^#define MIN_COVER_VALUE/p; /^IC bool CCoverManager::edge_vertex/,/^void CCoverManager::clear_covers/p' "$src/xrGame/cover_manager.cpp" | sed '$d' > "$out/part.h"
marks=${MARKS:-$(sed -n 's/^\s*\(xr_vector<[a-z0-9]*>\) m_temp;.*/\1/p' "$src/xrGame/cover_manager.h")}
grep -q critical_cover "$out/part.h" && [ -n "$marks" ]
cp "$here/test.cpp" "$out"; cd "$out"
${CXX:-g++} -std=c++17 -O2 -w -pthread "-DMARKS=$marks" test.cpp -o test
./test
