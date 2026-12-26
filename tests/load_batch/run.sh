#!/bin/sh
# The jobs that read files ahead (spawn_files_ahead), without the engine; where it exists also under ThreadSanitizer
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
${CXX:-g++} -std=c++17 -O2 -Wall "$here/load_batch_test.cpp" -o "$out/test" -pthread
"$out/test"
if ${CXX:-g++} -std=c++17 -O1 -g -fsanitize=thread "$here/load_batch_test.cpp" -o "$out/tsan" -pthread 2>/dev/null; then
	"$out/tsan"
fi
