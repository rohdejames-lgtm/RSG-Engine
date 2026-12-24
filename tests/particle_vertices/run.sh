#!/bin/sh
# r2_mt_particle_vertices: the sprite code of ParticleEffect.cpp, filled by workers and in draw order as
# before, must give the same bytes; also under ThreadSanitizer. One particle beyond the fog hides only itself. "run.sh time" prints the cost of a sprite.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src="$here/../../src/Layers/xrRender"
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.h "$here"/*.cpp "$src/ClaimedJobs.h" "$out"
cut() { sed -n '/^IC void FillSprite_fpu/,/^#if RENDER == R_R4/p' | sed '$d'; }
cut < "$src/ParticleEffect.cpp" > "$out/stream.inc"
grep -q 'u32 ParticleRenderStream' "$out/stream.inc"
# the code that left out a whole effect when one particle was beyond the fog
git -C "$here" show 9bc2fb68:src/Layers/xrRender/ParticleEffect.cpp | cut > "$out/stream_old.inc"
grep -q 'bool ParticleRenderStream' "$out/stream_old.inc"
cd "$out"
if [ "$1" = time ]; then
	${CXX:-g++} -std=c++17 -O2 -w particle_test.cpp -o test -pthread
	./test time
	exit
fi
${CXX:-g++} -std=c++17 -O1 -g -w -fsanitize=address,undefined particle_test.cpp -o test -pthread
./test
${CXX:-g++} -std=c++17 -O1 -g -w -fsanitize=thread particle_test.cpp -o tsan -pthread
./tsan
