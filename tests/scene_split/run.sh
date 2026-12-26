#!/bin/sh
# r2_mt_render_dynamic: moving things of the main view in several command lists; r2_mt_lamp_casters: casters of a lamp in its own task. The
# engine's r4_scene.h and the lamp part of lights_render.cpp, against the code before and with 1 to 8 threads.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; cd "$root"
before=9bc2fb68
R=src/Layers/xrRender
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT; mkdir "$out/old"
cp "$here"/*.h "$here"/*.cpp "$R/ClaimedJobs.h" "$out"; cp "$here"/*.h "$here"/*.cpp "$R/ClaimedJobs.h" "$out/old"
scene() { sed '/#include "\.\.\//d'; }
structs() { awk '/^static bool light_volume_offscreen|^bool light_volume_offscreen|^void begin_lamp_view/ { skip = 1 } skip { if (/^}/) skip = 0; next } /^void swap_static_graph/ { on = 1 } on && /^}$/ && seen { exit } on { print } /^struct ShadowLightBatchEntry/ { seen = 1 } seen && /^};/ { exit }'; }
lamps() { awk 'index($0, "static constexpr u32 MaxLightBatchSize") { on = 1 } on && /LocalShadowAtlas atlas|const auto light_spots/ { exit } on { print }' | sed '$d'; }
scene < src/Layers/xrRenderPC_R4/r4_scene.h > "$out/r4_scene.h"; git show "$before:src/Layers/xrRenderPC_R4/r4_scene.h" | scene > "$out/old/r4_scene.h"
cp "$R/render_context_defs.h" "$out"; git show "$before:$R/render_context_defs.h" > "$out/old/render_context_defs.h"
structs < $R/lights_render.cpp > "$out/structs.inc"; git show "$before:$R/lights_render.cpp" | structs > "$out/old/structs.inc"
lamps < $R/lights_render.cpp > "$out/lamps.inc"; git show "$before:$R/lights_render.cpp" | lamps > "$out/old/lamps.inc"
cd "$out"
build() { ${CXX:-g++} -std=c++17 -g -w -fpermissive -pthread "$@"; }
for t in scene lamps; do
	build -O1 -DOLD -I old old/${t}_test.cpp -o before
	build -O1 -fsanitize=address,undefined ${t}_test.cpp -o test; ./test
	test "$(./before draws)" = "$(./test draws)"; echo "$t, the code before: $(./before draws), the same"
	build -O1 -fsanitize=thread ${t}_test.cpp -o tsan; ./tsan
done
