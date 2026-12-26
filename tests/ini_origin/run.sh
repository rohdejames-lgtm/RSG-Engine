#!/bin/sh
# CInifile keeps 16 bytes of a line and the file it came from as a number beside it: all answers have to be the same bytes as
# with the CInifile whose lines were 32 bytes (7da4d752). Both are compiled as they are in the engine.
# CONFIGS=<folder "configs" with system.ltx> reads real files as well and prints the memory both take.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../..
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cd "$root"
make_one() # folder, how a file of the engine is read, flags
{
	mkdir -p "$out/$1"
	for f in Xr_ini.cpp xr_ini.h ini_text_cache.h mezz_stringbuffer.h mezz_stringbuffer.cpp xr_trims.cpp; do $2 src/xrCore/$f > "$out/$1/$f"; done
	cp "$here"/*.h "$here"/test.cpp "$out/$1"
	: > "$out/$1/fs_internal.h"
	# what only Microsoft's compiler takes; and of xr_trims.cpp the first functions, up to _GetItem
	sed -i 's/xr_string FileName = split_name;/xr_string FileName(split_name);/; s/xr_string currentLine = str;/xr_string currentLine(str);/' "$out/$1/Xr_ini.cpp"
	sed -i 's/getFilename(std::string& s)/getFilename(std::string s)/' "$out/$1"/mezz_stringbuffer.*
	sed -i 's/(p > 0)/(p != 0)/; /^LPSTR _GetItem(/,/^}/{/^}/q}' "$out/$1/xr_trims.cpp"
	(cd "$out/$1" && ${CXX:-g++} -std=c++17 -O2 -w -fpermissive $3 $FLAGS -I. "-I$root/src/3rd party" test.cpp Xr_ini.cpp mezz_stringbuffer.cpp xr_trims.cpp -o ../test_$1)
}
now() { cat "$1"; }
before() { git show "7da4d752:$1"; }
make_one now now ""
make_one before before -DBEFORE
for folder in "" "$CONFIGS"; do
	for one in before now; do nice -n 19 "$out/test_$one" "$out/$one.bin" ${folder:+"$folder"}; done
	cmp "$out/now.bin" "$out/before.bin"
	echo "same: $(wc -c < "$out/now.bin") bytes"
	[ -n "$CONFIGS" ] || break
done
