#!/bin/sh
# The add-on's look at everyone with zones, without the dead. LUAJIT: a luajit program, for example built from src/3rd party/luajit-2.
set -e
here=$(cd "$(dirname "$0")" && pwd)
script="$here/../../mod/GAMMA Script Performance/gamedata/scripts/gamma_perf_enemy.script"
out=$(mktemp); trap 'rm -f "$out"' EXIT
tr -d '\r' < "$script" | sed -n '/^local zone_world = {}/,/^local function make_idiots_is_enemy/p' | sed '$d' > "$out"
CHECK_ONLY=1 "${LUAHOST:-luajit}" "$script"
"${LUAHOST:-luajit}" "$here/leave_dead.lua" "$out"
