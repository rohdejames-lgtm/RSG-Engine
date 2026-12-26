#!/bin/sh
# Cuts section_exist, line_exist, r_section and r_line out of the engine's Xr_ini.cpp, builds them against the
# stand-ins in ini_test.cpp and compares line_exist with the two searches it used to make.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
src="$here"/../../src/xrCore/Xr_ini.cpp
for f in 'int psIniTextCache = 1' 'static ini_text_cache<shared_str>& last_texts()' \
         'BOOL CInifile::section_exist(LPCSTR S) const' 'BOOL CInifile::line_exist(LPCSTR S, LPCSTR L) const' \
         'u64 CInifile::next_stamp()' \
         'const shared_str* CInifile::find_text(LPCSTR S, LPCSTR L) const' \
         'const shared_str* CInifile::search_text(LPCSTR S, LPCSTR L) const' \
         'const CInifile::Sect& CInifile::r_section(LPCSTR S) const' \
         'BOOL CInifile::r_line(LPCSTR S, int L, const char** N, const char** V) const'; do
	awk -v f="$f" 'index($0,f)==1{on=1} on{print} on&&(/^}/||/^int .*;/){exit}' "$src" >> "$out/cut.inl"
done
test "$(grep -c '^}' "$out/cut.inl")" = 8
cp "$here"/ini_test.cpp "$here"/../../src/xrCore/ini_text_cache.h "$out"
cd "$out"
${CXX:-g++} -std=c++17 -O1 -g ${SANITIZE--fsanitize=address,undefined} -Wall ini_test.cpp -o test
./test
