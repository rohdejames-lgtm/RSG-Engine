#!/bin/bash
# Physics of many bodies: the rule that leaves a sleeping dead body asleep (ph_heap_wake_speed) and islands solved side by
# side (ph_islands_parallel), with the engine's own ODE sources. Takes g++ where there is no clang++ (then without the thread check).
set -e
cd "$(dirname "$0")/../.."; out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cxx=${CXX:-clang++}; command -v "$cxx" >/dev/null || cxx=g++
ode="src/3rd party/ode"
flags=(-std=c++17 -w -pthread -msse2 -DdSINGLE -D_cdecl= -D__cdecl= -DdNODEBUG "-I$ode/include" "-I$ode/ode/src" -Isrc/xrPhysics)
build() { # name, extra flags
	local objs=() f src
	for f in ode step quickstep util lcp matrix odemath rotation joint misc error memory obstack mass StepJointInternal array timer Bounder33 fastdot.c fastldlt.c fastlsolve.c fastltsolve.c; do
		src="$ode/ode/src/$f"; [ "${f%.c}" = "$f" ] && src="$src.cpp"
		"$cxx" "${flags[@]}" $2 -x c++ -c "$src" -o "$out/$1-${f%.c}.o" & objs+=("$out/$1-${f%.c}.o")
	done
	wait
	"$cxx" "${flags[@]}" $2 tests/heap_wake/test.cpp "${objs[@]}" -o "$out/$1"
}
build fast -O2
timeout 300 "$out/fast" 300
if [ "$cxx" != g++ ] && echo 'int main(){}' | "$cxx" -x c++ -fsanitize=thread - -o "$out/probe" 2>/dev/null; then
	build tsan "-O1 -g -fsanitize=thread"
	timeout 300 "$out/tsan" 20
fi
