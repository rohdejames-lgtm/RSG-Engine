#!/bin/sh
# ai_priority_think_share: the plan with the share at 1 against the plan before the change, and the new rule's limits.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -I"$here/../../src/xrEngine" "$here/test.cpp" -o test
./test "$@"
