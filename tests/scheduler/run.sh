#!/bin/sh
# Builds the engine's real scheduler against the stand-ins in this folder and tests it.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
mkdir "$out/xrEngine" "$out/xrCore"
cp "$here"/*.h "$here"/*.cpp "$here"/../../src/xrEngine/xrSheduler.cpp "$here"/../../src/xrEngine/xrSheduler.h \
   "$here"/../../src/xrEngine/xrShedulerPolicy.h "$here"/../../src/xrEngine/ISheduled.h \
   "$here"/../../src/xrEngine/xrShedulerPriority.h "$here"/../../src/xrEngine/xrShedulerAhead.h "$here"/../../src/xrGame/ai_sense_stamp.h "$out/xrEngine"
: > "$out/xrCore/profiler.h"
mv "$out/xrEngine/xrCore_thread_types.h" "$out/xrCore/_thread_types.h"
cd "$out/xrEngine"
flags="-std=c++20 -O1 -g -pthread -Wall -Wno-sign-compare -Wno-format"
${CXX:-g++} $flags -fsanitize=address,undefined scheduler_test.cpp xrSheduler.cpp -o test
./test
# ai_priority: same order without overload, waits and frame times with it
${CXX:-g++} $flags -fsanitize=address,undefined priority_test.cpp xrSheduler.cpp -o priority
./priority
# ai_priority under lasting overload: one state whatever it starts from, the time limit holds, background waits first
${CXX:-g++} $flags -fsanitize=address,undefined overload_test.cpp xrSheduler.cpp -o overload
./overload
# ai_sense_batch: the sense pass, also under the thread sanitizer
${CXX:-g++} $flags -fsanitize=address,undefined sense_test.cpp xrSheduler.cpp -o sense
./sense
${CXX:-g++} $flags -fsanitize=thread sense_test.cpp xrSheduler.cpp -o sense_tsan
./sense_tsan
