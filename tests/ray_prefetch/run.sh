#!/bin/sh
# mt_bullets_rays: hits traced ahead against the level mesh give the serial result. Also run with the thread sanitizer.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
flags="-std=c++17 -O1 -g -pthread -Wall -I$here/../../src/xrCDB"
${CXX:-g++} $flags -fsanitize=address,undefined "$here/ray_prefetch_test.cpp" -o "$out/test"
"$out/test"
${CXX:-g++} $flags -fsanitize=thread "$here/ray_prefetch_test.cpp" -o "$out/test_tsan"
"$out/test_tsan"
