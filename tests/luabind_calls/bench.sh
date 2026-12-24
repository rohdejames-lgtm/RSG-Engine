#!/bin/sh
# bench.sh <older tree>: the benchmark with the LuaJIT and luabind of an older tree and of this one
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
ROOT="$1" "$here/build.sh" "$out/old" bench.cpp
"$here/build.sh" "$out/new" bench.cpp
"$out/old/bench" > "$out/old.txt"; "$out/new/bench" > "$out/new.txt"
paste "$out/old.txt" "$out/new.txt"
