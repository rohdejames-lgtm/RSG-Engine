#!/bin/sh
# Same results as before the shortcuts between Lua and C++ (same.expected), normal, with a stressed collector, with the
# asserts of LuaJIT and with sanitizers; auto_load; the trace recorder stops trying. Give it about a minute.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
export ASAN_OPTIONS=detect_leaks=0
awk '/^\/\/ Names that are in m_no_files/{on=1} on{print} on&&/^void CScriptEngine::setup_auto_load/{last=1} last&&/^}/{exit}' \
   "$here"/../../src/xrServerEntities/script_engine.cpp > "$out/auto_load.inl"
test -s "$out/auto_load.inl"
export CPATH="$out"
"$here/build.sh" "$out/fast" same.cpp autoload.cpp traces.cpp review.cpp ownref.cpp near.cpp
"$out/fast/near" > "$out/near.txt"; tail -1 "$out/near.txt"
"$out/fast/same" | diff "$here/same.expected" -
"$out/fast/same" hard | diff "$here/same.expected" -
"$out/fast/autoload"
"$out/fast/traces"
"$out/fast/review"
"$out/fast/ownref"
"$out/fast/ownref" old   # the fault is there without it
LJFLAGS="-DLUA_USE_ASSERT" LBFLAGS="-O1 -fsanitize=address,undefined -fno-sanitize=vptr -fno-sanitize-recover=undefined" \
  "$here/build.sh" "$out/checked" same.cpp autoload.cpp review.cpp ownref.cpp near.cpp
"$out/checked/near" > "$out/near.txt"
"$out/checked/same" | diff "$here/same.expected" -
"$out/checked/same" hard | diff "$here/same.expected" -
"$out/checked/autoload"
"$out/checked/review"
echo "tests/luabind_calls: ok"
