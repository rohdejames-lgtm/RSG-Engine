#!/bin/sh
# Builds the compare mode bookkeeping with g++ and tests it, also under ThreadSanitizer.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$here"/../../src/xrGame/ai_compare_core.h "$out"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra ai_compare_test.cpp -o test -pthread
./test
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=thread -Wall ai_compare_test.cpp -o test_tsan -pthread
./test_tsan
