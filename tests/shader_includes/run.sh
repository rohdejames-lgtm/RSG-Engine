#!/bin/sh
# Sums of shader sources with their includes: ShaderSourceCRC.cpp of this tree against the one before, which opened
# every include again, over random trees of files with cycles, missing files, odd lines and long lines.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; cd "$root"
before=3472f396
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$here"/stdafx.h src/xrCore/ShaderSourceCRC.h src/xrCore/load_times.h "$out"
cut() { tr -d '\r' | sed '/^#include "/d;s/getShaderSourceCrc32/'"$1"'/'; }
git show "$before:src/xrCore/ShaderSourceCRC.cpp" | cut old_sum > "$out/before.inc"
cut new_sum < src/xrCore/ShaderSourceCRC.cpp | grep -v '^#include' > "$out/now.inc"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g ${SANITIZE--fsanitize=address,undefined} -Wall test.cpp -o test
./test
