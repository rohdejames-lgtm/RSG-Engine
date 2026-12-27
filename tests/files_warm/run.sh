#!/bin/sh
# files_warm_list: the text of the list and the rules for the next session (src/xrCore/files_warm_list.h).
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/files_warm_test.cpp "$here"/../../src/xrCore/files_warm_list.h "$out"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g ${SANITIZE--fsanitize=address,undefined} -Wall -Wextra files_warm_test.cpp -o test
./test
