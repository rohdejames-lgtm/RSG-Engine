#!/bin/sh
# Compares the shared grass buffer with the per-pass copies it replaced.
# Optional: level.details files for counts and timings on real grass.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.h "$here"/*.cpp "$here"/../../src/Layers/xrRender/DetailInstances.h "$out"
if [ $# -eq 0 ]; then
	${CXX:-g++} -std=c++17 -O1 -g -msse2 -fsanitize=address,undefined -Wall -Wno-class-memaccess "$out/grass_test.cpp" -o "$out/test"
	ASAN_OPTIONS=detect_leaks=0 "$out/test"
else
	${CXX:-g++} -std=c++17 -O2 -msse2 -Wall -Wno-class-memaccess "$out/grass_test.cpp" -o "$out/test"
	"$out/test" "$@"
fi
