#!/bin/sh
# ai_visible_native 2: differences that come from the target's brightness changing between the engine's question and the script's
# are told from real ones, and comparing changes nothing. visible_rules_core.h with the tree's LuaJIT.
# LUA=<folder>: a LuaJIT built before (src/, libluajit.a). The formula against the game's scripts: tests/equality/visible.sh of the add-on.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
if [ -z "$LUA" ]; then
	LUA=$out/lua; mkdir -p "$LUA"
	cp -r "$src/3rd party/luajit-2/src" "$src/3rd party/luajit-2/dynasm" "$LUA/"
	( cd "$LUA/src"
	gcc -O1 -w -o host/minilua host/minilua.c -lm
	host/minilua ../dynasm/dynasm.lua -LN -D JIT -D FFI -D P64 -o host/buildvm_arch.h vm_x86.dasc
	gcc -O1 -w -I. -I../dynasm -o host/buildvm host/buildvm.c host/buildvm_peobj.c host/buildvm_lib.c host/buildvm_asm.c host/buildvm_fold.c
	libs="lib_base.c lib_math.c lib_bit.c lib_string.c lib_table.c lib_io.c lib_os.c lib_package.c lib_debug.c lib_jit.c lib_ffi.c"
	host/buildvm -m elfasm -o lj_vm.s
	for m in bcdef ffdef libdef recdef; do host/buildvm -m $m -o lj_$m.h $libs; done
	host/buildvm -m vmdef -o jit/vmdef.lua $libs; host/buildvm -m folddef -o lj_folddef.h lj_opt_fold.c
	ls lj_*.c lib_*.c | xargs -P 4 -I{} gcc -O2 -fno-stack-protector -U_FORTIFY_SOURCE -w -c {}
	gcc -c -x assembler lj_vm.s -o lj_vm.o; ar rcs ../libluajit.a *.o )
fi
${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -I"$LUA/src" -I"$src/xrGame" "$here/visible_compare_test.cpp" \
	-o "$out/test" "$LUA/libluajit.a" -pthread -ldl -lm
"$out/test"
echo "tests/visible_compare: ok"
