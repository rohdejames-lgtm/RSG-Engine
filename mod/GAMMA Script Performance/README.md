# G.A.M.M.A. script performance

A Mod Organizer mod folder that makes G.A.M.M.A.'s most called Lua scripts cheaper without changing what they decide. No original
file is replaced: the add-on swaps single functions when a game starts.

**Install:** put this folder into Mod Organizer's `mods` and enable it. Its position in the list does not matter, because it brings
only new file names; its start script sorts behind all others.

**Settings:** the top of `gamedata/scripts/gamma_perf_config.script`, one switch per part. While the game runs:
`gamma_perf_core.enable("enemy_check", false)`. `measure = true` logs calls and milliseconds of four entry points every 10 seconds.

## Parts

| Part | Replaces | May be older than "now" |
|---|---|---|
| `callback_lists` | sending of script callbacks. With an engine that has `call_apart`, a listener of save_state that uses an object the game has removed ends only itself, so the scripts' part of the save is still written; the log names it | no |
| `object_class` | IsStalker, IsWeapon, IsLauncher, character_community, IsWounded | no |
| `enemy_check` | xr_combat_ignore.is_enemy (Stealth Overhaul's or Idiots' version), ignore_enemy_by_overrides | one frame: hour, rain, level, emission running, community of NPCs, squad, companion flag, story ids, shelter job |
| `enemy_listeners` | on_enemy_eval of guards_spawner, gameplay_peace_zone, grok_sin_allied_to_mutants, he_is_with_me, xcv_phantoms, arszi_psy | one frame: guard squads, squad of an NPC, level, companion flag, which objects are phantoms |
| `enemy_zones` (on as delivered; needs the engine's `enemy_answer_note`) | the engine's question "is this my enemy" for two ordinary stalkers, companions mod's `is_enemy` only | after an answer the engine is told up to which distance the answer is "enemy" (60 m) and beyond which "no enemy" (108 m); it answers by itself, and writes `enemy_id` as the callback does, until the add-on reports a change. The add-on looks once per frame at everything the rules read: emission, level, safe zones, listeners, settings, and per NPC logic lines, squad, companion, hostage, guard, phantom. **Difference**: a change made by another script in the middle of a frame counts from the next frame, not at once. Works only while every listener of on_enemy_eval is one the add-on stands in for; `tools/start_log.lua` tests that with a whole installation. `ai_counters 1`: every 10 s a line with the reasons why pairs got no zones. With an engine that has the console variable `ai_answers_look_spread` (1 as delivered) the look at the single NPCs goes by parts: each one once in 200 ms (`enemy_look_ms`), a few in every frame, and in the next frame after a hit, a death, a new logic section or joining or leaving the companions; **difference**: another change of one NPC counts up to 0.2 s later. What holds for everybody is still looked at in every frame. `ai_answers_look_spread 0` = everyone in every frame; 2 = that, and the log names the changes that 1 would have seen later. With a newer engine the per-frame look asks one engine function for all watched NPCs (`enemy_answers_facts`, same values), and the add-on tells the engine when callbacks change nothing for others (`enemy_answers_quiet`, used by `mt_hearing 2`). |
| `visibility` | visual_memory_manager.get_visible_value | one frame: settings, time, weather light, the player's weight, stance, torch. An engine with `visible_value_rules` can work the same formula out itself (console: `ai_visible_native`, 1 as delivered); test: `tests/equality/visible.sh` |
| `friendly_fire` | rx_ff's check for friends in the line of fire | one frame: positions used to rule out far friends; `ff_slack` metres of margin |
| `state_manager` | state_mgr's evaluators, set_state, update | no |
| `evaluators` | the scheme evaluators: wounded, danger, meet, abuse, corpses, walker, remark ... | no |
| `hear` | xr_hear.hear_callback; with a new engine also: sounds nobody would use never reach the scripts, see below | the kind of a sound type is kept (constant) |
| `zero_hits` | nothing; a new engine no longer calls the hit callbacks for heard shots (hits of 0) | no |
| `npc_update` | listeners with nothing to do; the `invulnerable` line | the line is kept until the NPC's logic file or section changes |
| `condlists` | xr_logic.pick_section_from_condlist | no |
| `bullet_info` | momo_multihit_fix's buck_shot | kept for the session (system.ltx) |
| `ini_text` (needs the engine's `r_string_or_nil`) | r_string_ex, r_float_ex, r_bool_ex of ini_file, r_value of ini_file_ex (_g_patches) | no |
| `options_cache` | ui_options.get | one frame, forgotten when an option is written |
| `mcm_cache` | ui_mcm.get | the same |
| `dead_objects` | scripts that use an NPC or item after the game has removed it, see below | no |
| `failed_saves` (needs `callback_lists` and the engine's `last_save_failed`) | soulslike's listener for console commands: with hardcore saves it deletes the character's other saves after every "save", also when that save failed; then it is not called | no |
| `saved_options` (needs `callback_lists`) | the listeners for save_state and load_state of smr_config and dph_mcm_save_storage (MCM's "store in save") | no: the options they keep in a save are found by halving the engine's sorted list of names, not by splitting all 3000 names for each module; same contents, another order inside the file |
| `plain_saves` | STATE_Write of 22 classes in se_item, se_zones, se_artefact and se_car that only calls the one of the engine's class | no |
| `hud_markers` | utils_catspaw_hudmarks (used by "Interaction Dot Marks"): UIHUDMarker.Update and .actor_on_update, HUDMarkerManager.Update and .actor_on_update, get_nearest. A marker is updated once per frame, by the engine as a dialog, no longer also by its callback; markers with a visible prompt keep both, because the prompt takes its place from the marker in between. With `marker_engine` and an engine that has `game.hud_marker_point`, the engine says whether a marker is on the screen; with `game.hud_marker_sleep` it goes on asking by itself while a marker is off it. | a marker's id, bone, offset and "always shown" settings: 16 updates |
| `marker_prompts` | ui_hud_dotmarks' InteractPrompt.actor_on_update: for a prompt that is switched off and of no special kind the original does nothing; that is found out with five look-ups instead of its six methods | what the prompt was made with (its marker, kind, conditions): 16 updates |
| `marker_names` | the metatables of dotmarks_main, ui_hud_dotmarks and dotmarks_hint_filters (import_metatable): a name of another script is found in one function call, in the same order as before | no; a name nobody has is remembered, and found when it is put into `_G` |
| `marker_rest` (needs `hud_markers`, `callback_lists` and an engine with `game.hud_marker_sleep_far`) | the same markers when their object is out of reach (2.5 m for most), where they show nothing: the engine leaves out 15 of 16 updates until the object comes within half a metre of reach, leaves the screen, is taken or vanishes. Meanwhile neither the marker nor its prompts (with `marker_prompts`) are called for actor_on_update; HUDMarkerManager.DelMarker and InteractPrompt.ShowPrompt wake them. Same dots and prompts in the same frames; the line of sight is looked at up to 0.25 s earlier or later than in the original, which looks every 0.25 s | a changed option of the markers: 15 updates |
| `ended_markers` | UIHUDMarker.Destroy: a marker that has ended is taken off the callback lists. In the original every marker of the session stays there, a cost per frame that grows with the time played | no |

"One frame" means: read when first asked in a frame, so a change made later in that frame counts from the next one. Class and section
of an object are kept while it is online and read again every `static_refresh_ms` (5 s).

`fix_surge_job_rule` (off) **changes behaviour**: NPCs with a shelter job ignore enemies more than 25 m from the shelter only during
emissions, not always. It concerns Stealth Overhaul's is_enemy only; with the companions mod "Idiots" that function is not used.

## Objects that are gone

Part `dead_objects` makes nothing cheaper. Some scripts keep an NPC and use it later, when its body has been removed. The engine then crashed
or paused the game; an engine with `lua_dead_object_error` ends what it was calling with a Lua error instead. That can be far more than the one
thing that failed, so:

- **Timed events** (`CreateTimeEvent`, `demonized_time_events`): the event that failed counts as finished, the others go on. Without this the
  engine removes the one call that runs all timed events, and none happens any more until the next load. This covers grok_nes and
  grok_no_north_faction_in_south (body removed 0.15 s later), trader_autoinject, item_trashcan and others that hand an object to an event.
- **Timed effects** of perk_based_artefacts, momopate_pba_tweaks and drx_da_main: the same. "Thistle" hurts an NPC for seven more seconds.
- **drx_da_main, rebounder anomaly**: its hit listener keeps the NPC's id instead of the NPC and the anomaly.
- **close_combat_weapons_launchers**: looks the NPC up again one frame after it appeared.
- **liz_fdda_redone_body_search** with Haruka's skills: forgets the last body when it is gone; otherwise every search failed until the next NPC died.

The first two need such an engine: only it tells this error from others. All other errors are passed on, with the traceback in their text.

## Calls the engine leaves out

With an engine that has `npc:skip_zero_hits` and `npc:set_script_sound_filter` (tested on each object; without them nothing changes),
`gamma_perf_filter.script` tells it per NPC and mutant which callbacks would do nothing:

- **Hits of 0**, one for each shot heard from another team: left out while the binder's `hit_callback` and the functions that hand it to the
  engine (`net_spawn`, `reinit`) are known versions. They return at once for `amount <= 0`.
- **Sounds**: only WPN_hit, MST_attack and MST_damage closer than 30 m are delivered, and none at all to a mutant or to an NPC whose
  `danger_flag` is true. The filter is lifted, in the same call, when a listener for `npc_on_hear_callback` registers that the add-on does not
  know (for everybody), when the NPC's section has `on_sound` lines, and when its scripted combat type becomes assault, support, snipe or
  guard. It needs the parts `hear` and `callback_lists`; for `danger_flag` also `evaluators`.
- **Sounds in a fight** (engines with `npc:skip_fight_sounds`): while such a filter is on, none are delivered as long as the NPC has a best
  enemy. The known listeners return without doing anything then.
- A mod that writes `hear_sounds` or `script_combat_type` itself, or exchanges one of these functions after the start, is noticed at the
  NPC's next update; until then sounds the filter drops are missed. No script of the full installation does that.

## Evaluators the engine answers itself

With an engine that has `property_evaluator_npc`, `npc:set_state_goal` and `planner:replace_evaluator`, part `state_manager` gives each NPC's
state planner the engine's evaluators for the 17 questions about movement, mental state and body state, at the NPC's first update. They
answer what the script evaluators answer, without a call into Lua; the planner keeps its plan when they are put in. The engine is told
the three fields of the wanted state whenever it changes. The script evaluators come back when the part is switched off, and for an NPC
whose wanted state is no entry of `state_lib.states`. A mod that changes `movement`, `mental` or `bodystate` of an entry in place while
NPCs are in that state is not seen until their state changes; no script of the full installation does that.
In the test's lives 12.4 of 53.9 evaluator runs per NPC update are answered this way (`tests/equality/run.sh`).

## Evaluators the engine answers by rules

With an engine that has `evaluator_answers` (console variable `ai_evaluator_rules 1`, 0 as delivered) the state manager's other evaluators and the
scheme evaluators tell the engine as rules under which plain conditions their answer is known (`gamma_perf_answers.script`, the tables
`rules` in `gamma_perf_state` and `gamma_perf_evaluators`). The Lua function is called only when the rules say "ask", and always when another
mod's function has taken its place. The equality test runs every evaluator a second time through a Lua version of the rules (`tools/answers.lua`).
A rule set is written beside its function: whoever changes the function changes the rules. `ai_evaluator_rules 2` compares both in the game.

`friendly_fire` leaves the search for a friend in the line to the engine where it has `npc_friend_in_line` (`ff_engine` in the settings).

`xrs_facer` asked `is_enemy` about every enemy in every thought and then answered false because the enemy was not within 2 m. It is not asked
any more when the enemy is further away and asking would leave nothing behind (`gamma_perf_enemy.asking_leaves_nothing`).
`facer_near_only` (off) **changes behaviour**: it is never asked about an enemy 2 m away or more, so `db.storage[id].enemy_id` can be another
enemy than before (read by some logic conditions and by schemes when there is no best enemy). With `ai_evaluator_rules 1` the engine
answers that case without Lua.

## Other versions of a script

Each replacement is a copy of one known version. The add-on compares a fingerprint of the function's byte code first. If another mod
brings another version or wraps the function, that function is left alone and the log says so:

    [gamma_perf] xr_combat_ignore.is_enemy has the unknown fingerprint 123456

So after installing, look for `[gamma_perf]` in the log. Three lines sum it up: `on:` lists the parts with the number of functions that are
really replaced, `left alone:` what a wanted part could not replace, `off:` the parts without any replaced function. For the full
installation the middle one must read `left alone: -`. `tools/start_log.lua` prints the same lines without the game.

Scripts are loaded as the engine loads them: local variables that `configs/unlocalizers` turns into script fields are read live from there, and
the functions the companions mod "Idiots" puts in front of others are replaced together with those. See `docs/inventory.md`.

To accept a new version, compare its source with the known one, then add it to `tools/make_known.sh`.

## The settings page in MCM

`gamedata/scripts/gamma_perf_mcm.script` adds the page "RSG Engine" to MCM (Mod Configuration Menu) when the engine has `rsg_setting()`
(RSG Engine V1.8.1). First the two buttons, "Best settings" (`rsg_settings best`: every setting of the engine back to the default it chose
for this PC) and "Old way" (`rsg_settings old`), then the engine's switches in groups, each with one line that says what it brought in
our measurements, or why it is in the engine where no gain was measured. The page keeps no values of its own: a switch is read from the
console when its group is shown and written to the console on "Apply", and user.ltx is saved. Nothing goes into MCM's own file, so MCM's
"Default" button does nothing here. A switch the engine does not have is not shown; an older engine gets one line of text; without MCM
nobody calls the script. The texts are in `gamedata/configs/text/eng/ui_st_gamma_perf_mcm.xml`. `tests/mcm_page/run.sh` runs the page
against a stand-in for the engine and MCM.

## Tests

`tests/equality/run.sh [frames]` builds the engine's LuaJIT for Linux, loads the original scripts and this add-on, and compares answers
and side effects in random situations with mocked engine objects. Needs the sources under `../game` and `../xray-monolith`. It
takes the files that win in the newest merged installation (`../game/test-*-full`, or `MERGED=<gamedata/scripts>`) and also tests the versions on
GitHub. `npc.lua` holds the per-NPC parts, `filter.lua` (called by it) whole lives of NPCs with an engine that leaves calls out; `GARBAGE=1` prints bytes per question, `COVER=1` the lines that never ran, `BENCH=1` where
the time of is_enemy goes.

`tests/callback_order/run.sh [rounds]` gives two copies of axr_main the same random registrations and sends, one with `callback_lists`:
same listeners in the same order, and a replaced listener never runs itself, also in the first send after a registration.
`tests/save_listeners/run.sh` saves with a listener that kept a removed object (needs an engine tree, `ENGINE_SRC`).

`docs/inventory.md` lists what runs every frame, `docs/engine-wishes.md` what the engine could answer instead.

Engine calls per question in that test (full installation, mocked objects; vector operations count as calls; 300 random frames). They show
how much work is gone, not how much time the game saves:

| | before | with all parts |
|---|---|---|
| is_enemy, ordinary pair in a fight (BENCH=1; no guards, phantoms or companions) | 150 | 14 |
| is_enemy, no guard squads posted, phantoms in half of the frames | 128.1 | 35.0 |
| is_enemy, guard squads posted (up to 4 posts, 3 squads each) | 471.4 | 36.3 |
| get_visible_value | 45.9 | 7.3 |
| rx_ff check, 40 stalkers | 332.4 | 76.0 |
| npc_on_update, two listeners | 18.1 | 13.2 |
| object_class questions | 4.5 | 1.2 |
| state manager, one NPC update | 315.6 | 139.8 |
| wounded evaluator | 53.4 | 19.2 |
| heard sound | 21.3 | 5.1 |

Calls from the engine into the binders that `filter.lua` counts with an engine that has the two methods (24 stalkers, 5 mutants, field of
100 x 100 m, invented mix of sounds; `run.sh 300`; the share in a real fight differs):

| | before | with all parts |
|---|---|---|
| fight, nobody waits for sounds: heard sounds | 51,795 | 1,104 |
| the same: hit callbacks, all with amount 0 | 23,010 | 0 |
| random lives, where many sections wait for sounds and unknown listeners come and go: heard sounds | 33,254 | 20,657 |

In the second and third line one frame in five has settings the add-on does not know, where the original answers.

The folders `tests` and `tools` named above are for development only and are not part of the package.
