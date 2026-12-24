#!/bin/sh
# Classes that scripts derive from the classes of other scripts, 1 to 4 levels above a class of the engine: owned by the
# engine, given back, deleted, with functions replaced at any level. Normal, and with ASan, UBSan and the asserts of LuaJIT.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../.." && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
export ASAN_OPTIONS=detect_leaks=0 TESTS="$here"
tr -d '\r' < "$root/src/xrServerEntities/script_export_macroses.h" > "$out/script_export_macroses.h"
export CPATH="$out"
"$here/../luabind_calls/build.sh" "$out/fast" twice_derived.cpp
"$out/fast/twice_derived"
LJFLAGS="-DLUA_USE_ASSERT" LBFLAGS="-O1 -fsanitize=address,undefined -fno-sanitize=vptr -fno-sanitize-recover=undefined" \
  "$here/../luabind_calls/build.sh" "$out/checked" twice_derived.cpp
"$out/checked/twice_derived"
echo "tests/twice_derived: ok"
