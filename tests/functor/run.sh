#!/bin/sh
# Cuts find_loaded_object out of the engine's script_engine.cpp, builds it against the small Lua
# stand-in in functor_test.cpp and compares its answers with the full lookup it stands in for.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
awk '/^static bool find_loaded_object/{on=1} on{print} on&&/^}/{exit}' \
   "$here"/../../src/xrServerEntities/script_engine.cpp > "$out/find_loaded_object.inl"
test -s "$out/find_loaded_object.inl"
cp "$here"/functor_test.cpp "$out"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall functor_test.cpp -o test
./test
