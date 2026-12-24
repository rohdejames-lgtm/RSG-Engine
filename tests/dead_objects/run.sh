#!/bin/sh
# The tree's LuaJIT and luabind with scripts that use objects after their end: normal and with sanitizers, with both
# values of lua_object_cache. The old way has to be stopped by the address sanitizer. About a minute.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
# luabind gives the objects of a wrapper memory from its allocator, C++ deletes them
export ASAN_OPTIONS=detect_leaks=0:alloc_dealloc_mismatch=0 TESTS="$here" JOBS="${JOBS:-2}"
"$here/../luabind_calls/build.sh" "$out/fast" dead.cpp
"$out/fast/dead" new 0
"$out/fast/dead" new 1
LJFLAGS="-DLUA_USE_ASSERT" LBFLAGS="-O1 -fsanitize=address,undefined -fno-sanitize=vptr -fno-sanitize-recover=undefined" \
  "$here/../luabind_calls/build.sh" "$out/checked" dead.cpp
"$out/checked/dead" new 0
"$out/checked/dead" new 1
for way in "0" "1" "0 binder"; do
  if "$out/checked/dead" old $way > "$out/old.txt" 2>&1; then
    echo "the old way passed: $way"; exit 1
  fi
  grep -q "heap-use-after-free" "$out/old.txt" || { cat "$out/old.txt"; exit 1; }
done
echo "the old way reads freed memory"
echo "tests/dead_objects: ok"
