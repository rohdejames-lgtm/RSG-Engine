#!/bin/sh
# The tree's LuaJIT and luabind with scripts that use objects after their end: normal and with sanitizers, with both
# values of lua_object_cache. The old way has to be stopped by the address sanitizer. About a minute.
# Then a save with a script that kept such an object (save_listeners.lua), if GAMMA's scripts are there. ADDON: the add-on's folder, to
# test its loop over the listeners as well.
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
storage=${GAME:-"$here/../../../game"}/unpacked/scripts/alife_storage_manager.script
if [ -f "$storage" ]; then
  mkdir "$out/saves"
  save() { rm -f "$out"/saves/*; "$out/$1/dead" script "$here/save_listeners.lua" "$2" "$storage" "$out/saves/" ${3:+"$3"}; }
  now=$here/../../gamedata/scripts/axr_main.script
  save fast "$now"; save checked "$now"
  [ -z "$ADDON" ] || { save fast "$now" "$ADDON/gamedata/scripts"; save checked "$now" "$ADDON/gamedata/scripts"; }
  if git -C "$here" show "${OLD_COMMIT:-18a6dcf0}:gamedata/scripts/axr_main.script" > "$out/axr_old.script" 2> /dev/null; then
    if save fast "$out/axr_old.script" > "$out/old.txt" 2>&1; then echo "the save without the scripts' part is not noticed"; exit 1; fi
    grep -q "before_save ended at first bad" "$out/old.txt" || { cat "$out/old.txt"; exit 1; }
  fi
  echo "a script with a removed object ends only its own part of a save"
else
  echo "NOT tested: saves, no $storage"
fi
echo "tests/dead_objects: ok"
