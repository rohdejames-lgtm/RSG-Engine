#!/bin/sh
# The grid that finds shared vertices of occlusion geometry against the search through all of them.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
${CXX:-g++} -std=c++17 -O2 -g ${SANITIZE--fsanitize=address,undefined} -Wall -Wextra -I"$here/../../src/xrCDB" \
	"$here/vertex_grid_test.cpp" -o "$out/test"
"$out/test"
