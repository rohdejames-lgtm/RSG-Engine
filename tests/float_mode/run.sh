#!/bin/sh
# FPU::m24r and FPU::m64r of the x64 engine, taken from _math.cpp as they are, against what _control87 did before.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$out"
sed -n '/^#ifdef _M_AMD64/,/^#else/p' "$here/../../src/xrCore/_math.cpp" | tr -d '\r' | sed '1d;$d' > "$out/math_part.h"
grep -q round_to_nearest "$out/math_part.h"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra float_mode_test.cpp -o test
./test
