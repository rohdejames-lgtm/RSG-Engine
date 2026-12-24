#!/bin/sh
# Rays through the tree of moving objects: ISpatial_DB::q_ray and q_rays of this tree against q_ray before the change.
#   run.sh         the answers: more than a million rays, 1 and 8 threads, Address, UndefinedBehavior and ThreadSanitizer
#   run.sh time    the cost of a ray, before and now
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; cd "$root"
before=0311117b # the last commit without the change
out=${OUT:-$(mktemp -d)}; [ -n "$OUT" ] || trap 'rm -rf "$out"' EXIT
mkdir -p "$out/xrCDB" "$out/xrCore"
# The mathematics of the engine; MSVC lets a parameter hide the T of its template
for f in _vector3d _vector2 _vector4 _matrix _matrix33 _fbox _obb _plane _sphere _cylinder intrusive_ptr; do cp "src/xrCore/$f.h" "$out/xrCore"; done
sed -i '/MxMpV/s/Tvector& T)/Tvector\& V)/; /MxMpV/,/^\t}/s/ T\.\([xyz]\)/ V.\1/' "$out/xrCore/_matrix33.h"
# g++ wants another name for the member type than for the parameter of the template
sed -i 's|typedef object_type object_type;|typedef object_type value_type_;|; s|typename _intrusive_ptr::object_type|object_type|' "$out/xrCore/intrusive_ptr.h"
cp tests/wallmarks/math_part.h "$out/xrCore"
: > "$out/xrCDB/intrin.h"; : > "$out/xrCore/_thread_types.h"; : > "$out/xrCore/xrPool.h"; mkdir -p "$out/xrengine"; : > "$out/xrengine/render.h"; : > "$out/xrCDB/xr_collide_defs.h"
cp "$here"/*.h "$here"/*.cpp "$out/xrCDB"
for f in ISpatial.h ISpatial.cpp ISpatial_q_ray.cpp ISpatial_q_box.cpp sse_intersect.h ray_four_spheres.h; do cp "src/xrCDB/$f" "$out/xrCDB"; done
echo '#include "stand_in.h"' > "$out/xrCDB/stdafx.h"; cp "$out/xrCDB/stdafx.h" "$out/xrCDB/StdAfx.h"; cp "$out/xrCDB/ISpatial.h" "$out/xrCDB/ispatial.h"
# q_ray as it was, under another name
git show "$before:src/xrCDB/ISpatial_q_ray.cpp" | sed 's/spatial_ray_walker/old_ray_walker/g; s/void ISpatial_DB::q_ray(/void old_q_ray(ISpatial_DB\& db, /; s/&db_lock/\&db.db_lock/; s/!m_root/!db.m_root/; s/_o&O_/_o\&ISpatial_DB::O_/g; s/_init(this,/_init(\&db,/; s/walk(R, m_root, m_center, m_bounds)/walk(R, db.m_root, db.m_center, db.m_bounds)/' > "$out/xrCDB/old_q_ray.inc"
cd "$out/xrCDB"
build() { ${CXX:-g++} -std=c++17 -g -w -fpermissive -fno-strict-aliasing -pthread -I. -I../xrCore "$@"; }
turn="flock -w 5400 /tmp/xray-mt-bench.lock timeout 180 nice -n 19" # more than two threads take their turn
[ -z "$HAVE_TURN" ] || turn="timeout 180 nice -n 19" # the caller holds the lock already
if [ "$1" = time ]; then build -O2 -msse2 tree_test.cpp -o ../test; ../test time 1; $turn ../test time 8; exit; fi
build -O2 -DCHECKED tree_test.cpp -o ../test & p=$!
build -O1 -fsanitize=address,undefined -fno-sanitize=float-divide-by-zero,vptr tree_test.cpp -o ../asan; wait $p
build -O1 -fsanitize=thread tree_test.cpp -o ../tsan
../test 1200000 1; $turn ../test 1200000 8
../asan 150000 2
$turn ../tsan 60000 8 threads
