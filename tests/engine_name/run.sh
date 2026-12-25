#!/bin/sh
# The name on the loading and debug screen: "git archive" of this commit must put exactly its own hash into it, a plain working tree none.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cat > "$out/t.cpp" <<'C'
#include <cstdio>
#include "engine_name.h"
int main() { printf(XRAY_MT_NAME_FMT "\n", engine_name::build()); }
C
mkdir "$out/a"; git -C "$root" archive HEAD src/xrCore/engine_name.h | tar -x -C "$out/a"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -I"$root/src/xrCore" "$out/t.cpp" -o "$out/tree"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -I"$out/a/src/xrCore" "$out/t.cpp" -o "$out/built"
"$out/tree" | grep -q 'not from a commit$'
h=$("$out/built" | sed -n 's/^RSG Engine V[0-9.]*  build \([0-9a-f]\{7,\}\)$/\1/p'); "$out/built"
[ -n "$h" ] && [ "$(git -C "$root" rev-parse "$h")" = "$(git -C "$root" rev-parse HEAD)" ]
# the log shows the build, the screens the line of the day
grep -q 'XRAY_MT_NAME_FMT, engine_name::build()' "$root/src/xrCore/xrCore.cpp"
for f in src/xrEngine/Stats.cpp src/Layers/xrRender/dxApplicationRender.cpp src/xrEngine/imgui_base.cpp; do grep -q 'XRAY_MT_SPLASH_FMT, engine_name::splash()' "$root/$f"; done
echo OK
