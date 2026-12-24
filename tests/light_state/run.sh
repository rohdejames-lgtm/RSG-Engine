#!/bin/sh
# IRenderable::renderable_ROS(), cut out of the engine: threads that ask for a new object at the same moment must all get
# the same light state, and none may be left over. The code before beside it.
set -e
here=$(cd "$(dirname "$0")" && pwd); cd "$here/../.."
before=9bc2fb68; I=src/xrEngine/IRenderable.cpp
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT; mkdir "$out/old"
cut() { awk 'index($0, "IRender_ObjectSpecific* IRenderable::renderable_ROS()") == 1 { on = 1 } on { print } on && /^}/ { exit }'; }
cut < $I > "$out/ros.inc"; git show "$before:$I" | cut > "$out/old/ros.inc"
test -s "$out/ros.inc"; test -s "$out/old/ros.inc"
cp "$here/light_state_test.cpp" "$out"; cp "$here/light_state_test.cpp" "$out/old"
cd "$out"
build() { ${CXX:-g++} -std=c++17 -g -w -pthread "$@"; }
build -O1 -DOLD old/light_state_test.cpp -o before; echo "the code before:"; ./before
echo "now:"; build -O1 -fsanitize=address,undefined light_state_test.cpp -o test; ./test
build -O1 -fsanitize=thread light_state_test.cpp -o tsan; ./tsan
