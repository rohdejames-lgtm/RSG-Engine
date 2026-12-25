#!/bin/bash
# The light slots of phase_ssfx_sss_ext never keep a destroyed light. OLD=1: a light that takes over a slot is not told of its end, as in GAMMA's engine and ours until final9; must fail.
set -e
cd "$(dirname "$0")/../.."; out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
s=src/Layers/xrRender/rendertarget_phase_blur.cpp; tr -d '\r' < $s > "$out/all"
[ -z "$OLD" ] || sed -i '/Without it the slot kept the pointer/{N;d}' "$out/all"
sed -n '/^IC bool SortLights/,/^}/p' "$out/all" | sed 's/^IC //' > "$out/sort.inc"
awk '/^void CRenderTarget::phase_ssfx_sss_ext/{f=1} f&&/static light\* LightSlot/{on=1} f&&/void\* LightData;/{exit} on' "$out/all" > "$out/statics.inc"
awk '/^void CRenderTarget::phase_ssfx_sss_ext/{f=1} f&&/float FadeOut = /{on=1} on&&/RCache.set_Geometry/{exit} on' "$out/all" > "$out/body.inc"
for f in sort statics body; do [ -s "$out/$f.inc" ] || { echo "$f not found in $s"; exit 1; }; done
clang++ -std=c++17 -w -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -I"$out" tests/sss_slots/test.cpp -o "$out/t"
timeout 170 nice -n 19 "$out/t"
