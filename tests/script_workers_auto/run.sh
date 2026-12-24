#!/bin/sh
# The rule behind "lua_workers auto", without the game.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
${CXX:-g++} -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I"$here/../../src/xrGame" \
	"$here/auto_test.cpp" -o "$out/auto_test"
"$out/auto_test"
