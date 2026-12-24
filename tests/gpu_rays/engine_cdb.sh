#!/bin/sh
# engine_cdb.sh OUT: copies the engine's collision code with the stand-ins to OUT and builds OUT/cdb.a
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$1
mkdir -p "$out/xrCDB" "$out/xrCore"
cp "$here"/../../src/xrCDB/*.h "$here"/../../src/xrCDB/*.cpp "$out/xrCDB"
rm "$out/xrCDB/StdAfx.h"
cp "$here"/../../src/xrCore/xrPool.h "$out/xrCore"
cp "$here/stubs/stdafx.h" "$out/xrCDB/stdafx.h"
ln -sf stdafx.h "$out/xrCDB/StdAfx.h"
echo '#include <math.h>' > "$out/xrCDB/Math.h"
ln -sf OPC_AABBTree.h "$out/xrCDB/opc_aabbtree.h"
: > "$out/xrCDB/profiler.h"; : > "$out/xrCore/profiler.h"
cd "$out/xrCDB"
for f in xrCDB xrCDB_ray OPC_AABB OPC_AABBTree OPC_Common OPC_Container OPC_Model OPC_OptimizedTree OPC_Point OPC_TreeBuilders OPC_Triangle; do
	echo $f
done | xargs -P 4 -I@ ${CXX:-g++} -std=c++17 -O2 -g -msse2 -fpermissive -fno-strict-aliasing -w -I. -c @.cpp -o @.o 2>/dev/null
ar rcs ../cdb.a *.o
