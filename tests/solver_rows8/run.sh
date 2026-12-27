#!/bin/sh
# ph_solver_rows8: the sums of eight rows side by side (cut out of lcp.cpp) must have the very bits that dDot of the
# library (fastdot.c) gives for each row, for random matrices of all sizes up to 200 and hard numbers; and the time
# of both on small and large sizes.
set -e
here=$(cd "$(dirname "$0")" && pwd)
ode="$here/../../src/3rd party/ode/ode/src"
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
tr -d '\r' < "$ode/lcp.cpp" | sed -n '/^\/\/ rows8 begin/,/^\/\/ rows8 end/p' > "$out/rows8.inc"
grep -q dDotRows8 "$out/rows8.inc"
tr -d '\r' < "$ode/fastdot.c" | grep -v '^#include' > "$out/fastdot.inc"
# no -ffast-math and no fused multiply-add: the engine is built with /fp:precise
${CXX:-g++} -std=c++17 -O2 -ffp-contract=off -w -I"$out" "$here/rows8_test.cpp" -o "$out/t"
"$out/t"
