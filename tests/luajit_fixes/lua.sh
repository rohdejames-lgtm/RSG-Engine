#!/bin/sh
# lua.sh <out>: the tree's LuaJIT as a command line program for Linux: <out>/lua.
# ROOT: another source tree to take it from (for a comparison with an older state). LJFLAGS: more compiler flags.
set -e
out=$(mkdir -p "$1" && cd "$1" && pwd)
here=$(cd "$(dirname "$0")" && pwd)
root=${ROOT:-$(cd "$here/../.." && pwd)}
cp -r "$root/src/3rd party/luajit-2/src" "$root/src/3rd party/luajit-2/dynasm" "$out/"
cd "$out/src"
sed -i 's/^#if defined(_MSC_VER) && defined(_M_X64)$/#if 1/' lj_gc.c	# as in luabind_calls/build.sh
echo 'void *_InterlockedCompareExchangePointer(void *volatile *p, void *n, void *o) { return __sync_val_compare_and_swap(p, o, n); }' > lib_msvc.c
gcc -O1 -w -o host/minilua host/minilua.c -lm
host/minilua ../dynasm/dynasm.lua -LN -D JIT -D FFI -D P64 -o host/buildvm_arch.h vm_x86.dasc
gcc -O1 -w -I. -I../dynasm -o host/buildvm host/buildvm.c host/buildvm_peobj.c host/buildvm_lib.c host/buildvm_asm.c host/buildvm_fold.c
libs="lib_base.c lib_math.c lib_bit.c lib_string.c lib_table.c lib_io.c lib_os.c lib_package.c lib_debug.c lib_jit.c lib_ffi.c"
host/buildvm -m elfasm -o lj_vm.s
for mode in bcdef ffdef libdef recdef; do host/buildvm -m $mode -o lj_$mode.h $libs; done
host/buildvm -m vmdef -o jit/vmdef.lua $libs
host/buildvm -m folddef -o lj_folddef.h lj_opt_fold.c
ls lj_*.c lib_*.c | nice -n 19 xargs -P "${JOBS:-4}" -I{} gcc -O2 -g -fomit-frame-pointer -fno-stack-protector -U_FORTIFY_SOURCE -w $LJFLAGS -c {}
gcc -c -x assembler lj_vm.s -o lj_vm.o
gcc -O1 -w $LJFLAGS -I. -o ../lua luajit.c lj_*.o lib_*.o -lm -ldl -Wl,-E
