#!/bin/sh
# The answers of script_help_export.cpp against the game's own scripts, with the tree's LuaJIT and luabind and with sanitizers.
# MERGED: scripts folder of the installation, BASE: scripts from the game's archives. JOBS: compilers at once.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
game=${GAME:-"$root/../game"}
base=${BASE:-"$game/unpacked/scripts"}
merged=${MERGED:-"$(ls -td "$game"/test-*-full 2>/dev/null | head -1)/gamedata/scripts"}
[ -f "$base/xr_hear.script" ] || { echo "tests/script_help: no scripts of the game in $base, set BASE and MERGED" >&2; exit 1; }
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
export ASAN_OPTIONS=detect_leaks=0 JOBS=${JOBS:-2} TESTS="$here"
# Without MSVC's number suffix and the engine's types
sed 's/ui32/u/; /xr_token/d' "$root/src/xrServerEntities/ai_sounds.h" > "$out/ai_sounds_plain.h"
danger=$(ls "$merged/xr_danger.script" "$base/xr_danger.script" 2>/dev/null | head -1)
line=$(grep -m1 's_type == "WPN_hit"' "$danger" | tr -d '\r')
{ echo '#define DANGER_LINE R"lua(function danger_wants(s_type, dist)'; echo "$line"; echo 'return false end return true end)lua"'; } > "$out/danger_line.h"
export CPATH="$out"
LJFLAGS="-DLUA_USE_ASSERT" LBFLAGS="-O1 -include danger_line.h -fsanitize=address,undefined -fno-sanitize=vptr -fno-sanitize-recover=undefined" \
  "$here/../luabind_calls/build.sh" "$out/checked" sound_filter_test.cpp evaluators_test.cpp
for test in sound_filter_test evaluators_test; do "$out/checked/$test" "$merged" "$base"; done
echo "tests/script_help: ok"
