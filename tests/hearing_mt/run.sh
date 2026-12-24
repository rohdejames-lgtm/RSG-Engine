#!/bin/sh
# mt_hearing 1, 2 and 3 against 0 for what a stalker does with a sound: the engine's own functions, cut out of its files and
# compiled with small stand-ins. Address, undefined and thread sanitizers.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$here"/*.h "$src"/xrGame/hearing_scripts.h "$src"/xrGame/relation_cache.h "$src"/xrGame/heard_answer.h "$src"/xrGame/find_remembered.h \
	"$src"/xrEngine/hearing_judge.h "$out"
cut() { tr -d '\r' < "$src/xrGame/$1" | sed -n "$2" | sed '$d'; }
{
	cut sound_memory_manager.cpp '/^IC void CSoundMemoryManager::update_sound_threshold/,/^IC u32 CSoundMemoryManager::priority/p'
	cut sound_memory_manager.cpp '/^IC bool is_sound_type/,/^struct CRemoveOfflinePredicate/p'
} > "$out/sound_part.h"
{
	cut hit_memory_manager.cpp '/^void CHitMemoryManager::add(const CEntityAlive\* entity_alive)/,/^void CHitMemoryManager::Load/p'
	cut hit_memory_manager.cpp '/^void CHitMemoryManager::add(float amount/,/^void CHitMemoryManager::add(const CHitObject& _hit_object)/p'
} > "$out/hit_part.h"
{
	cut enemy_manager.cpp '/^bool CEnemyManager::is_useful(/,/^\/\/ The relation test in front of the script/p'
	cut enemy_manager.cpp '/^int enemy_manager_useful_cache_time/,/^float CEnemyManager::do_evaluate/p'
} > "$out/enemy_part.h"
{
	cut enemy_manager.cpp '/^namespace enemy_zones$/,/^void CEnemyManager::set_visible_enemy_bias/p'
	cut enemy_manager.cpp '/^bool CEnemyManager::ask_script/,/^int enemy_manager_useful_cache_time/p'
} > "$out/zones_part.h"
cut stalker_sound_data_visitor.h '/^enum heard_voice_effect/,/^class CStalkerSoundDataVisitor/p' > "$out/voice_types.h"
tr -d '\r' < "$src/xrGame/stalker_sound_data_visitor.cpp" | sed -n '/^heard_voice_effect voice_effect(const CAI_Stalker& listener, const/,$p' > "$out/voice_part.h"
grep -q 'CStalkerSoundDataVisitor::visit' "$out/voice_part.h" && [ -s "$out/voice_types.h" ] || { echo "the voices were not cut"; exit 1; }
# CMemoryObject::fill_known, as a member of the test's own class
tr -d '\r' < "$src/xrGame/memory_space_impl.h" | sed -n '/^IC void CMemoryObject<T>::fill_known/,/^}/p' \
	| sed -e 's/CMemoryObject<T>:://' -e 's/SMemoryObject::fill();/m_enabled = true;/' > "$out/fill_known_part.h"
grep -q m_self_params "$out/fill_known_part.h" || { echo "fill_known was not cut"; exit 1; }
cp "$src"/xrGame/enemy_answer_zones.h "$src"/xrCore/wide_id.h "$out"
for part in sound hit enemy zones; do [ -s "$out/${part}_part.h" ] || { echo "nothing cut for $part"; exit 1; }; done
grep -q 'CSoundMemoryManager::heard(' "$out/sound_part.h" && grep -q 'CHitMemoryManager::add_heard' "$out/hit_part.h" \
	&& grep -q 'heard_facts' "$out/enemy_part.h" && grep -q 'CSoundMemoryManager::judge' "$out/sound_part.h" || { echo "the new functions were not cut"; exit 1; }
cd "$out"
build() { ${CXX:-g++} -std=c++17 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable "$@" -pthread; }
build -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined judged_test.cpp -o judged
./judged
build -O1 -g -fsanitize=thread judged_test.cpp -o judged_tsan
./judged_tsan threads
build -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined zones_test.cpp -o zones
./zones
build -O1 -g -fsanitize=thread zones_test.cpp -o zones_tsan
./zones_tsan threads
echo "tests/hearing_mt: ok"
