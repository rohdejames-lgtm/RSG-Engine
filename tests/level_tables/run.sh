#!/bin/sh
# The game graph joined from level packs: the cross table each level gets, the saved graph and the messages about bad cells have to be the
# same bytes as with the builder that copied the tables of all levels (62dbd7e6). Both builders are compiled as they are in the engine.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../..
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
make_one() # folder, how a file of the engine is read, flags
{
	mkdir -p "$out/$1/xrGame" "$out/$1/xrEngine" "$out/$1/xrCore"
	for f in game_graph.h game_graph_inline.h game_level_cross_table.h game_level_cross_table_inline.h game_graph_builder.h game_graph_builder.cpp; do $2 src/xrGame/$f > "$out/$1/xrGame/$f"; done
	$2 src/xrServerEntities/game_graph_space.h > "$out/$1/xrGame/game_graph_space.h"
	$2 src/xrEngine/xrLevel.h > "$out/$1/xrEngine/xrLevel.h"
	$2 src/xrCore/wide_id.h > "$out/$1/xrCore/wide_id.h"
	[ -n "$3" ] || $2 src/xrCore/block_ranges.h > "$out/$1/xrCore/block_ranges.h"
	cp "$here/stdafx.h" "$here/test.cpp" "$out/$1/xrGame"
	: > "$out/$1/xrGame/associative_vector.h"; : > "$out/$1/xrGame/script_export_space.h"; : > "$out/$1/xrGame/alife_space.h"
	cp "$here/threads.h" "$out/$1/xrCore/_thread_types.h"
	(cd "$out/$1/xrGame" && ${CXX:-g++} -std=c++17 -O1 -w -fpermissive -pthread $3 -I. -I../xrCore test.cpp game_graph_builder.cpp -o ../test)
}
cd "$root"
now() { cat "$1"; }
before() { git show "62dbd7e6:$1"; }
make_one now now ""
make_one before before -DBEFORE
"$out/before/test" "$out/before.bin"
# ai_pack_table_in_file 0: the table of a pack level written anew into memory, 1: read in the file of the pack
for setting in 0 1; do
	"$out/now/test" "$out/now.bin" $setting
	cmp "$out/now.bin" "$out/before.bin"
done
echo "same: $(wc -c < "$out/now.bin") bytes"
