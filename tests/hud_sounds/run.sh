#!/bin/sh
# The sounds of a weapon (HudSound.h, HudSound.cpp): with snd_idle_skip 1 every playing sound gets the same positions as with 0
set -e
here=$(cd "$(dirname "$0")" && pwd); src=$here/../../src/xrGame
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here/hud_sounds_test.cpp" "$out"; tr -d '\r' < "$src/HudSound.h" | sed 's/^class /struct /' > "$out/HudSound.h"; tr -d '\r' < "$src/HudSound.cpp" > "$out/c"
{ grep '^int g_snd_idle_skip' "$out/c"
  sed -n '/^void HUD_SOUND_ITEM::\(DestroySound\|PlaySound\|StopSound\)/,/^}/p;/^\(void\|HUD_SOUND_ITEM\*\) HUD_SOUND_COLLECTION::\(FindSoundItem\|PlaySound\|StopSound\|SetPosition\|StopAllSounds\)/,/^}/p;/^HUD_SOUND_COLLECTION::~/,/^}/p' "$out/c"
  sed -n '/^HUD_SOUND_COLLECTION_LAYERED::~/,/^}/p;/^void HUD_SOUND_COLLECTION_LAYERED::\(StopAllSounds\|StopSound\|SetPosition\|UpdateAllSoundsPositions\|UnLoadSound\)/,/^}/p' "$out/c"
  # without the question to the scripts
  sed -n '/^void HUD_SOUND_COLLECTION_LAYERED::PlaySound/,/^}/p' "$out/c" | sed '/^\t::luabind::functor/,/^\tauto it = /{/^\tauto it = /!d}'; } > "$out/part.h"
[ -z "$MUTATE" ] || sed -i "$MUTATE" "$out/part.h"
${CXX:-g++} -std=c++17 -O2 -w -pthread "$out/hud_sounds_test.cpp" -o "$out/test"; "$out/test"
