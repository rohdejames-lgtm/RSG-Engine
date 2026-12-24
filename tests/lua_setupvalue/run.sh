#!/bin/bash
# debug.setupvalue on a shared variable while the collector runs, with the tree's LuaJIT built for Linux
here=$(cd "$(dirname "$0")" && pwd); out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
( set -- "$here/../../src/3rd party/luajit-2" "$out/lj"
set -e; mkdir -p $2; cp -r "$1/src" "$1/dynasm" $2/; cd $2/src
gcc -O1 -w -o host/minilua host/minilua.c -lm; host/minilua ../dynasm/dynasm.lua -LN -D JIT -D FFI -D P64 -o host/buildvm_arch.h vm_x86.dasc
gcc -O1 -w -I. -I../dynasm -o host/buildvm host/buildvm.c host/buildvm_peobj.c host/buildvm_lib.c host/buildvm_asm.c host/buildvm_fold.c
libs="lib_base.c lib_math.c lib_bit.c lib_string.c lib_table.c lib_io.c lib_os.c lib_package.c lib_debug.c lib_jit.c lib_ffi.c"
host/buildvm -m elfasm -o lj_vm.s; for m in bcdef ffdef libdef recdef; do host/buildvm -m $m -o lj_$m.h $libs; done
host/buildvm -m vmdef -o jit/vmdef.lua $libs; host/buildvm -m folddef -o lj_folddef.h lj_opt_fold.c
ls lj_*.c lib_*.c | xargs -P 6 -I{} gcc -O1 -g -DLUA_USE_ASSERT -fno-stack-protector -U_FORTIFY_SOURCE -w -c {}; gcc -c -x assembler lj_vm.s -o lj_vm.o
cat > m.c <<'C'
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include <stdio.h>
int main(int c,char**v){lua_State*L=luaL_newstate();luaL_openlibs(L);if(luaL_dofile(L,v[1])){puts(lua_tostring(L,-1));return 1;}return 0;}
C
gcc -w -no-pie -o ../lj m.c *.o -lm -ldl
) && "$out/lj/lj" "$here/uv.lua"
