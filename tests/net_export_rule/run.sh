#!/bin/sh
# net_update_when_changed: when an NPC or monster writes its state to its ALife record (src/xrGame/net_export_rule.h).
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/net_export_rule_test.cpp "$here"/../../src/xrGame/net_export_rule.h "$out"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g ${SANITIZE--fsanitize=address,undefined} -Wall -Wextra net_export_rule_test.cpp -o test
./test
