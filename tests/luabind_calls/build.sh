#!/bin/sh
# build.sh <out> [test.cpp...]: the tree's LuaJIT and luabind as Linux libraries in <out>, and the tests with them.
# ROOT: another source tree to take them from (for a comparison with an older state).
# JOBS: compilers at once (4). TESTS: folder of the tests, if not this one.
# LJFLAGS and LBFLAGS add compiler flags (sanitizers, -DLUA_USE_ASSERT).
set -e
out=$(mkdir -p "$1" && cd "$1" && pwd); shift
here=$(cd "$(dirname "$0")" && pwd)
root=${ROOT:-$(cd "$here/../.." && pwd)}
CXX=${CXX:-g++}; CC=${CC:-gcc}
mkdir -p "$out/lj" "$out/lb"
cp -r "$root/src/3rd party/luajit-2/src" "$root/src/3rd party/luajit-2/dynasm" "$out/lj/"
cd "$out/lj/src"
# The prefetch for the walk over all userdata is only switched on for MSVC
sed -i 's/^#if defined(_MSC_VER) && defined(_M_X64)$/#if 1/' lj_gc.c
grep -q '^#if 1$' lj_gc.c
echo 'void *_InterlockedCompareExchangePointer(void *volatile *p, void *n, void *o) { return __sync_val_compare_and_swap(p, o, n); }' > lib_msvc.c
$CC -O1 -w -o host/minilua host/minilua.c -lm
host/minilua ../dynasm/dynasm.lua -LN -D JIT -D FFI -D P64 -o host/buildvm_arch.h vm_x86.dasc
$CC -O1 -w -I. -I../dynasm -o host/buildvm host/buildvm.c host/buildvm_peobj.c host/buildvm_lib.c host/buildvm_asm.c host/buildvm_fold.c
libs="lib_base.c lib_math.c lib_bit.c lib_string.c lib_table.c lib_io.c lib_os.c lib_package.c lib_debug.c lib_jit.c lib_ffi.c"
host/buildvm -m elfasm -o lj_vm.s
for mode in bcdef ffdef libdef recdef; do host/buildvm -m $mode -o lj_$mode.h $libs; done
host/buildvm -m vmdef -o jit/vmdef.lua $libs
host/buildvm -m folddef -o lj_folddef.h lj_opt_fold.c
ls lj_*.c lib_*.c | nice -n 19 xargs -P "${JOBS:-4}" -I{} $CC -O2 -fomit-frame-pointer -fno-stack-protector -U_FORTIFY_SOURCE -w $LJFLAGS -c {}
$CC -c -x assembler lj_vm.s -o lj_vm.o
ar rcs "$out/libluajit.a" *.o
cd "$out"
# The engine's settings: no exceptions, no checks. The headers MSVC finds by itself are named here
lib="$root/src/3rd party"
flags="-std=c++17 -O2 -g -w -fpermissive -DNDEBUG -DLUABIND_BUILDING -DLUABIND_NO_EXCEPTIONS -D__cdecl= -include cstring -include limits -include algorithm $LBFLAGS"
ls "$lib"/luabind/luabind/src/*.cpp | nice -n 19 xargs -d '\n' -P "${JOBS:-4}" -I{} sh -c '
  c=$1 flags=$2 lib=$3 root=$4 file=$5
  $c $flags -I"$lib" -I"$lib/luabind" -I"$root/sdk/include" -I"$lib/luajit-2/src" -c "$file" -o lb/$(basename "$file" .cpp).o' - "$CXX" "$flags" "$lib" "$root" {}
ar rcs libluabind.a lb/*.o
for test in "$@"; do
  nice -n 19 $CXX $flags -I"$here" -I"$lib" -I"$lib/luabind" -I"$root/sdk/include" -I"$lib/luajit-2/src" -I"$here/../../src/xrGame" \
     "${TESTS:-$here}/$test" libluabind.a libluajit.a -o "$(basename "$test" .cpp)" -pthread -ldl -lm
done
