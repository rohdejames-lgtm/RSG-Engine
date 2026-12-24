#!/bin/sh
# Builds the engine's real scheduler against the stand-ins in this folder and tests it.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
mkdir "$out/xrEngine" "$out/xrCore"
cp "$here"/*.h "$here"/*.cpp "$here"/../../src/xrEngine/xrSheduler.cpp "$here"/../../src/xrEngine/xrSheduler.h \
   "$here"/../../src/xrEngine/xrShedulerPolicy.h "$here"/../../src/xrEngine/ISheduled.h "$out/xrEngine"
: > "$out/xrCore/profiler.h"
cd "$out/xrEngine"
${CXX:-g++} -std=c++20 -O1 -g -fsanitize=address,undefined -Wall -Wno-sign-compare -Wno-format scheduler_test.cpp xrSheduler.cpp -o test
./test
