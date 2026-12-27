#!/bin/sh
# trade_lists_once: the table that keeps worked-out lists (src/xrGame/kept_lists.h): what is found, what makes room
# when it is full, and that a key with other data or another state of the settings is not found.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/trade_lists_test.cpp "$here"/../../src/xrGame/kept_lists.h "$out"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g ${SANITIZE--fsanitize=address,undefined} -Wall -Wextra trade_lists_test.cpp -o test
./test
