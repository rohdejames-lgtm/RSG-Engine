#!/bin/bash
# Physics steps outside of FrameStep against first activations on other threads. OLD=1: Step() without the guard, as until final8; must fail.
set -e
cd "$(dirname "$0")/../.."; out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
sed -n '/^CPHWorld::CStepsGuard::CStepsGuard/,/^IC\|^void CPHWorld::AddObject/p' src/xrPhysics/PHWorld.cpp | tr -d '\r' | sed '/^void CPHWorld::AddObject/d' > "$out/guard.inc"
for f in 'Step()' 'StepTouch()' 'Freeze()' 'UnFreeze()' 'FrameStep(dReal step)' 'CutVelocity(float l_limit, float a_limit)'; do
	tr -d '\r' < src/xrPhysics/PHWorld.cpp | awk -v f="void CPHWorld::$f" '$0==f{on=1} on&&/CStepsGuard steps/{ok=1} on&&/^}/{exit} END{exit !ok}' || { echo "no guard in $f"; exit 1; }; done
b="clang++ -std=c++17 -w -pthread ${OLD:+-DOLD} -I$out tests/steps_guard/test.cpp"
$b -O2 -o "$out/fast" & $b -O1 -g -fsanitize=thread -o "$out/tsan" & wait
timeout 60 nice -n 19 "$out/fast" 400000
timeout 60 nice -n 19 "$out/tsan" 20000
