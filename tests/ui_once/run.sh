#!/bin/sh
# ui_script_dialogs_once: CDialogHolder::OnFrame of this tree against the one before, with dialogs that open, close and
# delete each other while they are updated.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; cd "$root"
before=af4a17f6
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/ui_once_test.cpp "$out"
cut() { tr -d '\r' | sed -n '/^void CDialogHolder::AddNewDialogs/,/^}/p;/^void CDialogHolder::OnFrame/,/^}/p;/^void CDialogHolder::AddDialogToRender/,/^}/p;/^void CDialogHolder::RemoveDialogToRender/,/^}/p'; }
git show "$before:src/xrGame/UIDialogHolder.cpp" | cut > "$out/before.inc"
cut < src/xrGame/UIDialogHolder.cpp > "$out/now.inc"
grep -q AddNewDialogs "$out/now.inc"; grep -q OnFrame "$out/before.inc"
cd "$out"
${CXX:-g++} -std=c++17 -g -O1 -Wall -fsanitize=address,undefined ui_once_test.cpp -o test
./test
