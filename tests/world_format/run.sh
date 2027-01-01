#!/bin/sh
# Paged world reader against the engine's own LZO and collision code: run.sh FOLDER_WITH_world.wmi [pages to time]
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src
out=${OUT:-$(mktemp -d)}; [ -n "$OUT" ] || trap 'rm -rf "$out"' EXIT
cxx="${CXX:-g++} -std=c++17 -O2 -msse2 -fpermissive -fno-strict-aliasing -w -Wno-pragmas"
if [ ! -f "$out/test_engine.a" ]; then
	mkdir -p "$out/xrCDB" "$out/xrCore" "$out/xrEngine/world"
	cp "$src"/xrEngine/world/world_ai.h "$src"/xrEngine/world/world_format.h "$out/xrEngine/world"
	cp "$src"/xrCDB/*.h "$src"/xrCDB/*.cpp "$out/xrCDB"
	rm -f "$out/xrCDB/StdAfx.h"
	cp "$src/xrCore/xrPool.h" "$out/xrCore"
	cp "$here/../gpu_rays/stubs/stdafx.h" "$out/xrCDB/stdafx.h"
	[ -e "$out/xrCDB/StdAfx.h" ] || ln -s stdafx.h "$out/xrCDB/StdAfx.h" # one file already where case does not count
	[ -e "$out/xrCDB/opc_aabbtree.h" ] || ln -s OPC_AABBTree.h "$out/xrCDB/opc_aabbtree.h"
	: > "$out/xrCDB/profiler.h"; : > "$out/xrCore/profiler.h"
	[ "$OS" = Windows_NT ] || : > "$out/xrCDB/io.h" # Windows has its own, with _commit
	echo 'namespace load_times { struct step { step(const char*) {} }; }' > "$out/xrCore/load_times.h"
	echo 'namespace CDB { struct JunctionState {}; std::shared_ptr<const JunctionTrees> MODEL::junction_snapshot() const { return {}; } }' > "$out/xrCDB/rsg_junction.inl"
	# The pager needs the running engine and is not tested here: enough of it for xrCDB.cpp and the queries to link
	cat > "$out/xrCDB/world_pager.inl" <<'PAGER'
namespace CDB {
struct WorldPager {};
std::shared_ptr<const WorldRoots> MODEL::world_roots() const { return {}; }
bool MODEL::resolve_world(int, StaticTri&) const { return false; }
void MODEL::ray_beyond(COLLIDER&, const Fvector&, const Fvector&, float, bool, bool) const {}
}
PAGER
	# a member the collision code uses and the shared stub lacks
	sed -i 's/^\([ \t]*\)Fvector3& crossproduct(/\1Fvector3\& mknormal(const Fvector3\& p0, const Fvector3\& p1, const Fvector3\& p2)\n\1{ Fvector3 a, b; a.sub(p1, p0); b.sub(p2, p1); crossproduct(a, b); float m = std::sqrt(dotproduct(*this)); return m > 0 ? mul(1 \/ m) : *this; }\n&/' "$out/xrCDB/stdafx.h"
	(cd "$out/xrCDB" && for f in xrCDB xrCDB_ray OPC_AABB OPC_AABBTree OPC_Common OPC_Container OPC_Model OPC_OptimizedTree OPC_Point OPC_TreeBuilders OPC_Triangle; do
		$cxx -I. -include "$here/prelude.h" -c $f.cpp -o $f.o
	done)
	for f in rt_lzo_init rt_lzo1x_9x rt_lzo1x_d2; do
		cp "$src/xrCore/$f.cpp" "$out/xrCDB" # beside its source the engine's own stdafx.h would be found
		$cxx -I"$here/../../tools/worldcook/native" -include "$here/../../tools/worldcook/native/stdafx.h" -I"$src/xrCore" -c "$out/xrCDB/$f.cpp" -o "$out/xrCDB/$f.o"
	done
	ar rcs "$out/test_engine.a" "$out"/xrCDB/*.o
fi
$cxx -I"$out/xrCDB" -include "$here/prelude.h" "$here/world_format_test.cpp" "$out/test_engine.a" -o "$out/test"
"$out/test" "$@"
