#!/bin/sh
# patches.sh <older source tree> <folder with scripts>...: patches.cpp with that tree and with this one, same output?
# KEEP=<folder> keeps the output. About a minute and a half with all scripts of GAMMA.
set -e
here=$(cd "$(dirname "$0")" && pwd)
old=$(cd "$1" && pwd); shift
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
export ASAN_OPTIONS=detect_leaks=0
# A copy of the older tree that survives keys that are no strings, scripts called with stand-ins use them
mkdir -p "$out/old/src/3rd party" "$out/old/src/xrServerEntities"
cp -r "$old/src/3rd party/luajit-2" "$old/src/3rd party/luabind" "$out/old/src/3rd party/"
cp "$old/src/xrServerEntities/script_engine.cpp" "$out/old/src/xrServerEntities/"
ln -s "$old/sdk" "$out/old/sdk"
sed -i 's/\.find(key)/.find(key ? key : "")/; s/std::strlen(key)/std::strlen(key ? key : "")/' "$out/old/src/3rd party/luabind/luabind/src/class_rep.cpp"
n=0
for tree in "$out/old" "$here/../.."; do
  n=$((n + 1)); mkdir "$out/$n"
  awk '/^\/\/ Names that are in m_no_files/||/^int auto_load/{on=1} on{print} on&&/^void CScriptEngine::setup_auto_load/{last=1} last&&/^}/{exit}' \
    "$tree/src/xrServerEntities/script_engine.cpp" > "$out/$n/auto_load.inl"
  ROOT=$(cd "$tree" && pwd) CPATH="$out/$n" "$here/build.sh" "$out/$n" patches.cpp
  for which in first last; do nice -n 19 "$out/$n/patches" $which "$@" > "$out/$n.$which" 2>&1 || echo "ended with $?" >> "$out/$n.$which"; done
done
[ -z "$KEEP" ] || cp "$out"/?.* "$KEEP"
for which in first last; do
  echo "$which:" $(grep -E '^(scripts|classes|found|called|after|ended)' "$out/2.$which")
  tail -n 1 "$out/2.$which" | grep -qx closed
  cmp "$out/1.$which" "$out/2.$which" || { diff "$out/1.$which" "$out/2.$which" | cut -c1-300 | head -40; exit 1; }
done
echo "tests/luabind_calls/patches: same"
