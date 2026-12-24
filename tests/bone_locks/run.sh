#!/bin/sh
# mt_bones_no_wait: the pose functions of IRenderable.cpp, the loops of the bones task and of the capture, cut out of the
# engine, on five and more threads; the code before beside it. "run.sh time" prints how long the threads wait.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; cd "$root"
before=9bc2fb68; G=src/Layers/xrRender/r__dsgraph_render.cpp; E=src/xrEngine/EngineThreading.cpp; I=src/xrEngine/IRenderable.cpp
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT; mkdir "$out/old"
cp "$here"/*.h "$here"/*.cpp "$out"; cp "$here"/*.h "$here"/*.cpp "$out/old"
from() { awk -v first="$1" 'index($0, first) { on = 1 } on { print }'; }
upto() { awk -v last="$1" 'index($0, last) { exit } { print }'; }
task() { from "$1" | awk '/^}/ { exit } { print }'; }
{ echo 'int mt_bones_no_wait = 0;'; from "// The caller holds renderable_lock" < $I; } > "$out/renderable.inc"
git show "$before:$I" | from "void IRenderable::renderable_Render_safed" > "$out/old/renderable.inc"
task "// mt_bones_no_wait: the objects" < $E > "$out/bones.inc"
git show "$before:$E" | task "#ifndef DEBUG" > "$out/old/bones.inc"
from "const auto draw_object = " < $G | upto "// Determine visibility for dynamic" > "$out/capture_begin.inc"
from "|| (ShaderBus::tint_lane && ShaderBus::tint_lane->bound_forced);" < $G | sed 1d | awk '{ print } /^\t*break;$/ { if (++n == 2) exit }' > "$out/capture_middle.inc"
from "// The bones task and the other views work" < $G | upto "#endif" > "$out/capture_end.inc"
git show "$before:$G" | from "|| (ShaderBus::tint_lane && ShaderBus::tint_lane->bound_forced);" | sed 1d | awk '{ print } /^\t*break;$/ { exit }' > "$out/old/capture_middle.inc"
for f in renderable bones capture_begin capture_middle capture_end old/renderable old/bones old/capture_middle; do test -s "$out/$f.inc"; done
cd "$out"
build() { ${CXX:-g++} -std=c++17 -g -w -fpermissive -pthread "$@"; }
build -O1 -DOLD old/bone_locks_test.cpp -o before; build -O1 bone_locks_test.cpp -o now
if [ "$1" = time ]; then echo "before:"; ./before time; echo "now:"; ./now time; exit; fi
echo "the code before:"; ./before; build -O1 -fsanitize=address,undefined bone_locks_test.cpp -o test; echo "now:"; ./test
build -O1 -fsanitize=thread bone_locks_test.cpp -o tsan; ./tsan
