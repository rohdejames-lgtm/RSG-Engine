#!/bin/sh
# Paged world reader against the engine's own LZO and collision code: run.sh FOLDER_WITH_world.wmi [pages to time]
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src
out=${OUT:-$(mktemp -d)}; [ -n "$OUT" ] || trap 'rm -rf "$out"' EXIT
cxx="${CXX:-g++} -std=c++17 -O2 -msse2 -fpermissive -fno-strict-aliasing -w -Wno-pragmas"
if [ ! -f "$out/test_engine.a" ]; then
	mkdir -p "$out/xrCDB" "$out/xrCore"
	cp "$src"/xrCDB/*.h "$src"/xrCDB/*.cpp "$out/xrCDB"
	rm -f "$out/xrCDB/StdAfx.h"
	cp "$src/xrCore/xrPool.h" "$out/xrCore"
	cp "$here/../gpu_rays/stubs/stdafx.h" "$out/xrCDB/stdafx.h"
	ln -sf stdafx.h "$out/xrCDB/StdAfx.h"
	ln -sf OPC_AABBTree.h "$out/xrCDB/opc_aabbtree.h"
	echo '#include <math.h>' > "$out/xrCDB/Math.h"
	: > "$out/xrCDB/profiler.h"; : > "$out/xrCore/profiler.h"; : > "$out/xrCDB/io.h"
	echo 'namespace load_times { struct step { step(const char*) {} }; }' > "$out/xrCore/load_times.h"
	echo 'namespace CDB { struct JunctionState {}; std::shared_ptr<const JunctionTrees> MODEL::junction_snapshot() const { return {}; } }' > "$out/xrCDB/rsg_junction.inl"
	(cd "$out/xrCDB" && for f in xrCDB xrCDB_ray OPC_AABB OPC_AABBTree OPC_Common OPC_Container OPC_Model OPC_OptimizedTree OPC_Point OPC_TreeBuilders OPC_Triangle; do
		$cxx -I. -include "$here/prelude.h" -c $f.cpp -o $f.o
	done)
	for f in rt_lzo_init rt_lzo1x_9x rt_lzo1x_d2; do
		$cxx -I"$here/../../tools/worldcook/native" -include "$here/../../tools/worldcook/native/stdafx.h" -I"$src/xrCore" -c "$src/xrCore/$f.cpp" -o "$out/xrCDB/$f.o"
	done
	ar rcs "$out/test_engine.a" "$out"/xrCDB/*.o
fi
$cxx -I"$out/xrCDB" -include "$here/prelude.h" "$here/world_format_test.cpp" "$out/test_engine.a" -o "$out/test"
"$out/test" "$@"
