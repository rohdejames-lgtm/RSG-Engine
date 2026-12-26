#!/bin/sh
# What a texture costs in RAM and on the render thread: staging copy against made in video memory by a worker.
# Windows only, no window. Takes 480 MB of video memory for a few seconds
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
${CXX:-g++} -std=c++17 -O2 -Wall "$here/texture_direct_test.cpp" -o "$out/test.exe" -ld3d11 -ldxgi -ldxguid -lpsapi -static
for mode in staging drawn direct; do "$out/test.exe" $mode; done
