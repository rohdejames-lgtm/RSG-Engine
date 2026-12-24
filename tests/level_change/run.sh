#!/bin/sh
# A level change whose autosave fails, with the engine's change_level() as it is and as it was.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$here/../..; old=${OLD_COMMIT:-dee6f91a}
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
cut() { tr -d '\r' | sed -n '/^bool CALifeUpdateManager::change_level/,/^}/p' > "$out/change_level_part.h"; }
build() { ${CXX:-g++} -std=c++17 -O1 -g -w -fsanitize=address,undefined -I"$out" $1 "$here/level_change_test.cpp" -o "$out/test"; }
cut < "$root/src/xrGame/alife_update_manager.cpp"; build; "$out/test"
git -C "$root" show "$old:src/xrGame/alife_update_manager.cpp" | cut; build -DOLD
if "$out/test"; then echo "the fault from before is not noticed"; exit 1; fi
echo "level_change: passed"
