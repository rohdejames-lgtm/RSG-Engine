#!/bin/sh
# The objects' part of a save and the engine's calls into script classes, as they are and as they were: the same calls in the
# same order, the same bytes. Then sanitizers, then the time. Builds LuaJIT and luabind three times: give it two minutes.
# OLD_COMMIT: the state to compare with. NO_SANITIZERS=1 leaves those out.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../.." && pwd); old=${OLD_COMMIT:-fdd4443e}
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
build=$here/../luabind_calls/build.sh
mkdir -p "$out/old_tree"
git -C "$root" archive "$old" "src/3rd party/luabind" "src/3rd party/luajit-2" src/xrServerEntities/script_export_macroses.h \
	src/xrGame/alife_object_registry.cpp src/xrGame/alife_object_registry_inline.h src/xrGame/object_id_table.h src/xrCore/wide_id.h \
	src/xrCore/FS.cpp | tar -x -C "$out/old_tree"
ln -s "$root/sdk" "$out/old_tree/sdk"
parts() { # <tree> <folder>: what the test takes from the engine
	mkdir -p "$2"; s=$1/src
	tr -d '\r' < "$s/xrServerEntities/script_export_macroses.h" > "$2/script_export_macroses.h"
	cp "$s/xrCore/wide_id.h" "$2/"; sed 's|../xrCore/||' "$s/xrGame/object_id_table.h" > "$2/object_id_table.h"
	tr -d '\r' < "$s/xrGame/alife_object_registry_inline.h" | sed -n '/^IC.*::\(add\|remove\|object\)(/,/^}/p' > "$2/registry_part.h"
	tr -d '\r' < "$s/xrGame/alife_object_registry.cpp" | awk '/^namespace$/{on=1} /^void CALifeObjectRegistry::save\(/{on=1} on{print} /^}/{on=0}' > "$2/save_part.h"
	tr -d '\r' < "$s/xrCore/FS.cpp" | awk '/^void (CMemoryWriter::(w|reserve)|IWriter::(open|close)_chunk)\(/{on=1} on{print} /^}/{on=0}' > "$2/writer_part.h"
	grep -q 'close_chunk' "$2/writer_part.h"; grep -q 'object_count);' "$2/save_part.h"
}
parts "$out/old_tree" "$out/old_parts"; parts "$root" "$out/new_parts"
TESTS=$here ROOT=$out/old_tree LBFLAGS="-DOLD -I$out/old_parts" "$build" "$out/old" save_objects.cpp
TESTS=$here ROOT=$root LBFLAGS="-I$out/new_parts" "$build" "$out/new" save_objects.cpp
for seed in 1 2 3 4 5 6; do
	"$out/old/save_objects" $seed > "$out/old.txt" 2> "$out/old.calls"; "$out/new/save_objects" $seed > "$out/new.txt" 2> "$out/new.calls"
	cmp "$out/old.txt" "$out/new.txt" || { diff "$out/old.txt" "$out/new.txt" | head -20; exit 1; }
	echo "round $seed: $(wc -l < "$out/new.txt") lines the same, the last: $(tail -1 "$out/new.txt"); calls in Lua $(cat "$out/old.calls") before, $(cat "$out/new.calls") now"
	[ "$(cat "$out/new.calls")" -lt "$(cat "$out/old.calls")" ] || { echo "no call was saved"; exit 1; }
done
if [ -z "$NO_SANITIZERS" ]; then
	export ASAN_OPTIONS=detect_leaks=0:alloc_dealloc_mismatch=0 # luabind allocates, the test deletes
	TESTS=$here ROOT=$root LJFLAGS="-DLUA_USE_ASSERT" LBFLAGS="-O1 -fsanitize=address,undefined -fno-sanitize=vptr -fno-sanitize-recover=undefined -I$out/new_parts" \
		"$build" "$out/checked" save_objects.cpp
	for seed in 1 7; do
		"$out/old/save_objects" $seed 2> /dev/null > "$out/old.txt"; "$out/checked/save_objects" $seed 2> "$out/err" > "$out/new.txt" || { tail -30 "$out/err"; exit 1; }
		cmp "$out/old.txt" "$out/new.txt"
	done
	echo "sanitizers: ok"
fi
for i in 1 2 3; do
	echo "before: $("$out/old/save_objects" time)"
	echo "now:    $("$out/new/save_objects" time)"
done
echo "now, forwarders replaced by the engine's function: $("$out/new/save_objects" time plain)"
echo "tests/save_objects: ok"
