#!/bin/sh
# Script workers without the game: the thread pool with a stand-in state (also
# under ThreadSanitizer), then the real Lua state with the tree's LuaJIT built
# for Linux. Not covered here: the Windows memory arena and the engine side.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root="$here/../.."
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$here"/*.h "$root"/src/xrGame/npc_frame.h "$root"/src/xrGame/script_answers.h \
   "$root"/src/xrGame/script_worker_state.h "$root"/src/xrGame/script_workers_core.h "$out"
CXX=${CXX:-g++}; CC=${CC:-gcc}

# LuaJIT 2.0.4 as in the tree, following gen_luajit_artifacts.bat
lj="$root/src/3rd party/luajit-2"
mkdir "$out/lj"; cp -r "$lj/src" "$lj/dynasm" "$out/lj/"
cd "$out/lj/src"
$CC -O1 -w -o host/minilua host/minilua.c -lm
host/minilua ../dynasm/dynasm.lua -LN -D JIT -D FFI -D P64 -o host/buildvm_arch.h vm_x86.dasc
$CC -O1 -w -I. -I../dynasm -o host/buildvm host/buildvm.c host/buildvm_peobj.c host/buildvm_lib.c host/buildvm_asm.c host/buildvm_fold.c
libs="lib_base.c lib_math.c lib_bit.c lib_string.c lib_table.c lib_io.c lib_os.c lib_package.c lib_debug.c lib_jit.c lib_ffi.c"
host/buildvm -m elfasm -o lj_vm.s
for mode in bcdef ffdef libdef recdef; do host/buildvm -m $mode -o lj_$mode.h $libs; done
host/buildvm -m vmdef -o jit/vmdef.lua $libs
host/buildvm -m folddef -o lj_folddef.h lj_opt_fold.c
ls lj_*.c lib_*.c | nice xargs -P 2 -I{} $CC -O2 -fomit-frame-pointer -fno-stack-protector -U_FORTIFY_SOURCE -w -c {}
$CC -c -x assembler lj_vm.s -o lj_vm.o
ar rcs "$out/libluajit.a" *.o

cd "$out"
flags="-std=c++17 -O1 -g -Wall -Wextra -I$out/lj/src"
$CXX $flags -fsanitize=address,undefined pool_test.cpp -o pool -pthread
./pool 1
./pool 8
$CXX $flags -fsanitize=thread pool_test.cpp -o pool_tsan -pthread
./pool_tsan 1
./pool_tsan 8
# The example add-ons: worker files must load, scripts for the game must be Lua, and the two
# copies of the distance rules must stay the same file
examples=$(find "$root/examples/lua_workers" \( -path '*scripts_worker/*.lua' ! -name enemy_range.lua \) -o -name '*.script')
cmp "$root/examples/lua_workers/anomaly_enemy_range/gamedata/scripts_worker/enemy_range.lua" \
    "$root/examples/lua_workers/gamma_stealth/gamedata/scripts_worker/enemy_range.lua"
$CXX $flags lua_test.cpp -o lua "$out/libluajit.a" -pthread -ldl -lm
./lua "$root" 1 $examples
./lua "$root" 8
# The states themselves are not instrumented; this watches what the threads share around them
$CXX $flags -fsanitize=thread lua_test.cpp -o lua_tsan "$out/libluajit.a" -pthread -ldl -lm
./lua_tsan "$root" 8

# The example scripts against the files they copy, where those are on this PC
game=${XRAY_GAME:-$root/../game}
$CC -O1 -w -I"$out/lj/src" "$out/lj/src/luajit.c" -o luajit "$out/libluajit.a" -ldl -lm
# Without the JIT: compiled and interpreted code differ in the 16th digit, so that even an original
# is not always equal to itself
./luajit -joff "$here/examples_test.lua" "$root" "$game/gamma-src/Stalker_GAMMA/G.A.M.M.A/modpack_addons" "$game/unpacked/scripts"
