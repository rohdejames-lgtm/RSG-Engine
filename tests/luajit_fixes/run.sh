#!/bin/sh
# LuaJIT with the fixes of upstream's branch v2.0 (docs/luajit-fixes.md): scripts see the same as with 2.0.4, the faults
# are gone, and random programs give the same interpreted and compiled; normal and with LuaJIT's asserts. About a minute.
# visible.txt is what 2.0.4 printed without the compiler (with it, 2.0.4 hangs at the end). To write it again:
# ROOT=<tree with 2.0.4> ./lua.sh old; TZ=UTC old/lua visible.lua off > visible.txt
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
"$here/lua.sh" "$out/fast"
LJFLAGS="-DLUA_USE_ASSERT -DLUA_USE_APICHECK" "$here/lua.sh" "$out/checked"
cd "$here"
export TZ=UTC
for build in fast checked; do
  lua="timeout 120 nice -n 19 $out/$build/lua"
  for mode in off on; do
    $lua visible.lua $mode > "$out/visible" 2>&1 || { tail -3 "$out/visible"; exit 1; }
    diff -a visible.txt "$out/visible"
  done
  $lua fixed.lua > "$out/fixed" || { grep -v '^ok' "$out/fixed"; exit 1; }
  $lua overflow.lua > "$out/overflow"
  [ "$(grep -c '^false.overflow.lua:6: stack overflow$' "$out/overflow")" = 3 ]
  # random_sum.txt: the sum 2.0.4 gives for the 1500 programs
  [ $build = fast ] && n=4000 || n=1500
  $lua random.lua 1 $n | tee "$out/random"
done
grep -q "sum $(cat random_sum.txt)\$" "$out/random"
echo "tests/luajit_fixes: ok"
