#!/bin/sh
# Grass shaders of both formats (see DetailInstances.h).
#   run.sh                      data for old shaders against the engine of 16 December
#   run.sh WORKDIR ARCHIVE ...  also compiles the shaders, arguments as in shaders.py;
#                               needs $WINE, WORKDIR/hlslc.exe and d3dcompiler_47.dll there
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/../grass/stubs.h "$here"/old_format_test.cpp "$here"/../../src/Layers/xrRender/DetailInstances.h "$out"
${CXX:-g++} -std=c++17 -O1 -g -msse2 -fsanitize=address,undefined -Wall -Wno-class-memaccess "$out/old_format_test.cpp" -o "$out/test"
ASAN_OPTIONS=detect_leaks=0 "$out/test"
[ $# -lt 2 ] && exit 0
work=$1; archive=$2; shift 2
python3 "$here/shaders.py" "$archive" "$work" "$@"
