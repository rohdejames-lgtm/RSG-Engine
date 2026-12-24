#!/bin/sh
# Builds the engine's real occlusion map file against the stand-ins in this folder and
# compares its depth levels and its test with the code from before the port.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.h "$here"/*.cpp "$here"/../../src/Layers/xrRender/occRasterizer.cpp \
   "$here"/../../src/Layers/xrRender/occRasterizer.h "$out"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g -msse2 -fsanitize=address,undefined -Wall -Wno-unknown-pragmas hom_test.cpp occRasterizer.cpp -o test
./test
