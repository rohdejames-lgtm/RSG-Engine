#!/bin/sh
# The real function, cut out of src/xrCore/thread_plan.h
set -e
cd "$(dirname "$0")"
sed -n '/^struct RankedProcessor/,/^\/\/ mode 1: two different/p' ../../src/xrCore/thread_plan.h | sed '$d' | tr -d '\r' > plan.inc
${CXX:-g++} -std=c++17 -O2 -Wall best_cores_test.cpp -o best_cores_test
./best_cores_test
rm -f plan.inc best_cores_test best_cores_test.exe
