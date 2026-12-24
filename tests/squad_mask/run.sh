#!/bin/sh
# The marks of a group's members (squad_mask.h) and the functions of the group manager that use them, cut out of the
# engine files, against a plain model with up to 300 members; then the same with the engine before the change, which
# has to be right up to 64 members and wrong with more.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../..; old=${OLD_COMMIT:-9bc2fb68}
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
fun() { sed -n "/^[A-Za-z].*$1/,/^}/p"; }
cut() { # <how to read a file> <folder>
	mkdir -p "$2"; cp "$here"/*.cpp "$here"/stand_in.h "$2"
	$1 src/xrCore/_flags.h | tr -d '\r' | sed -n '/^template <class T>/,/^};/p' > "$2/flags_part.h"
	$1 src/xrGame/agent_member_manager_inline.h | tr -d '\r' > "$2/inline"
	{ sed -n '/^class CMemberPredicate/,/^};/p' "$2/inline"; fun 'CAgentMemberManager::member(const CAI' < "$2/inline"
	  fun 'CAgentMemberManager::mask(' < "$2/inline"; fun 'CAgentMemberManager::member(\(const \)*MemorySpace' < "$2/inline"; } > "$2/member_inline_part.h"
	$1 src/xrGame/agent_member_manager.cpp | tr -d '\r' > "$2/member"
	{ sed -n '/^class CMemberPredicate2/,/^};/p' "$2/member"
	  for f in place add remove register_in_combat unregister_in_combat registered_in_combat combat_members non_combat_members_mask mask; do
		fun "CAgentMemberManager::$f(" < "$2/member"; done; } > "$2/member_part.h"
	$1 src/xrGame/agent_memory_manager_inline.h | tr -d '\r' | fun '::update_memory_mask(' > "$2/memory_part.h"
	$1 src/xrGame/agent_memory_manager.cpp | tr -d '\r' | sed -n '/^\/\/ removes the mark/,/^}/p;/^template/,/^}/p;/::reset_memory_masks()/,/^}/p;/::update_memory_masks(const squad_mask_type& mask)/,/^}/p' >> "$2/memory_part.h"
}
now() { cat "$root/$1"; }
before() { git -C "$root" show "$old:$1"; }
cxx="${CXX:-g++} -std=c++17 -fno-operator-names -O1 -g -Wall -Wextra -Wno-unused-parameter"
cut now "$out/now"; cp "$root/src/xrGame/squad_mask.h" "$out/now"
$cxx -fsanitize=address,undefined "$out/now/squad_mask_test.cpp" -o "$out/now/test"
"$out/now/test" 2 5 40 64 65 70 130 200 256 300
cut before "$out/before"
$cxx -DOLD "$out/before/squad_mask_test.cpp" -o "$out/before/test"
echo "before the change:"; "$out/before/test" 5 40 64
if "$out/before/test" 70 200; then echo "the old code should be wrong here"; exit 1; fi
echo "squad_mask: passed"
