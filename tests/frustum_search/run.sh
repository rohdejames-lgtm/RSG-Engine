#!/bin/sh
# Objects in a frustum (NPC sight, drawing): ISpatial_DB::q_frustum of this tree against the one before the change.
#   run.sh         the answers and their order, 1 and 8 threads, Address, UndefinedBehavior and ThreadSanitizer
#   run.sh time    the cost of a search, before and now
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; cd "$root"
before=647985c0 # the last commit without the change
out=${OUT:-$(mktemp -d)}; [ -n "$OUT" ] || trap 'rm -rf "$out"' EXIT
mkdir -p "$out/xrCDB" "$out/xrCore" "$out/xrengine"
for f in _vector3d _vector2 _vector4 _matrix _matrix33 _fbox _obb _plane _sphere _cylinder intrusive_ptr; do cp "src/xrCore/$f.h" "$out/xrCore"; done
sed -i '/MxMpV/s/Tvector& T)/Tvector\& V)/; /MxMpV/,/^\t}/s/ T\.\([xyz]\)/ V.\1/' "$out/xrCore/_matrix33.h"
sed -i 's|typedef object_type object_type;|typedef object_type value_type_;|; s|typename _intrusive_ptr::object_type|object_type|' "$out/xrCore/intrusive_ptr.h"
cp tests/wallmarks/math_part.h "$out/xrCore"; cp src/xrCore/FixedVector.h "$out/xrCore/fixedvector.h"; ln -sfn xrCore "$out/xrcore"
for f in xrCDB/intrin xrCore/_thread_types xrCore/xrPool xrengine/render xrCDB/xr_collide_defs xrCDB/xrCDB; do : > "$out/$f.h"; done
cp "$here/frustum_test.cpp" "$out/xrCDB"
{ cat tests/cheap_rays/stand_in.h; cat "$here/more.h"; } > "$out/xrCDB/stand_in.h"
for f in ISpatial.h ISpatial.cpp ISpatial_q_box.cpp ISpatial_q_frustum.cpp Frustum.h Frustum.cpp; do cp "src/xrCDB/$f" "$out/xrCDB"; done
cp "$out/xrCDB/Frustum.h" "$out/xrCDB/frustum.h"; cp "$out/xrCDB/ISpatial.h" "$out/xrCDB/ispatial.h"
echo '#include "stand_in.h"' > "$out/xrCDB/stdafx.h"; cp "$out/xrCDB/stdafx.h" "$out/xrCDB/StdAfx.h"
git show "$before:src/xrCDB/ISpatial_q_frustum.cpp" | sed 's/spatial_frustum_walker/old_frustum_walker/g; s/void ISpatial_DB::q_frustum(/void old_q_frustum(ISpatial_DB\& db, /; s/&db_lock/\&db.db_lock/; s/!m_root/!db.m_root/; s/W(this,/W(\&db,/; s/W.walk(R,m_root,m_center,m_bounds,/W.walk(R,db.m_root,db.m_center,db.m_bounds,/' > "$out/xrCDB/old_q_frustum.inc"
[ -z "$MUTATE" ] || sed -i "$MUTATE" "$out/xrCDB/ISpatial_q_frustum.cpp"
cd "$out/xrCDB"
build() { ${CXX:-g++} -std=c++17 -g -w -fpermissive -fno-strict-aliasing -pthread -I. -I../xrCore "$@"; }
turn="flock -w 5400 /tmp/xray-mt-bench.lock timeout 180 nice -n 19"; [ -z "$HAVE_TURN" ] || turn="timeout 180 nice -n 19"
build -O2 -mavx -ffp-contract=off frustum_test.cpp -o ../test
if [ "$1" = time ]; then nice -n 19 ../test time; exit; fi
if [ "$1" = quick ]; then ../test 60000 2; FAST=0 ../test 60000 2; exit; fi
build -O1 -fsanitize=address,undefined -fno-sanitize=float-divide-by-zero,vptr frustum_test.cpp -o ../asan
build -O1 -fsanitize=thread frustum_test.cpp -o ../tsan
../test 200000 1; $turn ../test 2000000 8
FAST=0 ../test 60000 2 # the old way behind the switch
../asan 20000 2
$turn ../tsan 40000 8 threads
