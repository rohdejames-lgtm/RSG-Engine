#!/bin/sh
# Script lanes without the game: the lane set with the tree's LuaJIT built for Linux, with address and
# undefined-behaviour checks and under ThreadSanitizer. Then the engine side, script_workers_lanes.cpp,
# compiled against stand-ins for the engine (glue/). Not covered here: the Windows memory arena, the real
# engine functions behind the accessors, the call site in visual_memory_manager.cpp.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root="$here/../.."
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$here"/*.lua "$root"/src/xrGame/script_workers_lanes_core.h "$root"/src/xrGame/script_own_ref.h "$out"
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
$CXX $flags -fsanitize=address,undefined lanes_test.cpp -o lanes "$out/libluajit.a" -pthread -ldl -lm
./lanes "$out"
# The states themselves are not instrumented; this watches what the threads share around them
$CXX $flags -fsanitize=thread lanes_test.cpp -o lanes_tsan "$out/libluajit.a" -pthread -ldl -lm
./lanes_tsan "$out"

# The engine side
mkdir "$out/xrGame"
# ../xrEngine and ../xrCore of the includes: beside xrGame, as in src/
mkdir "$out/xrEngine" "$out/xrCore"
touch "$out/xrEngine/device.h" "$out/xrEngine/Render.h" "$out/xrCore/FS.h" "$out/xrCore/LocatorAPI.h"
cp -r "$here"/glue/. "$out/xrGame/"
cp "$root"/src/xrGame/script_workers_lanes.cpp "$root"/src/xrGame/script_workers_lanes.h "$root"/src/xrGame/script_workers_lanes_api.h \
   "$root"/src/xrGame/script_workers_lanes_core.h "$root"/src/xrGame/script_own_ref.h "$out/xrGame/"
cd "$out/xrGame"
$CXX $flags -I. -fsanitize=address,undefined glue_test.cpp script_workers_lanes.cpp -o glue "$out/libluajit.a" -pthread -ldl -lm
./glue "$out/xrGame"
$CXX $flags -I. -fsanitize=thread glue_test.cpp script_workers_lanes.cpp -o glue_tsan "$out/libluajit.a" -pthread -ldl -lm
./glue_tsan "$out/xrGame"
