#!/bin/sh
# The touch test asks each object once an update instead of twice: the same reports in the same order as before.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; old=${OLD_COMMIT:-97ebe3a3}
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
part() { tr -d '\r' | sed -n '/^void Touch::feel_touch_update/,/^}/p'; }
mkdir "$out/now" "$out/before"
part < "$root/src/xrEngine/Feel_Touch.cpp" > "$out/now/update_part.h"
git -C "$root" show "$old:src/xrEngine/Feel_Touch.cpp" | part > "$out/before/update_part.h"
for v in now before; do
	cp "$here/touch_twice_test.cpp" "$out/$v/"
	${CXX:-g++} -std=c++17 -O1 -g -fsanitize=address,undefined "$out/$v/touch_twice_test.cpp" -o "$out/$v/test"
	"$out/$v/test" > "$out/$v/text" 2> "$out/$v/asked"; echo "$v: $(cat "$out/$v/asked")"
done
cmp "$out/now/text" "$out/before/text"
echo "touch_twice: passed, $(wc -l < "$out/now/text") lines the same"
