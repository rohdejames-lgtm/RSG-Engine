#!/bin/sh
# near_texts.h with the engine's str_container cut out of xrstring.h and xrstring.cpp, and pointer_search.h: the same answers
# with shared_str_near 0 and 1, on several threads. "run.sh time": nanoseconds of both.
set -e
here=$(cd "$(dirname "$0")" && pwd); src=$here/../../src
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/near_texts_test.cpp "$here"/../shared_str/stand_in.h "$src"/xrCore/near_texts.h "$src"/xrGame/pointer_search.h "$out"
tr -d '\r' < "$src"/xrCore/xrstring.h | sed -n '/^struct XRCORE_API str_value/,/^namespace std/p' | sed 's/xr_hash<xr_string>()(s.value)/s.hash/;$d' > "$out/string_h.inc"
tr -d '\r' < "$src"/xrCore/xrstring.cpp | sed -n '/^XRCORE_API .*g_pStringContainer/,/^\/\/ do nothing for now/p' > "$out/string_cpp.inc"
grep -q '::find(' "$out/string_cpp.inc"
cd "$out"
${CXX:-g++} -std=c++17 -O2 -g -w -fpermissive -pthread $SANITIZE near_texts_test.cpp -o test
./test "$@"
