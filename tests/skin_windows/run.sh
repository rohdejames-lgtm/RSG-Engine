#!/bin/sh
# r2_lamp_skin_once: the check of the slide windows of a skinned mesh when it loads. The check before went over every
# index of every window, the one of this tree must give the same answer for every mesh. "run.sh time" prints both costs.
set -e
here=$(cd "$(dirname "$0")" && pwd); cd "$here/../.."; before=ee524245
R=src/Layers/xrRender
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT; cp "$here"/*.cpp "$out"
cut() { awk -v first="$1" 'index($0, first) == 1 { on = 1 } on { print } on && /^}/ { exit }'; }
git show $before:$R/SkeletonX.cpp | cut "bool CSkeletonX::_Once_first(" | sed 's/CSkeletonX::/Old::/' > "$out/old.inc"
cut "bool CSkeletonX::_Once_first(" < $R/SkeletonX.cpp | sed 's/CSkeletonX::/New::/' > "$out/new.inc"
sed -n '/^struct ENGINE_API FSlideWindow$/,/^};/p' src/xrEngine/Fmesh.h | sed 's/ENGINE_API //' > "$out/window.inc"
for f in old new window; do test -s "$out/$f.inc"; done
cd "$out"
if [ "$1" = time ]; then ${CXX:-g++} -std=c++17 -O2 -w windows_test.cpp -o test; ./test time; exit; fi
${CXX:-g++} -std=c++17 -O1 -g -w -fsanitize=address,undefined windows_test.cpp -o test; ASAN_OPTIONS=detect_leaks=0 ./test
