#!/bin/sh
# Skinned draws: CSkeletonX::_Render and the constant buffer before the change against those of this tree. Every draw
# must see the same constants, bit by bit. "run.sh time" prints the cost of a draw.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; cd "$root"
before=9bc2fb68 # the last commit that sent bone matrices vector by vector
R=src/Layers/xrRender; D=src/Layers/xrRenderDX10
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$here"/*.h "$here"/*.inc "$here/../wallmarks/math_part.h" "$R/BonePalette.h" "$out"
for f in _vector3d _vector2 _vector4 _matrix _matrix33 _fbox _obb _plane _sphere; do cp "src/xrCore/$f.h" "$out"; done
sed -i '/MxMpV/s/Tvector& T)/Tvector\& V)/; /MxMpV/,/^\t}/s/ T\.\([xyz]\)/ V.\1/' "$out/_matrix33.h"
git show "$before:$R/SkeletonX.cpp" > "$out/old_skin.cpp"
git show "$before:$D/dx10ConstantBuffer_impl.h" > "$out/old_buffer.h"
cp "$D/dx10ConstantBuffer_impl.h" "$out/new_buffer.h"
cut() { awk -v first="$2" 'index($0, first) == 1 { on = 1 } on { print } on && /^}/ { exit }' "$1"; }
cut "$out/old_skin.cpp" "void CSkeletonX::_Render(" > "$out/old_render.inc"
cut "$R/SkeletonX.cpp" "void CSkeletonX::_Render(" > "$out/new_render.inc"
cut "$R/R_Backend.cpp" "const CBackend::SkinnedConstants& CBackend::skinned_constants()" > "$out/new_lookup.inc"
cut "$R/R_Backend.cpp" "R_constant* CBackend::base_texture_constant()" >> "$out/new_lookup.inc"
for f in old_render new_render new_lookup; do test -s "$out/$f.inc"; done
cd "$out"
build() { ${CXX:-g++} -std=c++17 -g -w -fpermissive -pthread "$@"; }
if [ "$1" = time ]; then build -O2 palette_test.cpp -o test; ./test time; exit; fi
build -O1 -fsanitize=address,undefined palette_test.cpp -o test; ASAN_OPTIONS=detect_leaks=0 ./test
build -O1 -fsanitize=thread palette_test.cpp -o tsan; ./tsan
