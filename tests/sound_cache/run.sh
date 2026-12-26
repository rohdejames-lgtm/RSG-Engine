#!/bin/sh
# snd_cache_on_demand, snd_cache_size: the cache of decoded sounds against the one before the change.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..
before=${OLD_COMMIT:-7da4d752} # the last commit with the old cache
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cp "$here"/*.cpp "$here"/*.h "$out"
clean() { tr -d '\r' | sed '/#include/d; /#pragma/d'; }
{ echo '#include "soundrender_cache.h"'; clean < "$root/src/xrSound/SoundRender_Cache.cpp"; } > "$out/soundrender_cache.cpp"
tr -d '\r' < "$root/src/xrSound/SoundRender_Cache.h" > "$out/soundrender_cache.h"
for f in h cpp; do git -C "$root" show "$before:src/xrSound/SoundRender_Cache.$f" | clean; done > "$out/old_cache.inc"
cd "$out"
[ -n "$NO_SANITIZERS" ] || extra="-fsanitize=address,undefined"
${CXX:-g++} -std=c++17 -O1 -g -w $extra sound_cache_test.cpp -o test
nice -n 19 ./test
