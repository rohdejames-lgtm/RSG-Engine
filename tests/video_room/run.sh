#!/bin/sh
# The room in video memory for r4_textures_direct, without the engine
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
${CXX:-g++} -std=c++17 -O2 -Wall "$here/video_room_test.cpp" -o "$out/test"
"$out/test"
