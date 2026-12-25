#!/bin/sh
# The collision tree builder of the engine, built with g++: the direct builder against the one with the generic
# tree (same nodes byte for byte), and both against the sources before the change.
#   run.sh         the comparison
#   run.sh time    the time of both for a few million triangles, on all cores
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..
before=${OLD_COMMIT:-3b7cfd4f} # the last commit without the direct builder
out=${OUT:-$(mktemp -d)}; [ -n "$OUT" ] || trap 'rm -rf "$out"' EXIT
files="OPC_Types.h OPC_Point.h OPC_Matrix3x3.h OPC_Matrix4x4.h OPC_Container.h OPC_Triangle.h OPC_AABB.h OPC_Common.h OPC_AABBTree.h OPC_OptimizedTree.h OPC_Model.h OPC_TreeBuilders.h OPC_AABB.cpp OPC_Triangle.cpp OPC_AABBTree.cpp OPC_TreeBuilders.cpp OPC_OptimizedTree.cpp OPC_Model.cpp"
for way in now before; do
	d=$out/$way; mkdir -p "$d/xrCDB" "$d/xrCore"
	for f in $files; do
		if [ $way = now ]; then cat "$root/src/xrCDB/$f"; else git -C "$root" show "$before:src/xrCDB/$f"; fi | tr -d '\r' > "$d/xrCDB/$f"
	done
	[ -e "$d/xrCDB/opc_aabbtree.h" ] || cp "$d/xrCDB/OPC_AABBTree.h" "$d/xrCDB/opc_aabbtree.h" # the name TreeBuilders.h asks for
	cp "$root/src/xrCore/xrPool.h" "$d/xrCore"; cp "$here/stand_in.h" "$d/xrCDB/stdafx.h"; cp "$here/tree_build_test.cpp" "$d/xrCDB"
done
build() { ${CXX:-g++} -std=c++17 -w -fpermissive -fno-strict-aliasing -pthread -I. "$@"; }
(cd "$out/now/xrCDB" && build -O2 tree_build_test.cpp -o ../test)
if [ "$1" = time ]; then "$out/now/test" time $2 > /dev/null; exit; fi
(cd "$out/before/xrCDB" && build -O2 -DOLD tree_build_test.cpp -o ../test)
"$out/now/test" > "$out/now.txt"; "$out/before/test" > "$out/before.txt"
cmp "$out/now.txt" "$out/before.txt" && echo "tree_build: the same nodes as before the change, $(wc -l < "$out/now.txt") cases"
if [ -z "$NO_SANITIZERS" ]; then
	(cd "$out/now/xrCDB" && build -O1 -g -fsanitize=address,undefined -fno-sanitize=vptr tree_build_test.cpp -o ../asan && build -O1 -g -fsanitize=thread tree_build_test.cpp -o ../tsan)
	"$out/now/asan" > /dev/null; "$out/now/tsan" > /dev/null
fi
