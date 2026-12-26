#!/bin/sh
# The decisions of r4_skies_when_needed, without the engine
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
${CXX:-g++} -std=c++17 -O2 -Wall "$here/sky_rules_test.cpp" -o "$out/test"
"$out/test"
