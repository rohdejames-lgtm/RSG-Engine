#!/bin/sh
# r2_sort_keys: the code between the marks in r__dsgraph_render.cpp must leave a list of packets in the very order
# std::sort leaves it in, also with many equal keys; and how long both take.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
tr -d '\r' < "$here/../../src/Layers/xrRender/r__dsgraph_render.cpp" | sed -n '/^\/\/ r2_sort_keys begin/,/^\/\/ r2_sort_keys end/p' > "$out/sort.inc"
test -s "$out/sort.inc"
${CXX:-g++} -std=c++17 -O2 -w -I"$out" "$here/sort_test.cpp" -o "$out/t"
"$out/t"
