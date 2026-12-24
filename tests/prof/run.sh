#!/bin/sh
# The sampling profiler without Windows: the walk over Lua frames on a copied stack, script samples from another
# thread with the tree's LuaJIT, and the report tool. Not covered: suspending threads and RtlVirtualUnwind.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root="$here/../.."
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
CXX=${CXX:-g++}; CC=${CC:-gcc}
cp "$here"/*.cpp "$root"/src/xrEngine/prof_unwind.h "$out"

lj="$root/src/3rd party/luajit-2"
mkdir "$out/lj"; cp -r "$lj/src" "$lj/dynasm" "$out/lj/"
cd "$out/lj/src"
# The timer variant that Windows uses, with the locks of pthreads
sed -i 's/#define LJ_PROFILE_SIGPROF	1/#define LJ_PROFILE_PTHREAD	1/' lj_arch.h
grep -q 'LJ_PROFILE_SIGPROF	1' lj_arch.h && exit 1
$CC -O1 -w -o host/minilua host/minilua.c -lm
host/minilua ../dynasm/dynasm.lua -LN -D JIT -D FFI -D P64 -o host/buildvm_arch.h vm_x86.dasc
$CC -O1 -w -I. -I../dynasm -o host/buildvm host/buildvm.c host/buildvm_peobj.c host/buildvm_lib.c host/buildvm_asm.c host/buildvm_fold.c
libs="lib_base.c lib_math.c lib_bit.c lib_string.c lib_table.c lib_io.c lib_os.c lib_package.c lib_debug.c lib_jit.c lib_ffi.c"
host/buildvm -m elfasm -o lj_vm.s
for mode in bcdef ffdef libdef recdef; do host/buildvm -m $mode -o lj_$mode.h $libs; done
host/buildvm -m vmdef -o jit/vmdef.lua $libs
host/buildvm -m folddef -o lj_folddef.h lj_opt_fold.c
$CC -O2 -Wall -Wno-unused-function -c lj_profile.c -o lj_profile.o
ls lj_*.c lib_*.c | grep -v lj_profile.c | nice xargs -P 2 -I{} $CC -O2 -fomit-frame-pointer -fno-stack-protector -U_FORTIFY_SOURCE -w -c {}
$CC -c -x assembler lj_vm.s -o lj_vm.o
ar rcs "$out/libluajit.a" *.o

tr -d '\r' < "$root/src/xrGame/prof_lua.cpp" | sed -n '/^void add_caller(/,/^}/p' > "$out/add_caller.inc"
grep -q luajit "$out/lua_test.cpp"; grep -q lua_getinfo "$out/add_caller.inc"

cd "$out"
flags="-std=c++17 -O1 -g -Wall -Wextra -I$out/lj/src"
$CXX $flags -fsanitize=address,undefined unwind_test.cpp -o unwind
./unwind
$CXX $flags lua_test.cpp -o lua libluajit.a -pthread -ldl -lm
./lua
python3 -I "$here/report_test.py" "$root/tools/prof/prof_report.py"
