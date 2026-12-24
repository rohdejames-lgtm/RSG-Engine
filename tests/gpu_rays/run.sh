#!/bin/sh
# Sight rays: the full ray query, ray_query_sight (sight_rays) and a compute shader on a real card (Vulkan).
#   run.sh [ANOMALY FOLDER] [LEVEL] [part of the card's name]
# Without the game's files, a card or glslc the parts that need them are left out.
set -e
here=$(cd "$(dirname "$0")" && pwd)
game=${1:-$here/../../../game/anomaly}; level=${2:-l01_escape}; card=${3:-NVIDIA}
out=${OUT:-$(mktemp -d)}; [ -n "$OUT" ] || trap 'rm -rf "$out"' EXIT
command -v glslc >/dev/null || { echo "no glslc: skipped"; exit 0; }
glslc -x hlsl -fshader-stage=compute -fhlsl-iomap \
	-fresource-set-binding t0 0 0 t1 0 1 t2 0 2 t3 0 3 t4 0 4 u0 0 5 b0 0 6 \
	-O -o "$out/rays.spv" "$here/sight_rays.cs"
[ -d "$game/db" ] || { echo "shader compiles; no game files, rest skipped"; exit 0; }
[ -f "$out/cdb.a" ] || "$here/engine_cdb.sh" "$out"
get() { [ -f "$out/$3" ] || python3 -I "$here/db_extract.py" "$1" "$2" "$out/$3"; }
get "$game/db/levels/level_$level.db0" "$level/level.cform" "$level.cform"
get "$game/db/levels/level_$level.db0" "$level/level.ai" "$level.ai"
get "$game/db/files.db0" gamemtl.xr gamemtl.xr
${CXX:-g++} -std=c++17 -O2 -g -msse2 -fpermissive -fno-strict-aliasing -w -fno-diagnostics-show-caret -I"$out/xrCDB" "$here/gpu_rays_test.cpp" "$out/cdb.a" -lvulkan -o "$out/test"
"$out/test" "$out/$level.cform" "$out/$level.ai" "$out/gamemtl.xr" "$out/rays.spv" "$card"
