#!/bin/sh
# r2_fast_constants: the matrix products of matrix_columns.h against those of the engine's _matrix.h, to the bit; and which
# buffers CBackend::set_Constants binds, the slot by slot code against the one that looks only at slots in use.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$root/src/Layers/xrRender/matrix_columns.h" "$here/constants_test.cpp" "$out"
R=$root/src/Layers/xrRenderDX10/dx10R_Backend_Runtime.h
awk '/ICF SelfRef mul\(const Self& A, const Self& B\)/ { on = 1 } on { print } on && /^\t}/ && ++n == 2 { exit }' "$root/src/xrCore/_matrix.h" > "$out/matrix.inc"
awk '/^IC bool CBackend::CBuffersNeedUpdate/ { on = 1 } /^#ifdef USE_DX11/ && on && !done { done = 1 } on { print } on && /process constant-loaders/ { exit }' "$R" | sed '$d' > "$out/backend.inc"
grep -q 'bind_constant_buffers(C)' "$out/backend.inc"; grep -q 'm\[3\]\[3\] = 1' "$out/matrix.inc"
cd "$out"
${CXX:-g++} -std=c++17 -O2 -w -fpermissive -ffp-contract=off constants_test.cpp -o test; ./test
