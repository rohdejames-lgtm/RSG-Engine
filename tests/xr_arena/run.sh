#!/bin/sh
# Builds the script memory chunk map with gcc and tests it, also under ThreadSanitizer.
# The Windows part (reserving, committing, the thread flag) is in xr_alloc.c and is not built here.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.c "$here/../../src/3rd party/luajit-2/src/xr_arena.h" "$out"
cd "$out"
${CC:-gcc} -std=c99 -O1 -g -fsanitize=address,undefined -Wall -Wextra xr_arena_test.c -o test -pthread
./test
${CC:-gcc} -std=c99 -O1 -g -fsanitize=thread -Wall xr_arena_test.c -o test_tsan -pthread
./test_tsan
