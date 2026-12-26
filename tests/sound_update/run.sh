#!/bin/sh
# snd_mt_update: the files of src/xrSound (without the OpenAL core) with the vorbis decoder of sdk/, a stand-in
# for OpenAL and a scripted game. Switch off and on must play the same bytes with the same parameters and tell
# the game the same; then the same with threads at random speed, also under ThreadSanitizer.
# "run.sh time" prints what an update costs the game thread.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root="$here/../.."
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
mkdir -p "$out/inc/ogg" "$out/s"
cp -r "$root/src/3rd party/OpenAL-new/include/AL" "$out/inc/AL"
cat > "$out/inc/ogg/config_types.h" <<EOF
#include <stdint.h>
typedef int16_t ogg_int16_t; typedef uint16_t ogg_uint16_t; typedef int32_t ogg_int32_t;
typedef uint32_t ogg_uint32_t; typedef int64_t ogg_int64_t; typedef uint64_t ogg_uint64_t;
EOF
for f in sound.h SoundRender.h SoundRender_Ahead.h SoundRender_Ahead.cpp SoundRender_Cache.h SoundRender_Cache.cpp \
	SoundRender_Core.h SoundRender_Core.cpp SoundRender_Core_Processor.cpp SoundRender_Core_StartStop.cpp \
	SoundRender_Core_SourceManager.cpp SoundRender_Emitter.h SoundRender_Emitter.cpp SoundRender_Emitter_FSM.cpp \
	SoundRender_Emitter_StartStop.cpp SoundRender_Emitter_streamer.cpp SoundRender_Environment.h SoundRender_Front.h \
	SoundRender_Front.cpp SoundRender_Source.h SoundRender_Source.cpp SoundRender_Source_loader.cpp \
	SoundRender_Target.h SoundRender_Target.cpp SoundRender_TargetA.h SoundRender_TargetA.cpp; do
	src="$root/src/xrSound/$f"; [ -f "$src" ] || src="$root/src/xrSound/Sound.h"
	low=$(echo "$f" | tr A-Z a-z)
	# names in lower case, engine headers dropped (stdafx.h of the test has what is needed)
	tr -d '\r' < "$src" | sed -E '/#include "(\.\.|NotificationClient|cl_intersect)/d; /#include <msacm/d; s/(#include ")(\.\\)?([^"]*)/\1\L\3/' > "$out/s/$low"
done
# these checks look at half of a 64-bit pointer only
sed -i -E 's/\*\(int\*\)\(&?owner_data->feedback\)/owner_data->feedback != 0/' "$out/s/soundrender_emitter_fsm.cpp"
sed -i '/^void CSoundRender_Core::i_create_all_sources/,$d' "$out/s/soundrender_core_sourcemanager.cpp"
cp "$here"/*.h "$here"/*.cpp "$here"/../sound_cache/virtual_memory.h "$out/s"
inc="-I$out/s -I$out/inc -I$root/sdk/include"
build()
{
	flags=$1; dir=$out/$2; mkdir "$dir"
	for f in "$root"/sdk/include/ogg/src/*.c $(ls "$root"/sdk/include/vorbis/lib/*.c | grep -v 'barkmel\|tone\|psytune'); do
		echo "${CC:-gcc} $(echo "$flags" | sed 's/address,undefined.*/address/') -w $inc -I$root/sdk/include/vorbis/lib -c $f -o $dir/c_$(basename "$f").o"
	done > "$dir/jobs"
	for f in "$out"/s/*.cpp; do
		echo "${CXX:-g++} -std=c++17 $flags -w -fpermissive $inc -c $f -o $dir/$(basename "$f").o"
	done >> "$dir/jobs"
	xargs -P 4 -I{} sh -c '{}' < "$dir/jobs"
	${CXX:-g++} $flags "$dir"/*.o -o "$dir/test" -pthread -lm
}
if [ "$1" = time ]; then
	build "-O2" fast
	"$out/fast/test" time
	exit
fi
build "-O1 -g -fsanitize=address,undefined -fno-sanitize=alignment,shift,vptr" asan
"$out/asan/test"
build "-O1 -g -fsanitize=thread" tsan
"$out/tsan/test" quick
