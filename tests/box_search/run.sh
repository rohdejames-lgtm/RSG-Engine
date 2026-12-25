#!/bin/sh
# Objects in a box (neighbours, touch, hearing, physics): ISpatial_DB::q_box, q_sphere and q_sphere_objects of this tree
# against q_box and CObjectSpace::GetNearest before the change, in trees of 1024, 2048 and 4096 m half size.
#   run.sh         the answers and their order, then under Address and UndefinedBehaviorSanitizer if the compiler has them
#   run.sh time    the cost of a search, before and now
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; cd "$root"
before=62dbd7e6 # the last commit without the change
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
mkdir -p "$out/xrCDB" "$out/xrCore" "$out/xrengine"
for f in _vector3d _vector2 _vector4 _matrix _matrix33 _fbox _obb _plane _sphere _cylinder intrusive_ptr; do cp "src/xrCore/$f.h" "$out/xrCore"; done
sed -i '/MxMpV/s/Tvector& T)/Tvector\& V)/; /MxMpV/,/^\t}/s/ T\.\([xyz]\)/ V.\1/' "$out/xrCore/_matrix33.h"
sed -i 's|typedef object_type object_type;|typedef object_type value_type_;|; s|typename _intrusive_ptr::object_type|object_type|' "$out/xrCore/intrusive_ptr.h"
cp tests/wallmarks/math_part.h "$out/xrCore"
for f in xrCDB/intrin xrCore/_thread_types xrCore/xrPool xrengine/render xrCDB/xr_collide_defs xrCDB/xrCDB; do : > "$out/$f.h"; done
cp "$here/box_test.cpp" tests/cheap_rays/stand_in.h src/xrCDB/ISpatial.h src/xrCDB/ISpatial.cpp src/xrCDB/ISpatial_q_box.cpp "$out/xrCDB"
[ -e "$out/xrCDB/ispatial.h" ] || cp "$out/xrCDB/ISpatial.h" "$out/xrCDB/ispatial.h"
echo '#include "stand_in.h"' > "$out/xrCDB/stdafx.h"
git show "$before:src/xrCDB/ISpatial_q_box.cpp" | tr -d '\r' | sed 's/spatial_box_walker/old_box_walker/g; /^void ISpatial_DB::q_sphere/,$d; s/void ISpatial_DB::q_box(/void old_q_box(ISpatial_DB\& db, /; s/&db_lock/\&db.db_lock/; s/!m_root/!db.m_root/; s/W(this,/W(\&db,/; s/W.walk(R, m_root, m_center, m_bounds)/W.walk(R, db.m_root, db.m_center, db.m_bounds)/; s/O_ONLYFIRST/ISpatial_DB::O_ONLYFIRST/; s/_o&/_o \&/' | sed 's/ISpatial_DB::ISpatial_DB::/ISpatial_DB::/' > "$out/xrCDB/old_q_box.inc"
[ -z "$MUTATE" ] || sed -i "$MUTATE" "$out/xrCDB/ISpatial_q_box.cpp"
cd "$out/xrCDB"
build() { ${CXX:-g++} -std=c++17 -w -fpermissive -fno-strict-aliasing -ffp-contract=off -pthread -I. -I../xrCore "$@"; }
build -O2 -mavx box_test.cpp -o ../test
if [ "$1" = time ]; then ../test time; exit; fi
../test 400000; FAST=0 ../test 40000 # and the old way behind the switch
if build -O1 -g -fsanitize=address,undefined -fno-sanitize=float-divide-by-zero,vptr box_test.cpp -o ../asan 2>/dev/null; then ../asan 20000; else echo "no sanitizers here"; fi
