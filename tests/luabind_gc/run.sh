#!/bin/sh
# The tree's own LuaJIT and luabind on Linux with a small game (game.h): the same results as recorded before the
# work on script garbage, with a normal and with a stressed collector, with the asserts of LuaJIT and with sanitizers.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
export ASAN_OPTIONS=detect_leaks=0
check()
{
  dir=$1
  "$dir/same" | diff "$here/same.expected" -
  "$dir/same" hard | diff "$here/same.expected" -
  "$dir/count" | tail -1
  "$dir/slot"
  "$dir/pace" 20000 52 1500 300 | tail -1
}
for sanitizer in thread address,undefined; do
  nice -n 19 ${CXX:-g++} -std=c++17 -O1 -g -fsanitize=$sanitizer "$here/beside.cpp" -o "$out/beside" -pthread
  "$out/beside"
done
"$here/build.sh" "$out/fast" same.cpp count.cpp slot.cpp pace.cpp
check "$out/fast"
LJFLAGS="-DLUA_USE_ASSERT" LBFLAGS="-O1 -fsanitize=address,undefined -fno-sanitize=vptr -fno-sanitize-recover=undefined" \
  "$here/build.sh" "$out/checked" same.cpp count.cpp slot.cpp pace.cpp
check "$out/checked"
echo "tests/luabind_gc: ok"
