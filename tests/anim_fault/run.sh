#!/bin/bash
# The fault in the animation update of NPCs with a weapon that loads round by round in a slot with one reload
# animation. Compiles the engine's own functions, once as they were and once as they are. The old ones must fail
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; cd "$root"
before=c194f0a2 # the last commit without the fix
CXX=${CXX:-g++}
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
files="src/xrGame/stalker_animation_torso.cpp src/xrGame/Weapon.h src/xrGame/stalker_animation_global.cpp src/Layers/xrRender/SkeletonAnimated.cpp"
mkdir "$out/old" "$out/new"
for f in $files; do git show "$before:$f" > "$out/old/$(basename $f)"; cp "$f" "$out/new"; done
for d in old new; do
	python3 "$here/extract.py" "$out/$d" "$out/$d"
	cp src/Include/xrRender/animation_motion.h src/Include/xrRender/animation_blend.h "$here/common.h" "$out/$d"
	$CXX -std=c++17 -g -O1 -w -fsanitize=address -I"$out/$d" "$here/reload_test.cpp" -o "$out/$d/reload"
	$CXX -std=c++17 -g -O1 -w -fsanitize=address -I"$out/$d" "$here/critical_test.cpp" -o "$out/$d/critical"
	$CXX -std=c++17 -g -O1 -w -pthread -I"$out/$d" "$here/lock_test.cpp" -o "$out/$d/lock"
done
must_fail() { local text=$1; shift; if "$@" > "$out/log" 2>&1; then echo "FAIL: passed but should not: $*"; exit 1; fi
	grep -m1 -- "$text" "$out/log" || { echo "FAIL: failed in another way:"; head -30 "$out/log"; exit 1; }; }

echo "== reload, old code: reads behind the end of the list"
must_fail "heap-buffer-overflow" "$out/old/reload"
grep -m1 "weapon_animation" "$out/log" | sed 's/ in / /; s/(.*) / /' | cut -c1-120
echo "== reload, new code"
"$out/new/reload"
echo "== reload, slots with three animations: old and new code answer the same"
"$out/old/reload" three; "$out/new/reload" three
echo "== critical wound, the weapon is gone or another one, old code"
must_fail "AddressSanitizer: SEGV" "$out/old/critical" none
must_fail "AddressSanitizer: " "$out/old/critical" other
echo "== the same, new code"
"$out/new/critical" none; "$out/new/critical" other
echo "== critical wound with weapons of slot 1 to 3: old and new code answer the same"
"$out/old/critical" usual; "$out/new/critical" usual
echo "== an id that the model does not have, old code"
must_fail "waits for the skeleton for ever" "$out/old/lock"
echo "== the same, new code"
"$out/new/lock"
echo OK
