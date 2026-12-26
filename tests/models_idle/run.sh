#!/bin/sh
# Which base models r__models_idle_levels gives up between levels: the rules of the engine, without the engine
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
${CXX:-g++} -std=c++17 -O1 -Wall "$here/models_idle_test.cpp" -o "$out/test"
"$out/test"
