#!/bin/sh
# game.hud_marker_sleep and hud_marker_sleep_far: which updates of a marker the engine leaves out, the functions cut out of this tree
# (and, for the first, out of the one before) against the conditions written down once more.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; cd "$root"
before=bafaa72f
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cut() { tr -d '\r' | sed -n "/^$1/,/^}/p"; }
cut 'int hud_marker_point(' < src/xrGame/level_script.cpp > "$out/point.inc"
cut 'bool hud_marker_far(' < src/xrGame/level_script.cpp >> "$out/point.inc"
grep -q 'hud_marker_far' "$out/point.inc"; grep -q 'world2ui' "$out/point.inc"
cut 'CUIDialogWndEx::CUIDialogWndEx()' < src/xrGame/ui/UIScriptWnd.cpp > "$out/now.inc"
cut '[a-z]* CUIDialogWndEx::sleep' < src/xrGame/ui/UIScriptWnd.cpp >> "$out/now.inc"
git show "$before:src/xrGame/ui/UIScriptWnd.cpp" | cut 'CUIDialogWndEx::CUIDialogWndEx()' > "$out/before.inc"
git show "$before:src/xrGame/ui/UIScriptWnd.cpp" | cut '[a-z]* CUIDialogWndEx::sleep' >> "$out/before.inc"
[ "$(grep -c sleep_far "$out/now.inc")" -gt 0 ]; grep -q sleeps_offscreen "$out/before.inc"
cp "$here/hud_marker_test.cpp" "$out"; cd "$out"
${CXX:-g++} -std=c++17 -g -O1 -Wall -Wextra -fsanitize=address,undefined hud_marker_test.cpp -o test
./test
