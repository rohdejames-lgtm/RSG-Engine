#!/bin/bash
# The real script_play_callback, take_ended_script_animation, pop and clear with two threads. OLD=1: as before the repair.
set -e
cd "$(dirname "$0")/../.."; out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
get(){ if [ -n "$OLD" ]; then git show 23a625cb:src/xrGame/$1; else cat src/xrGame/$1; fi | tr -d '\r'; }
{ get stalker_animation_manager_inline.h | sed -n '/::pop_script_animation()/,/^}/p; /::clear_script_animations()/,/^}/p'
  get stalker_animation_script.cpp | sed -n '/::script_play_callback(/,/^}/p; /::take_ended_script_animation()/,/^}/p'; } > "$out/real.inc"
take="take_ended_script_animation();"; [ -z "$OLD" ] || take=""
b="clang++ -std=c++17 -w -pthread -I$out tests/script_animations/test.cpp"
$b "-DTAKE=$take" -O2 -o "$out/fast" & $b "-DTAKE=$take" -O1 -g -fsanitize=thread -o "$out/tsan" & wait
timeout 60 nice -n 19 "$out/fast" 3000000
timeout 60 nice -n 19 "$out/tsan" 200000
