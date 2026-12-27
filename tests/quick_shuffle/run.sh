#!/bin/sh
# ph_quick_shuffle: the small generator cut out of the solver (quickstep.cpp): numbers in range, every order of a
# few rows about equally often, and a shuffle keeps every row.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
tr -d '\r' < "$here/../../src/3rd party/ode/ode/src/quickstep.cpp" | sed -n '/^struct QuickRandom$/,/^};$/p' > "$out/cut.inc"
grep -q 'unsigned below' "$out/cut.inc"
cp "$here"/quick_shuffle_test.cpp "$out"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g ${SANITIZE--fsanitize=address,undefined} -Wall -Wextra quick_shuffle_test.cpp -o test
./test
