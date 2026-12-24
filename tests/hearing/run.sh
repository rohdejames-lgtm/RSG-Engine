#!/bin/sh
# What an NPC's hearing asks per shot, against the way it was asked before. Functions are cut out of the engine's own
# files and compiled with small stand-ins. "run.sh time" also prints how long the lookups take on this machine.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$src"/xrGame/relation_cache.h "$src"/xrGame/first_callbacks.h "$src"/xrGame/heard_answer.h "$src"/xrGame/find_remembered.h \
	"$src"/xrEngine/hearing_batch.h "$src"/xrEngine/hearing_ahead.h "$src"/xrEngine/hearing_judge.h "$src"/xrCore/wide_id.h "$out"
tr -d '\r' < "$src/xrGame/relation_registry.cpp" > "$out/registry.txt"
{
	sed -n '/^static relation_cache::table/,/^}/p' "$out/registry.txt"
	sed -n '/^void RELATION_REGISTRY::ClearRelations/,/^CHARACTER_GOODWILL RELATION_REGISTRY::GetCommunityRelation/p' \
		"$out/registry.txt" | sed '$d'
} > "$out/registry_part.h"
tr -d '\r' < "$src/xrEngine/IGame_Level.cpp" > "$out/level.txt"
sed -n '/^int g_mt_hearing/,/^IGame_Level::IGame_Level/p' "$out/level.txt" | sed '$d' > "$out/level_part.h"
sed -n '/^void IGame_Level::SoundEvent_Collect()/,/^\/\/ Lain: added/p' "$out/level.txt" >> "$out/level_part.h"
cd "$out"
build() { ${CXX:-g++} -std=c++17 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-subobject-linkage "$@" -pthread; }
checked="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
for test in relation callbacks sounds; do
	build $checked ${test}_test.cpp -o $test
	./$test
	build -O1 -g -fsanitize=thread ${test}_test.cpp -o ${test}_tsan
	./${test}_tsan threads
done
if [ "$1" = time ]; then
	build -O2 relation_test.cpp -o relation_time
	./relation_time time
fi
echo "tests/hearing: ok"
