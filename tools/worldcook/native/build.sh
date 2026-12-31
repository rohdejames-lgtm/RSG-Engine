#!/bin/sh
# Linux: builds ../_build/worldcook_lzo.so
set -e
cd "$(dirname "$0")"
core=${XRCORE:-../../../src/xrCore}
mkdir -p ../_build
${CXX:-g++} -O2 -w -fpermissive -fPIC -shared -I. -include ./stdafx.h -I"$core" lzo_wrap.cpp \
	"$core/rt_lzo_init.cpp" "$core/rt_lzo1x_9x.cpp" "$core/rt_lzo1x_d2.cpp" -o ../_build/worldcook_lzo.so
