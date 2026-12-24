#!/bin/bash
# Animation blends of one skeleton on two threads. Compiles the engine's own functions, once as they were
# before the lock and once as they are now. The old ones must fail, the new ones must pass.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; cd "$root"
before=5f42b72c # the last commit without the lock
CXX=${CXX:-g++}
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
A=src/Layers/xrRender/SkeletonAnimated.cpp R=src/Layers/xrRender/SkeletonRigid.cpp B=src/Include/xrRender
mkdir "$out/old" "$out/new" "$out/naive"
for f in $A $R $B/animation_blend.h; do git show "$before:$f" > "$out/old/$(basename $f)"; done
for d in new naive; do cp $A $R $B/animation_blend.h "$out/$d"; done
for d in old new naive; do
	python3 "$here/extract.py" "$out/$d/SkeletonAnimated.cpp" "$out/$d/SkeletonRigid.cpp" "$out/$d/extracted.inc" $d
	cp $B/animation_motion.h src/xrCore/FixedVector.h "$out/$d"
done
build() { # <folder> <program> <flags>
	local d=$1 name=$2; shift 2
	$CXX -std=c++17 -g -w -pthread "$@" -I"$out/$d" "$here/blend_test.cpp" -o "$out/$name"
}
must_fail() { local text=$1; shift; if "$@" > "$out/log" 2>&1; then echo "FAIL: passed but should not: $*"; exit 1; fi
	grep -q -- "$text" "$out/log" || { echo "FAIL: failed in another way:"; head -30 "$out/log"; exit 1; }; }

build old old_x -O1 & p=$!; build new new_x -O1 -DNEW_CODE; wait $p
build old old_t -O1 -fsanitize=thread & p=$!; build new new_t -O1 -fsanitize=thread -DNEW_CODE; wait $p
build naive naive_x -O1 -DNEW_CODE & p=$!; build new new_a -O1 -fsanitize=address,undefined -DNEW_CODE; wait $p

echo "== one thread: same callbacks, same blends"
"$out/old_x" trace > "$out/a"; "$out/new_x" trace > "$out/b"; cmp "$out/a" "$out/b"; wc -l < "$out/a"
grep -c callback "$out/a"
"$out/new_a" trace > /dev/null
echo "== a new animation from the callback of the old one"
"$out/new_a" replace
echo "== threads, old code: the sanitizer must object"
must_fail "data race" env TSAN_OPTIONS=halt_on_error=1 "$out/old_t" race 200
grep -m1 -A3 "data race" "$out/log" | cut -c1-150
echo "== threads, new code"
TSAN_OPTIONS=halt_on_error=1 "$out/new_t" race 1500
"$out/new_a" race 1500
echo "== lock order: old code and the lock held over callbacks must show a circle"
must_fail "circle" "$out/old_x" order 300; grep circle: "$out/log"
must_fail "circle" "$out/naive_x" order 300; grep circle: "$out/log"
echo "== lock order, new code"
"$out/new_x" order 3000
echo "== cost, old and new"
"$out/old_x" cost; "$out/new_x" cost
echo OK
