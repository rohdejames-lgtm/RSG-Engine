#!/bin/sh
# The nodes of the collision tree with 32 bytes (links of 32 bits) against those with 40: the engine's own files of
# src/xrCDB, before and now, must answer every question alike.
#   run.sh         rays, sight rays, boxes, turned boxes and frustums of the engine and the colliders of OPCODE
#   run.sh time    the time of a question, before and now in turns
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..
before=${OLD_COMMIT:-7da4d752} # the last commit with nodes of 40 bytes
out=${OUT:-$(mktemp -d)}; [ -n "$OUT" ] || trap 'rm -rf "$out"' EXIT
files="xrCDB xrCDB_ray xrCDB_box xrCDB_frustum OPC_AABB OPC_AABBTree OPC_Common OPC_Container OPC_Model OPC_OptimizedTree OPC_Point OPC_Plane OPC_OBB OPC_Ray OPC_Matrix3x3 OPC_Matrix4x4 OPC_TreeBuilders OPC_Triangle OPC_Collider OPC_VolumeCollider OPC_RayCollider OPC_SphereCollider OPC_AABBCollider OPC_OBBCollider OPC_PlanesCollider OPC_TreeCollider"
[ -z "$SANITIZE" ] || extra="-fsanitize=address,undefined -fno-sanitize=vptr,alignment"
for way in before now; do
	d=$out/$way/xrCDB; mkdir -p "$d" "$out/$way/xrCore"
	for f in $(cd "$root/src/xrCDB" && ls *.h *.cpp | grep -vi '^stdafx\|^frustum'); do
		if [ $way = now ]; then cat "$root/src/xrCDB/$f"; else git -C "$root" show "$before:src/xrCDB/$f"; fi | tr -d '\r' |
			sed 's/#include <windowsx\{0,1\}\.h>//; s/<Math\.h>/<math.h>/; s/"opc_aabbtree\.h"/"OPC_AABBTree.h"/; /include "\(\.\.\/xrCore\/\)\{0,1\}profiler\.h"/d; /load_times\.h"/d; s/#include "Frustum\.h"/#include "frustum.h"/' > "$d/$f"
	done
	cp "$root/src/xrCore/xrPool.h" "$out/$way/xrCore"; cp "$here/frustum.h" "$here/tree_nodes_test.cpp" "$d"
	{ cat "$here/more.h"; sed '/^#pragma once/d; s/static cpu_id ID/inline cpu_id ID/; s/free(p); p = 0/test_free((void*)p); p = 0/; s/(T\*)calloc(n, sizeof(T))/(T*)test_alloc(n * sizeof(T))/; s/do { free(ptr)/do { test_free((void*)(ptr))/; /^struct Fobb;/d' "$here/../gpu_rays/stubs/stdafx.h"; } > "$d/stdafx.h"
	sed -i 's/^#include "Opcode.h"/&\n#include "frustum.h"/' "$d/stdafx.h"
	old=; [ $way = now ] || old=-DOLD
	(cd "$d" && for f in $files tree_nodes_test; do echo $f; done | nice -n 19 xargs -P 4 -I@ ${CXX:-g++} -std=c++17 -O2 -msse2 -falign-functions=64 -falign-loops=32 -fpermissive -fno-strict-aliasing -ffp-contract=off -w -pthread $old $extra -I. -c @.cpp -o @.o)
	(cd "$d" && ${CXX:-g++} $extra -pthread *.o -o ../test)
done
if [ "$1" = time ]; then
	# both in turns; the middle one of the differences of the rounds. PIN="taskset -c 5" makes it calmer
	for i in 1 2 3 4 5 6 7 8 9 10 11; do for place in 0 16; do for way in before now; do
		$PIN nice -n 19 "$out/$way/test" time $place 2> /dev/null | sed "s/^/$way $place $i /"
	done; done; done | awk '{ t[$1, $2, $3, $4] = $5; if ($1 == "now") print $4, $2, ($5 / t["before", $2, $3, $4] - 1) * 100, $5 }' | sort -k1,1 -k2,2n -k3,3g |
		awk '{ k = $1 " " $2; if (k != last && n) show(); if (k != last) n = 0; last = k; d[++n] = $3; ns[n] = $4 } END { show() }
			function show() { m = int((n + 1) / 2); printf "triangles,question: %-22s nodes at %2d: %+5.1f %% (%.0f ns)\n", substr(last, 1, index(last, " ") - 1), substr(last, index(last, " ") + 1), d[m], ns[m] }'
	exit
fi
nice -n 19 "$out/before/test" > "$out/before.txt"; nice -n 19 "$out/now/test" > "$out/now.txt"
cmp "$out/before.txt" "$out/now.txt" && echo "tree_nodes: the same answers as before the change, $(wc -l < "$out/now.txt") sums over $(awk '{ for (i = 1; i < NF; ++i) if ($(i + 1) == "hits,") n += $i } END { print n }' "$out/now.txt") hits"
