#!/bin/sh
# Tests of the wide ids with g++: type, stored form, id generator, object planner, scripts, game graph and cross tables.
# "run.sh graph" runs only the graph part, "run.sh lua" only luabind with LuaJIT. GRAPH=<file> also runs the graph test on a real game graph (chunk 4 of an all.spawn, unpacked).
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
export here root
cxx=${CXX:-g++}
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
# The engine's own functions for the stored form
cut_out() { tr -d '\r' < "$root/src/xrCore/$1" | awk -v s="$2" 'index($0, s) == 1 { on = 1; n++ } on { print } on && /^}/ { on = 0 } END { if (n != 1) exit 1 }'; }
{
	echo 'std::atomic<u32> g_wide_ids_written{0};'
	cut_out NET_utils.cpp 'void NET_Packet::w_wide_id('
	cut_out NET_utils.cpp 'u32 NET_Packet::r_wide_id('
	cut_out FS.cpp 'void IWriter::w_wide_id('
	cut_out FS.cpp 'u32 IReader::r_wide_id('
} > "$out/streams.inc"
printf '#include "engine.h"\n#include "streams.inc"\n' > "$out/streams.cpp"
flags="-std=c++17 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -I$here -I$root -I$out"
san="-O1 -g -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=undefined"
lua_part() {
	# LuaJIT 2.0.4 as in the tree, built for Linux like in tests/script_workers
	lj="$root/src/3rd party/luajit-2"; mkdir "$out/lj"; cp -r "$lj/src" "$lj/dynasm" "$out/lj/"
	(
	cd "$out/lj/src"
	cc=${CC:-gcc}
	$cc -O1 -w -o host/minilua host/minilua.c -lm
	host/minilua ../dynasm/dynasm.lua -LN -D JIT -D FFI -D P64 -o host/buildvm_arch.h vm_x86.dasc
	$cc -O1 -w -I. -I../dynasm -o host/buildvm host/buildvm.c host/buildvm_peobj.c host/buildvm_lib.c host/buildvm_asm.c host/buildvm_fold.c
	libs="lib_base.c lib_math.c lib_bit.c lib_string.c lib_table.c lib_io.c lib_os.c lib_package.c lib_debug.c lib_jit.c lib_ffi.c"
	host/buildvm -m elfasm -o lj_vm.s
	for mode in bcdef ffdef libdef recdef; do host/buildvm -m $mode -o lj_$mode.h $libs; done
	host/buildvm -m vmdef -o jit/vmdef.lua $libs
	host/buildvm -m folddef -o lj_folddef.h lj_opt_fold.c
	ls lj_*.c lib_*.c | nice xargs -P 2 -I{} $cc -O2 -fomit-frame-pointer -fno-stack-protector -U_FORTIFY_SOURCE -w -c {}
	$cc -c -x assembler lj_vm.s -o lj_vm.o
	ar rcs "$out/libluajit.a" *.o
	)
	lflags="-std=c++17 -O1 -w -fpermissive -include cstring -include limits -include cstdlib -D__cdecl= -DNDEBUG -DLUABIND_BUILDING -I$out/lj/src -I$root/src/xrCore"
	mkdir "$out/lb"
	ls "$root/src/3rd party/luabind/luabind/src/"*.cpp "$here/luabind_test.cpp" | nice xargs -d '\n' -P 3 -I{} sh -c '$1 $2 -I"$3/src/3rd party" -I"$3/sdk/include" -I"$3/src/3rd party/luabind" -c "$5" -o "$4/$(basename "$5").o"' _ "$cxx" "$lflags" "$root" "$out/lb" {}
	$cxx "$out/lb"/*.o "$out/libluajit.a" -ldl -lm -o "$out/luabind_test"
	"$out/luabind_test"
}
if [ "$1" = lua ]; then lua_part; exit; fi
[ "$1" = graph ] || {
$cxx $flags -O2 "$here/ids_test.cpp" "$out/streams.cpp" -o "$out/ids"
"$out/ids"
$cxx $flags $san "$here/ids_test.cpp" "$out/streams.cpp" -o "$out/ids_san"
"$out/ids_san" > /dev/null
# Scripts of this engine: an id above 65535 is an object, only 65535 is none. The one place that asks for high ids is allowed
bad=$(grep -nE '(id|ID|parent|owner)\)? *(<|>|<=|>=) *6553[45]' "$root"/gamedata/scripts/*.script | grep -vE '^[^:]*:[0-9]+:[[:space:]]*--' | grep -v 'type(id) == "number" and id > 65535 then' || true)
[ -z "$bad" ] || { echo "scripts that take a high id for no object:"; echo "$bad"; exit 1; }
# An item leaves the object planner of an NPC
cut_planner() { tr -d '\r' < "$root/src/xrGame/$1" | awk -v s="$2" 'index($0, s) == 1 { on = 1; n++ } on { print } on && /^}/ { on = 0 } END { if (n != 1) exit 1 }'; }
{
	cut_planner object_handler_planner.cpp 'void CObjectHandlerPlanner::remove_evaluators('
	cut_planner object_handler_planner.cpp 'void CObjectHandlerPlanner::remove_operators('
	cut_planner object_handler_planner.cpp 'CObjectHandlerPlanner::_condition_type CObjectHandlerPlanner::uid('
	cut_planner object_handler_planner_impl.h 'IC bool CObjectHandlerPlanner::object_action('
	cut_planner object_handler_planner_impl.h 'IC xr_object_id CObjectHandlerPlanner::action_object_id('
	cut_planner problem_solver_inline.h 'IC typename CProblemSolverAbstract::_operator_ptr CProblemSolverAbstract::get_operator(' | sed 's/CProblemSolverAbstract/CObjectHandlerPlanner/g'
	cut_planner action_planner_inline.h 'IC typename CPlanner::COperator&CPlanner::current_action(' | sed 's/CPlanner/CObjectHandlerPlanner/g'
} > "$out/planner.inc"
$cxx $flags $san -D_GLIBCXX_DEBUG -Wno-unknown-pragmas "$here/planner_test.cpp" -o "$out/planner"
"$out/planner"
sh "$here/must_not_compile.sh" "$cxx"
lua_part
}
# The real graph files, with their engine includes pointed at engine.h
mkdir "$out/src"
for f in xrServerEntities/game_graph_space.h xrGame/game_level_cross_table.h xrGame/game_level_cross_table_inline.h xrGame/game_graph.h xrGame/game_graph_inline.h xrGame/game_graph_builder.h xrGame/game_graph_builder.cpp; do
	tr -d '\r' < "$root/src/$f" | sed -E '/#[ \t]*include "(\.\.\/)*(xrEngine\/xrLevel|alife_space|script_export_space|stdafx)\.h"/d' > "$out/src/$(basename $f)"
done
tr -d '\r' < "$root/src/xrEngine/xrLevel.h" | grep '^const u32 XRAI_' > "$out/versions.h"
gflags="$flags -Wno-class-memaccess -Wno-unused-function -include engine.h -include versions.h -I$out/src"
$cxx $gflags $san "$here/graph_test.cpp" "$out/src/game_graph_builder.cpp" -o "$out/graph"
"$out/graph" $GRAPH
