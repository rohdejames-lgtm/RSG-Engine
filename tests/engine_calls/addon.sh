#!/bin/sh
# addon.sh <addon program> <first seed> <seeds> <frames>: with three sets of scripts, as the add-on's tests/equality/run.sh
# has them: the merged installation, the scripts on GitHub alone, Stealth Crash Fix's get_visible_value.
# ADDON: folder of the add-on, GAME: folder with unpacked/, gamma-src/ and test-*-full/, both only read.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
addon=${ADDON:-$root/gamma-addon-hear-less}; game=${GAME:-$root/game}
base="$game/unpacked/scripts"; g="$game/gamma-src/Stalker_GAMMA/G.A.M.M.A"; a="$g/modpack_addons"; s=gamedata/scripts
merged=${MERGED:-$(ls -td "$game"/test-*-full 2>/dev/null | head -1)/$s}
if [ ! -f "$addon/tests/equality/world.lua" ] || [ ! -d "$base" ] || [ ! -d "$a" ] || [ ! -f "$merged/ui_mcm.script" ]; then
	echo "NOT TESTED with the add-on's scripts: they or GAMMA's are not there"; exit 0
fi
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
files() { # files <visual_memory_manager> <axr_main>
	for n in _g xr_logic xr_conditions xr_gulag utils_obj stalker_generic rx_ff gameplay_silent_kills; do printf '%s\t%s\n' $n "$base/$n.script"; done
	printf '%s\t%s\n' _g_patches "$g/modpack_patches/$s/_g_patches.script" axr_main "$2" visual_memory_manager "$1" \
		xr_combat_ignore "$a/45- Stealth Overhaul - xcvb/$s/xr_combat_ignore.script" \
		guards_spawner "$a/xcvb's Guards Spawner/$s/guards_spawner.script" \
		gameplay_peace_zone "$a/160- Military not attacked by duty at Rostok - GhenTuong/$s/gameplay_peace_zone.script" \
		grok_sin_allied_to_mutants "$a/G.A.M.M.A. Sin and Mutants are Allies/$s/grok_sin_allied_to_mutants.script" \
		gameplay_disguise "$a/G.A.M.M.A. Disguise does not remove patches/$s/gameplay_disguise.script" \
		momo_multihit_fix "$a/G.A.M.M.A. Close Quarter Combat/$s/momo_multihit_fix.script" \
		ui_options "$a/G.A.M.M.A. UI/$s/ui_options.script"
}
files "$a/290- Atmospherics Shaders Weathers and Reshade Latest - Hippobot/$s/visual_memory_manager.script" \
	"$g/modpack_patches/$s/axr_main.script" > "$tmp/github"
files "$a/G.A.M.M.A. Stealth Crash Fix/$s/visual_memory_manager.script" "$here/../../$s/axr_main.script" > "$tmp/crash_fix"
for n in _g xr_logic xr_conditions xr_gulag utils_obj stalker_generic rx_ff gameplay_silent_kills _g_patches axr_main visual_memory_manager \
	xr_combat_ignore guards_spawner gameplay_peace_zone grok_sin_allied_to_mutants gameplay_disguise momo_multihit_fix ui_options \
	ui_mcm gameplay_silent_kills_option_cache he_is_with_me z_companions_dont_blow_disguises xcv_phantoms arszi_psy a_idiots_config z_idiots_patches; do
	if [ -f "$merged/$n.script" ]; then printf '%s\t%s\n' $n "$merged/$n.script"; else printf '%s\t%s\n' $n "$base/$n.script"; fi
done > "$tmp/merged"
printf 'install\t%s\nltx\t%s\n' "${merged%/scripts}" "$game/unpacked/configs/ai_tweaks" >> "$tmp/merged"
seed=$2
while [ "$seed" -lt $(($2 + $3)) ]; do
	for set in merged github crash_fix; do
		"$1" "$addon/tests/equality" "$tmp/$set" "$seed" "$4" < /dev/null > "$tmp/out" 2>&1 || { echo "scripts $set, seed $seed"; cat "$tmp/out"; exit 1; }
		echo "scripts $set, seed $seed:$(tail -1 "$tmp/out")"
	done
	seed=$((seed + 1))
done
