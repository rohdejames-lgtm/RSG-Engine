#!/bin/sh
# Jobs (src/xrCore/jobs.cpp) under ThreadSanitizer, then under AddressSanitizer, then the planted faults, which must
# be caught. Linux or WSL; on Windows: cl /std:c++17 /EHsc /O2 /DJOBS_STANDALONE /I src\xrCore tests\jobs\jobs_test.cpp src\xrCore\jobs.cpp
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/jobs_test.cpp "$here"/../../src/xrCore/jobs.h "$here"/../../src/xrCore/jobs.cpp "$out"
cd "$out"
build() { ${CXX:-g++} -std=c++17 -O1 -g -pthread -DJOBS_STANDALONE -Wall -Wextra -fsanitize="$1" jobs_test.cpp "$2" -o "$3"; }
export TSAN_OPTIONS=halt_on_error=1 # a broken queue may otherwise never end
caught() { # name, text that must be in the report, command
	name=$1 text=$2; shift 2
	if timeout 60 "$@" >report 2>&1; then echo "NOT CAUGHT: $name"; exit 1; fi
	grep -q "$text" report || { echo "WRONG REPORT: $name"; cat report; exit 1; }
	echo "caught: $name"
}
build thread jobs.cpp tsan
build address,undefined jobs.cpp asan
for i in $(seq "${ROUNDS:-5}"); do timeout 60 ./tsan; done
timeout 60 ./asan
caught "race between two jobs" "data race" ./tsan race
caught "job nobody waited for" "nobody waited for \[planted\]" ./tsan unwaited
grep -v "planted race" jobs.cpp > broken.cpp
if cmp -s jobs.cpp broken.cpp; then echo "nothing was taken out"; exit 1; fi
build thread broken.cpp broken
caught "lock taken out of main_apply" "data race" ./broken
echo "ALL PASSED"
