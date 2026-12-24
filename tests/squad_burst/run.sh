#!/bin/sh
# permutate_enemies (its last part) and assign_enemy_masks of the squad's enemy manager, with the memory functions they
# call, cut out of the engine as it is and as it was: the same lists, marks and times for 400 random groups.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../..; old=${OLD_COMMIT:-37a6d85b} # the last commit before the change (marks of 256 bits are in it)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
fun() { sed -n "/^[A-Za-z].*$1/,/^}/p"; }
cut() {
	d=$2; mkdir -p "$d"; cp "$here"/*.cpp "$here"/stand_in.h "$d"
	$1 src/xrCore/wide_id.h > "$d/wide_id.h"; $1 src/xrGame/squad_mask.h > "$d/squad_mask.h"
	$1 src/xrCore/_flags.h | tr -d '\r' | sed -n '/^template <class T>/,/^};/p' > "$d/flags_part.h"
	$1 src/xrGame/memory_space.h | tr -d '\r' | sed -n '/^\tstruct SObjectParams/,/^\t};/p;/^\ttemplate <typename T>/,/^\t};/p;/^\tstruct \(SMemoryObject\|CVisibleObject\|CHitObject\|CSoundObject\|CMemoryInfo\)/,/^\t};/p' |
		sed 's/DECLARE_SCRIPT_REGISTER_FUNCTION//;s/IC SRotation orientation.*//' > "$d/memory_space_part.h"
	{ echo 'template <typename T> xr_object_id object_id(const T* object);'
	  $1 src/xrGame/memory_space_impl.h | tr -d '\r' | sed -n '/^template <typename T>/,/^}/p' | awk 'BEGIN{RS="\n}\n"} !/orientation\(const T/{printf "%s\n}\n",$0}'; } > "$d/memory_impl_part.h"
	$1 src/xrGame/visual_memory_manager.cpp | tr -d '\r' > "$d/v"; $1 src/xrGame/memory_manager.cpp | tr -d '\r' > "$d/m"
	{ sed -n '/^struct CVisibleObjectPredicateEx/,/^};/p' "$d/v" | sed '/CNotYetVisibleObject/,/^\t}/d'
	  fun 'CVisualMemoryManager::mask() const' < "$d/v"; fun 'CVisualMemoryManager::visible_now(' < "$d/v"; fun 'CVisualMemoryManager::visible_object(' < "$d/v"
	  fun 'CVisualMemoryManager::add_visible_object(const CObject' < "$d/v"
	  fun 'CMemoryManager::memory(' < "$d/m"; fun 'CMemoryManager::make_object_visible_somewhen(' < "$d/m"; } > "$d/memory_part.h"
	$1 src/xrGame/agent_enemy_manager.cpp | tr -d '\r' > "$d/e"
	{ echo 'void CAgentEnemyManager::who_sees_whom() {'; fun 'CAgentEnemyManager::permutate_enemies()' < "$d/e" | sed -n '/^\tif (!m_only_wounded_left)/,/^}/p'
	  fun 'CAgentEnemyManager::assign_enemy_masks()' < "$d/e"; } > "$d/manager_part.h"
}
now() { cat "$root/$1"; }
before() { git -C "$root" show "$old:$1"; }
cxx="${CXX:-g++} -std=c++17 -fno-operator-names -O1 -g -fpermissive -w"
cut now "$out/now"; cut before "$out/before"
$cxx -fsanitize=address,undefined "$out/now/squad_burst_test.cpp" -o "$out/now/test"
# the old visual_memory_manager has no visible_now with a known entry: only declared there, never called
$cxx "$out/before/squad_burst_test.cpp" -o "$out/before/test"
"$out/now/test" > "$out/now/text"; "$out/before/test" > "$out/before/text"
cmp "$out/now/text" "$out/before/text"
echo "$(grep -c round "$out/now/text") groups, $(wc -l < "$out/now/text") lines: the same"
"$out/before/test" x | sort -n | tail -1 | sed 's/^/before: /'; "$out/now/test" x | sort -n | tail -1 | sed 's/^/now: /'
echo "squad_burst: passed"
