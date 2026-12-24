#!/bin/sh
# The parts of the first crash report that need no Windows
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
${CXX:-g++} -std=c++17 -Wall -Wextra -O1 -g -fsanitize=address,undefined "$here/crash_frames_test.cpp" -o "$out/t"
"$out/t"
