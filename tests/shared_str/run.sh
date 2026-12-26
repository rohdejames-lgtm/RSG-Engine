#!/bin/sh
# shared_str and str_container cut out of xrstring.h and xrstring.cpp: the counters of the code before on several threads,
# then the class without counters, under Address, UndefinedBehavior and ThreadSanitizer. "run.sh time": cost of a copy.
set -e
here=$(cd "$(dirname "$0")" && pwd); cd "$here/../.."; before=9bc2fb68
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT; mkdir "$out/now" "$out/old"
cut() { # <how to read a file> <folder>
	cp "$here"/*.cpp "$here"/*.h src/xrCore/near_texts.h "$2"
	$1 src/xrCore/xrstring.h | tr -d '\r' | sed -n '/^struct XRCORE_API str_value/,/^namespace std/p' | sed 's/xr_hash<xr_string>()(s.value)/s.hash/;$d' > "$2/string_h.inc"
	$1 src/xrCore/xrstring.cpp | tr -d '\r' | sed -n '/^XRCORE_API .*g_pStringContainer/,/^\/\/ do nothing for now/p' > "$2/string_cpp.inc"
	$1 src/xrCore/intrusive_ptr.h | tr -d '\r' | grep -v '_thread_types.h\|typedef object_type object_type' | sed 's/typename _intrusive_ptr::object_type/object_type/' > "$2/intrusive_ptr.h"
	grep -q '^class shared_str' "$2/string_h.inc"; grep -q '::dock(' "$2/string_cpp.inc"
}
now() { cat "$1"; }
old() { git show "$before:$1"; }
cut now "$out/now"; cut old "$out/old"
build() { ${CXX:-g++} -std=c++17 -g -w -fpermissive -pthread "$@"; }
build -O2 -DOLD "$out/old/shared_str_test.cpp" -o "$out/before"
if [ "$1" = time ]; then
	build -O2 "$out/now/shared_str_test.cpp" -o "$out/after"
	echo "before:"; "$out/before" time; echo "now:"; "$out/after" time; exit
fi
echo "the code before:"; "$out/before"
build -O1 -fsanitize=address,undefined "$out/now/shared_str_test.cpp" -o "$out/test"; echo "now:"; ASAN_OPTIONS=detect_leaks=0 "$out/test"
build -O1 -fsanitize=thread "$out/now/shared_str_test.cpp" -o "$out/tsan"; "$out/tsan"
