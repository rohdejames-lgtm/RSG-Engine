#!/bin/sh
# Sound tail attached late, and the waiting loop of the frame limiter: cut out of the engine as it is and as it was.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; old=${OLD_COMMIT:-52f48d43}
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
now() { cat "$root/$1"; }
before() { git -C "$root" show "$old:$1"; }
cxx="${CXX:-g++} -std=c++17 -O1 -g -w -fno-optimize-sibling-calls"
for v in now before; do
	mkdir "$out/$v"; cp "$here"/*.cpp "$out/$v"
	{ $v src/xrSound/SoundRender_Emitter.cpp | tr -d '\r' | sed -n '/^\(void\|u32\) CSoundRender_Emitter::\(set_cursor\|get_cursor\|move_cursor\)/,/^}/p'
	  $v src/xrSound/SoundRender_Emitter_streamer.cpp | tr -d '\r' | sed -n '/^void CSoundRender_Emitter::fill_block/,/^}/p'; } > "$out/$v/tail_part.h"
	$v src/xrEngine/device.cpp | tr -d '\r' | sed -n '/^#ifdef ECO_RENDER \/\/ ECO_RENDER START/,/^#endif \/\/ ECO_RENDER END/p' | sed '1d;$d' > "$out/$v/limiter_part.h"
	$cxx -fsanitize=address,undefined "$out/$v/tail_test.cpp" -o "$out/$v/tail"; $cxx "$out/$v/limiter_test.cpp" -o "$out/$v/limiter"
	echo "== $v"
	"$out/$v/tail"
	if "$out/$v/tail" late; then test $v = now; else test $v = before; fi
	"$out/$v/limiter"
	sed 's/std::chrono::high_resolution_clock/test_clock/g' "$out/$v/limiter_part.h" > "$out/$v/limiter_clock_part.h"
	$cxx "$out/$v/limiter_clock_test.cpp" -o "$out/$v/limiter_clock"
	if "$out/$v/limiter_clock"; then test $v = now; else test $v = before; fi
done
echo "small_fixes: passed"
