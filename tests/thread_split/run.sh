#!/bin/sh
# mt_ccd (which cores for which thread), mt_frame_log (the table) and the game thread's hand-over, without Windows.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src="$here/../../src"
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
mkdir -p "$out/xrEngine" "$out/xrCore" "$out/3rd party/HybridDetect"
cp "$here"/*.cpp "$out"
cp "$here/HybridDetect.h" "$out/3rd party/HybridDetect"
cp "$src"/xrCore/thread_plan.h "$out/xrCore"
cp "$src"/xrEngine/frame_log_core.h "$src"/xrEngine/job_thread.h "$out/xrEngine"
cd "$out"
flags="-std=c++17 -O1 -g -pthread -Wall -Wextra -I$out"
${CXX:-g++} $flags -fsanitize=address,undefined thread_split_test.cpp -o test
./test
${CXX:-g++} $flags -fsanitize=thread thread_split_test.cpp -o test_tsan
./test_tsan
