#!/bin/sh
# Marks of bullets on bodies: the engine's own functions before the change against those of this tree, with 1 to 8
# threads, under Address, UndefinedBehavior and ThreadSanitizer. "run.sh time" prints the cost of a mark.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; cd "$root"
before=af4a17f6 # the last commit without SkinnedVertexCache and mt_wallmarks
R=src/Layers/xrRender
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/* "$R/SkinnedVertexCache.h" "$R/cl_intersect.h" src/xrGame/npc_act_core.h "$out"
mkdir "$out/before"
# The mathematics of the engine; MSVC lets a parameter hide the T of its template
for f in _vector3d _vector2 _vector4 _matrix _matrix33 _fbox _obb _plane _sphere; do cp "src/xrCore/$f.h" "$out"; done
sed -i '/MxMpV/s/Tvector& T)/Tvector\& V)/; /MxMpV/,/^\t}/s/ T\.\([xyz]\)/ V.\1/' "$out/_matrix33.h"
for f in SkeletonCustom.cpp SkeletonX.cpp SkeletonX.h; do git show "$before:$R/$f" > "$out/before/$f"; done
python3 "$here/extract.py" "$out/before/SkeletonCustom.cpp" "$out/before/SkeletonX.cpp" "$out/before/SkeletonX.h" "$out/before.inc"
python3 "$here/extract.py" $R/SkeletonCustom.cpp $R/SkeletonX.cpp $R/SkeletonX.h "$out/now.inc"
awk '/^void CWallmarksEngine::UpdateWallmarks/ { in_it = 1 } in_it && /slot->skeleton_items.erase/ { on = 1 } on { print } on && /^        \);/ { exit }' $R/WallmarksEngine.cpp > "$out/update.inc"
test -s "$out/update.inc"
grep -q wallmark_batch "$out/now.inc"; ! grep -q wallmark_batch "$out/before.inc"
cd "$out"
build() { ${CXX:-g++} -std=c++17 -g -w -fpermissive -pthread "$@"; }
if [ "$1" = time ]; then build -O2 -mavx2 wallmarks_test.cpp -o test; ./test time; exit; fi
build -O1 -fsanitize=address,undefined -fno-sanitize=float-divide-by-zero wallmarks_test.cpp -o test; ./test
build -O1 -fsanitize=thread wallmarks_test.cpp -o tsan; ./tsan
