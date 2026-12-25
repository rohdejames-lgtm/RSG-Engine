#!/bin/sh
# What people see and where their feet are put on a level of the game, with the engine's files before the change and now:
# the answers must be the same bit for bit. Prints the time of both.
# Before that, in both: rays in the planes of a mesh on whole metres, and rays that just touch shapes of all sizes, scaled
# and askew. In the files of now: RayPickAmong against RayPick, and objects destroyed between the search and the rays;
# FLAGS="-O1 -fsanitize=address,undefined -fno-sanitize=vptr" with ASAN_OPTIONS=detect_leaks=0 looks at their memory.
#   answers.sh [ANOMALY FOLDER] [LEVEL]
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; cd "$root"
before=${BEFORE:-0311117b} # the last commit without the change
game=${1:-$root/../game/anomaly}; level=${2:-l01_escape}
out=${OUT:-$(mktemp -d)}; [ -n "$OUT" ] || trap 'rm -rf "$out"' EXIT
[ -d "$game/db" ] || { echo "no game files: skipped"; exit 0; }
get() { [ -f "$out/$3" ] || python3 -I tests/gpu_rays/db_extract.py "$1" "$2" "$out/$3"; }
get "$game/db/levels/level_$level.db0" "$level/level.cform" "$level.cform"
get "$game/db/levels/level_$level.db0" "$level/level.ai" "$level.ai"
get "$game/db/files.db0" gamemtl.xr gamemtl.xr

build() # name, file reader, flags
{
	d=$out/$1; rm -rf "$d"; mkdir -p "$d/xrCDB" "$d/xrCore" "$d/xrEngine" "$d/xrGame" "$d/Include/xrRender" "$d/xrphysics"
	ln -s xrEngine "$d/xrengine"; ln -s xrCDB "$d/xrcdb"; ln -s Include "$d/include"; ln -s xrRender "$d/Include/xrrender"
	for f in _vector3d _vector2 _vector4 _matrix _matrix33 _fbox _obb _plane _sphere _cylinder intrusive_ptr _vector3d_ext xrPool; do $2 "src/xrCore/$f.h" > "$d/xrCore/$f.h"; done
	sed -i '/MxMpV/s/Tvector& T)/Tvector\& V)/; /MxMpV/,/^\t}/s/ T\.\([xyz]\)/ V.\1/' "$d/xrCore/_matrix33.h"
	sed -i 's|typedef object_type object_type;|typedef object_type value_type_;|; s|typename _intrusive_ptr::object_type|object_type|' "$d/xrCore/intrusive_ptr.h"
	cp tests/wallmarks/math_part.h "$d/xrCore"
	for f in $(git ls-tree --name-only "$before" src/xrCDB/ | grep -E '/(OPC_|Opcode|xrCDB|cdb_tree|xrXRC|xr_area|xr_collide_defs|ISpatial|sse_)[^/]*\.(h|cpp)$'); do $2 "$f" > "$d/xrCDB/${f##*/}"; done
	[ "$1" = before ] || $2 src/xrCDB/ray_four_spheres.h > "$d/xrCDB/ray_four_spheres.h"
	ln -sf ISpatial.h "$d/xrCDB/ispatial.h"; ln -sf xrCDB.h "$d/xrCDB/xrcdb.h"; ln -sf OPC_AABBTree.h "$d/xrCDB/opc_aabbtree.h"
	for f in Feel_Vision.cpp Feel_Vision.h xr_collide_form.cpp xr_collide_form.h cl_intersect.h; do $2 "src/xrEngine/$f" > "$d/xrEngine/$f"; done
	ln -s Feel_Vision.h "$d/xrEngine/feel_vision.h"
	for f in ik_foot_collider.cpp ik_foot_collider.h ik_collide_data.h; do $2 "src/xrGame/$f" > "$d/xrGame/$f"; done
	cp "$here/stand_in.h" "$here/world.h" "$here/people.h" "$d/xrCDB"; cp "$here/answers_test.cpp" "$d/xrGame"
	echo '#include "../xrCDB/world.h"' | tee "$d/xrCDB/stdafx.h" "$d/xrEngine/stdafx.h" > "$d/xrGame/stdafx.h"; ln -s stdafx.h "$d/xrCDB/StdAfx.h"
	echo '#include <math.h>' > "$d/xrCDB/Math.h"
	for f in xrCDB/profiler xrCDB/intrin xrCDB/d3d9types xrCore/profiler xrCore/_thread_types xrEngine/ICollidable xrEngine/xr_object xrEngine/xrLevel xrEngine/render \
		xrEngine/PS_Instance xrEngine/pure_relcase xrEngine/igame_level xrEngine/gamemtllib xrEngine/x_ray xrEngine/fmesh xrEngine/bone xrEngine/profiler xrCDB/frustum \
		Include/xrRender/Kinematics Include/xrRender/FactoryPtr Include/xrRender/ObjectSpaceRender xrGame/Level xrGame/GameObject xrGame/entity_alive xrphysics/MathUtils; do : > "$d/$f.h"; done
	flags=$3
	(cd "$d" && for f in xrCDB/xrCDB xrCDB/xrCDB_ray xrCDB/OPC_AABB xrCDB/OPC_AABBTree xrCDB/OPC_Common xrCDB/OPC_Container xrCDB/OPC_Model xrCDB/OPC_OptimizedTree xrCDB/OPC_Point \
		xrCDB/OPC_TreeBuilders xrCDB/OPC_Triangle xrCDB/ISpatial xrCDB/ISpatial_q_ray xrCDB/ISpatial_q_box xrCDB/xr_area_raypick xrEngine/Feel_Vision xrEngine/xr_collide_form xrGame/ik_foot_collider xrGame/answers_test; do echo $f; done |
		nice -n 19 xargs -P 2 -I@ sh -c "${CXX:-g++} -std=c++17 $flags -g -msse2 -w -fpermissive -fno-strict-aliasing -pthread -IxrCDB -IxrCore -c @.cpp -o @.o" &&
		${CXX:-g++} $flags -pthread xrCDB/*.o xrEngine/*.o xrGame/*.o -o test)
}
old() { git show "$before:$1"; }
[ -n "$NO_BUILD" ] || { build before old "${FLAGS:--O2}"; build now cat "${FLAGS:--O2}"; } 2>&1 | grep -E "error|undefined" || true
[ -x "$out/now/test" ] || exit 1
[ -z "$BUILD_ONLY" ] || exit 0
data="$out/$level.cform $out/$level.ai $out/gamemtl.xr"
one() # threads, sight_rays, place
{
	for v in before now; do printf "%-7s" $v; "$out/$v/test" $data "$out/$v.bin" ${FRAMES:-30} $1 $2 $3; done
	cmp "$out/before.bin" "$out/now.bin" && echo "same answers, $(stat -c %s "$out/now.bin") bytes"
}
if [ "$TURN" ]; then one $TURN; exit; fi
for place in 7 8 9; do for sight in 0 1; do
	TURN="1 $sight $place" NO_BUILD=1 OUT=$out nice -n 19 "$here/answers.sh" "$game" "$level"
done; done
# More than two threads take their turn
for sight in 0 1; do
	TURN="8 $sight 7" NO_BUILD=1 OUT=$out flock -w 5400 /tmp/xray-mt-bench.lock timeout 180 nice -n 19 "$here/answers.sh" "$game" "$level"
done
