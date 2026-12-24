#!/bin/sh
# winabi.sh <out>: LuaJIT with the calling convention of Windows x64 on Linux, and the self test of the game with it.
# The interpreter and the compiler are built as for Windows (dynasm -D WIN, LJ_ABI_WIN), all C code with -mabi=ms.
# Between that and libc lies winabi_libc.c. Not covered: unwinding (SEH), the Windows versions of the memory functions.
# OPT: -O2 or -O3 only. With less gcc keeps a helper's own parameters in the 32 bytes that winabi_clobber.h spoils.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=${ROOT:-$(cd "$here/../.." && pwd)}
out=$(mkdir -p "$1" && cd "$1" && pwd)
CC=${CC:-gcc}; CXX=${CXX:-g++}; OPT=${OPT:--O2}
rm -rf "$out/lj"; mkdir -p "$out/lj"
cp -r "$root/src/3rd party/luajit-2/src" "$root/src/3rd party/luajit-2/dynasm" "$out/lj/"
cd "$out/lj/src"
sed -i 's/^#define LJ_ABI_WIN		0$/#define LJ_ABI_WIN		1/' lj_arch.h
test "$(grep -c '^#define LJ_ABI_WIN		1$' lj_arch.h)" = 4 || { echo "winabi.sh: LJ_ABI_WIN is set in another way now"; exit 1; }
# Errors leave C frames without unwinding them. Windows does that with the tables of the compiler (SEH), Linux has none
# for this convention. So the C functions that lie around an error keep nothing in registers the interpreter does not
# restore ($fixed below), and lua_pcall is called through winabi_pcall, which saves all of them
# (LJ_NO_UNWIND leaves out the part of lj_err.c for Linux, this the one for Windows)
sed -i 's/^#elif LJ_TARGET_X64 \&\& LJ_ABI_WIN$/#elif 0/' lj_err.c
grep -q '^#elif 0$' lj_err.c || { echo "winabi.sh: lj_err.c has changed"; exit 1; }
$CC -O1 -w -o host/minilua host/minilua.c -lm
host/minilua ../dynasm/dynasm.lua -LN -D JIT -D FFI -D P64 -D WIN -o host/buildvm_arch.h vm_x86.dasc
$CC -O1 -w -I. -I../dynasm -o host/buildvm host/buildvm.c host/buildvm_peobj.c host/buildvm_lib.c host/buildvm_asm.c host/buildvm_fold.c
libs="lib_base.c lib_math.c lib_bit.c lib_string.c lib_table.c lib_io.c lib_os.c lib_package.c lib_debug.c lib_jit.c lib_ffi.c"
host/buildvm -m elfasm -o lj_vm.s
for mode in bcdef ffdef libdef recdef; do host/buildvm -m $mode -o lj_$mode.h $libs; done
host/buildvm -m vmdef -o jit/vmdef.lua $libs
host/buildvm -m folddef -o lj_folddef.h lj_opt_fold.c
flags="$OPT -mabi=ms -DLJ_NO_UNWIND=1 -fno-stack-protector -fno-asynchronous-unwind-tables -U_FORTIFY_SOURCE -fcf-protection=none -w"
ls lj_*.c lib_*.c | nice -n 19 xargs -P "${JOBS:-4}" -I{} $CC $flags $LJFLAGS -c {}
fixed=$(for r in r12 r13 r14 r15 xmm6 xmm7 xmm8 xmm9 xmm10 xmm11 xmm12 xmm13 xmm14 xmm15; do printf -- '-ffixed-%s ' $r; done)
for file in lj_api lj_trace lj_dispatch; do $CC $flags $LJFLAGS $fixed -c $file.c; done
$CC -c -x assembler lj_vm.s -o lj_vm.o
clobber='-DSCRIPT_TRACE_SELFTEST_CLOBBER()=winabi_clobber()'
$CXX -std=c++17 $flags -fno-exceptions -fno-rtti -include "$here/winabi_clobber.h" "$clobber" \
	-I"$root/sdk/include" -I"$root/src/3rd party" -I"$root/src/3rd party/luajit-2/src" -I"$root/src/xrGame" -c "$here/winabi.cpp" -o winabi.o
objcopy --redefine-sym lua_pcall=winabi_pcall winabi.o
ld -r -o all.o lj_*.o lib_*.o winabi.o
nm -u all.o | awk '{print $2}' | grep -v "_GLOBAL_OFFSET_TABLE_\|winabi_pcall\|^std\|unwind_dwarf" | sort > "$out/libc.txt"
sed 's/.*/& ms_&/' "$out/libc.txt" > names.txt
objcopy --redefine-syms=names.txt all.o
$CC -O1 -w -c "$here/winabi_libc.c" -o winabi_libc.o
$CC -no-pie -o "$out/winabi" all.o winabi_libc.o -lm -ldl
