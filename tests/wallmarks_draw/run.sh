#!/bin/sh
# r2_mt_wallmarks: the real WallmarksEngine.cpp, marks written by a worker and by the render thread, must
# give the same draws in the same order, a body that moved out of view and back keeps its marks; also with a
# second thread adding marks, under ThreadSanitizer. The same triangles in parts, direct and indexed.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src="$here/../../src/Layers/xrRender"
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.h "$here"/*.cpp "$src/ClaimedJobs.h" "$src/WallmarksEngine.h" "$src/WallmarkIndex.h" "$out"
sed '/#include "\.\.\/\.\./d; /#include "SkeletonCustom.h"/d' "$src/WallmarksEngine.cpp" > "$out/WallmarksEngine.cpp"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g -w -fpermissive -fsanitize=address,undefined *.cpp -o test -pthread
./test
mkdir old
git -C "$here" show 9bc2fb68:src/Layers/xrRender/WallmarksEngine.cpp | sed '/#include "\.\.\/\.\./d; /#include "SkeletonCustom.h"/d' > old/WallmarksEngine.cpp
git -C "$here" show 9bc2fb68:src/Layers/xrRender/WallmarksEngine.h > old/WallmarksEngine.h
cp stdafx.h WallmarkIndex.h wallmark_test.cpp old
${CXX:-g++} -DOLD -std=c++17 -O1 -w -fpermissive old/*.cpp -o before -pthread
./before
test "$(./before draws)" = "$(./test draws)"
echo "same draws as the old code while nobody moves: $(./test draws)"
${CXX:-g++} -std=c++17 -O1 -g -w -fpermissive -fsanitize=thread *.cpp -o tsan -pthread
./tsan
