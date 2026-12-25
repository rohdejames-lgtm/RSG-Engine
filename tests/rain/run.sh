#!/bin/sh
# The rain of the engine (Rain.cpp) over a level of the game: how many rays it casts, how many of them answer nothing new,
# and what the rain looks like, before the change and now.
#   run.sh [ANOMALY FOLDER] [LEVEL]
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; cd "$root"
before=${BEFORE:-ef12a5ec} # the last commit without the change
game=${1:-$root/../game/anomaly}; level=${2:-l01_escape}
out=${OUT:-$(mktemp -d)}; [ -n "$OUT" ] || trap 'rm -rf "$out"' EXIT
[ -d "$game/db" ] || { echo "no game files: skipped"; exit 0; }
get() { [ -f "$out/$3" ] || python3 -I tests/gpu_rays/db_extract.py "$1" "$2" "$out/$3"; }
get "$game/db/levels/level_$level.db0" "$level/level.cform" "$level.cform"
get "$game/db/levels/level_$level.db0" "$level/level.ai" "$level.ai"

build() # name, file reader
{
	d=$out/$1; rm -rf "$d/xrEngine/Rain"*; mkdir -p "$d/xrCDB" "$d/xrCore" "$d/xrEngine" "$d/Include/xrRender"
	ln -sfn xrEngine "$d/xrengine"; ln -sfn xrCDB "$d/xrcdb"
	for f in _vector3d _vector2 _vector4 _matrix _matrix33 _fbox _obb _plane _sphere _cylinder intrusive_ptr _vector3d_ext xrPool _random; do cat "src/xrCore/$f.h" > "$d/xrCore/$f.h"; done
	sed -i '/MxMpV/s/Tvector& T)/Tvector\& V)/; /MxMpV/,/^\t}/s/ T\.\([xyz]\)/ V.\1/' "$d/xrCore/_matrix33.h"
	sed -i 's|typedef object_type object_type;|typedef object_type value_type_;|; s|typename _intrusive_ptr::object_type|object_type|' "$d/xrCore/intrusive_ptr.h"
	cp tests/wallmarks/math_part.h "$d/xrCore"
	for f in $(ls src/xrCDB/*.h src/xrCDB/*.cpp | grep -E '/(OPC_|Opcode|xrCDB|cdb_tree|xrXRC|xr_area|xr_collide_defs|ISpatial|sse_|ray_four)[^/]*\.(h|cpp)$'); do cat "$f" > "$d/xrCDB/${f##*/}"; done
	ln -sf ISpatial.h "$d/xrCDB/ispatial.h"; ln -sf xrCDB.h "$d/xrCDB/xrcdb.h"; ln -sf OPC_AABBTree.h "$d/xrCDB/opc_aabbtree.h"
	for f in xr_collide_form.cpp xr_collide_form.h cl_intersect.h; do cat "src/xrEngine/$f" > "$d/xrEngine/$f"; done
	for f in Rain.cpp Rain.h perlin.cpp perlin.h; do $2 "src/xrEngine/$f" > "$d/xrEngine/$f"; done
	cp tests/cheap_rays/stand_in.h tests/cheap_rays/world.h tests/cheap_rays/people.h "$d/xrCDB"; cp "$here/rain_world.h" "$here/rain_test.cpp" "$d/xrEngine"
	echo '#include "../xrCDB/world.h"' | tee "$d/xrCDB/stdafx.h" > "$d/xrEngine/stdafx.h"; ln -sf stdafx.h "$d/xrCDB/StdAfx.h"
	echo '#include <math.h>' > "$d/xrCDB/Math.h"
	for f in xrCDB/profiler xrCDB/intrin xrCDB/d3d9types xrCore/profiler xrCore/_thread_types xrEngine/ICollidable xrEngine/xr_object xrEngine/xrLevel xrEngine/render \
		xrEngine/PS_Instance xrEngine/gamemtllib xrEngine/x_ray xrEngine/fmesh xrEngine/bone xrEngine/profiler Include/xrRender/Kinematics xrEngine/igame_level xrEngine/igame_persistent xrEngine/environment xrCDB/frustum Include/xrRender/FactoryPtr Include/xrRender/ObjectSpaceRender Include/xrRender/RainRender; do : > "$d/$f.h"; done
	(cd "$d" && for f in xrCDB/xrCDB xrCDB/xrCDB_ray xrCDB/OPC_AABB xrCDB/OPC_AABBTree xrCDB/OPC_Common xrCDB/OPC_Container xrCDB/OPC_Model xrCDB/OPC_OptimizedTree xrCDB/OPC_Point \
		xrCDB/OPC_TreeBuilders xrCDB/OPC_Triangle xrCDB/ISpatial xrCDB/ISpatial_q_ray xrCDB/ISpatial_q_box xrCDB/xr_area_raypick xrEngine/xr_collide_form xrEngine/Rain xrEngine/perlin xrEngine/rain_test; do echo $f; done |
		nice -n 19 xargs -P 2 -I@ sh -c "case @ in xrCDB*|*form) [ -f @.o ] && exit 0;; esac; case @ in *in|*n_test) more='-include xrEngine/rain_world.h';; esac; ${CXX:-g++} -std=c++17 ${FLAGS:--O2} -g -msse2 -w -fpermissive -fno-strict-aliasing -pthread \$more -IxrCDB -IxrCore -IInclude/xrRender -c @.cpp -o @.o" &&
		${CXX:-g++} ${FLAGS:--O2} -pthread xrCDB/*.o xrEngine/*.o -o test)
}
old() { git show "$before:$1"; }
rm -f "$out/before/test" "$out/now/test"
{ build before old; build now cat; } 2>&1 | grep -E "error|undefined" || true
[ -x "$out/now/test" ] || exit 1
[ -z "$BUILD_ONLY" ] || exit 0
# Longer than a few seconds: one turn
cat > "$out/turn.sh" <<'E2'
level="$1.cform $1.ai"; frames=${FRAMES:-200}
for v in before now; do echo "== $v"; LOOK=1 "$v/test" $level /dev/null $frames; done
echo "== now, rain_wrap 1"; LOOK=1 WRAP=1 now/test $level /dev/null $frames
now/test $level together.bin 60 > /dev/null; ONE_BY_ONE=1 now/test $level one.bin 60 > /dev/null
cmp together.bin one.bin && echo "rays together and one by one: same drops, $(stat -c %s one.bin) bytes"
E2
turn="flock -w 5400 /tmp/xray-mt-bench.lock timeout 180 nice -n 19"; [ -z "$HAVE_TURN" ] || turn="timeout 180 nice -n 19" # the caller holds the lock already
cd "$out" && $turn sh turn.sh "$level"
