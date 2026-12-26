#!/bin/sh
# r2_mt_lamps_ahead and r2_lamp_casters_in_view: the engine's r4_lamps_ahead.h with 1 to 12 threads, and LampView from
# r__dsgraph_manager.h against points of random shadows. SAN=1 adds the thread sanitizer.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; cd "$root"
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
sed '/#include "\.\.\//d' src/Layers/xrRenderPC_R4/r4_lamps_ahead.h > "$out/r4_lamps_ahead.h"
awk '/^struct LampView/ { on = 1 } on { print } on && /^};/ { exit }' src/Layers/xrRender/r__dsgraph_manager.h > "$out/lamp_view.inc"
cp "$here/test.cpp" src/Layers/xrRender/render_context_defs.h "$out"; cd "$out"
${CXX:-g++} -std=c++17 -O2 -g -w -pthread ${SAN:+-fsanitize=thread} test.cpp -o test; ./test
