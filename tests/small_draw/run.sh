#!/bin/sh
# Small fixes of the drawing: source sums of shaders that include themselves, padded rows of a mapped texture, the known
# rasterizer states. Real code cut out of the engine, beside the code before where there is one.
set -e
here=$(cd "$(dirname "$0")" && pwd); cd "$here/../.."; before=9bc2fb68
S=src/Layers/xrRenderDX10/StateManager/dx10StateManager; C=src/xrCore/ShaderSourceCRC.cpp
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT; cp "$here"/*.cpp "$out"
code() { grep -v '^#include'; }
code < $C > "$out/crc.inc"; git show $before:$C | code > "$out/crc_old.inc"
code < $S.cpp > "$out/state.inc"; git show $before:$S.cpp | code > "$out/state_old.inc"
header() { grep -v '^#pragma once\|dx10StateManager_included\|^class CBackend;'; }
header < $S.h > "$out/state_h.inc"; git show $before:$S.h | header > "$out/state_old_h.inc"
sed -n '/^\/\/ The driver may pad/,/^#endif/p' src/Layers/xrRender/r__screenshot.cpp | sed '$d' > "$out/pixels.inc"
cd "$out"
for t in crc pixels state; do test -s $t.inc; ${CXX:-g++} -std=c++17 -O1 -g -w -fpermissive -fsanitize=address,undefined ${t}_test.cpp -o $t; ASAN_OPTIONS=detect_leaks=0 ./$t; done
