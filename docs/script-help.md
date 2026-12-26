# Answers from the engine for scripts that run per NPC

All optional: a script asks `rawget(_G, name)` or tests the method and keeps its own way in an older engine. With nobody
calling them nothing changes. Code: `src/xrGame/script_help_export.cpp`. Tests: `tests/script_help/run.sh`, `bench.sh`.

## Sounds the scripts would throw away

    npc:set_script_sound_filter(kinds, max_distance)
    npc:set_script_sound_filter()                      -- no filter, as for a new object

`kinds`: 1 WPN_hit, 2 MST_attack, 4 MST_damage, worked out in the order of `xr_hear.get_sound_type`. A stored sound of
another kind, or not closer than `max_distance` to the object, is not given to the sound callback. Both are tested when the
callback would run, so lifting the filter also counts for sounds that are already stored. The engine's own hearing and
memory do not change. The filter is gone after net_destroy; one set in the binder's net_spawn stays.

    npc:skip_fight_sounds(true)

In addition, while such a filter is set: no sound callback at all as long as `npc:best_enemy()` is something, asked
when the callback would run. For callbacks that return in that case, as `xr_danger`'s does. In a fight of 200 NPCs the
sound callbacks made about a quarter of the script garbage (docs/lua-garbage.md). Gone after net_destroy.

## Hits of nothing

    npc:skip_zero_hits(true)

Every shot heard from another team is remembered as a hit of 0 and given to the hit callback. With this set, hits of 0 or
less are not given to it; the engine's own memory of them does not change. Only for a callback that returns at once for
`amount <= 0`, as `motivator_binder.hit_callback` and `generic_object_binder.hit_callback` do. Gone after net_destroy.

## Evaluators without Lua

    planner:add_evaluator(id, property_evaluator_npc(kind, value [, negate]))

| kind | true when |
|---|---|
| `movement`, `mental`, `body` | `target_movement_type()`, `target_mental_state()`, `target_body_state()` is `value` |
| `want_movement`, `want_mental`, `want_body` | the goal's part is `value` |
| `movement_reached` | the goal has no movement, or it is `target_movement_type()` and not `is_body_turning()` |
| `mental_reached`, `body_reached` | the goal has no such part, or it is the target state |

`value` is not used by the last two rows (give 0). An unknown kind gives nil. `add_evaluator` takes the evaluator over, as
one made by a script class. It replaces a script's evaluator only if no mod has changed that class.

    planner:replace_evaluator(id, evaluator)

As `add_evaluator` for an id that has an evaluator already, but the planner keeps its plan and what it knows of the world
(`remove_evaluator` and `add_evaluator` make it search again, which asks the evaluators in another order). Only for an
evaluator that answers what the old one would. Without an old one it is `add_evaluator`.

    npc:set_state_goal(movement, mental, body)         -- numbers, or nil for "no demand"

The goal is `state_lib.states[target_state]` with its `movement`, `mental` and `bodystate`. It is a copy: it has to be set
after `target_state` changes and once after the state manager is made. An evaluator that needs a goal and finds none
writes an error to the log and answers false.

## Answers without a call

    number = evaluator_answers(name, rules, class, g, db)     -- once per class
    evaluator_answer_by(evaluator, number, k)                 -- once per evaluator, true if it was taken

Switched by the console variable `ai_evaluator_rules`: 0 off (default), 1 on, 2 the script is asked, too, its answer counts and
differences go to the log (the first five per rule set). With `ai_counters 1` the report has a line per rule set: answered and asked per frame.

For evaluators written in Lua whose answer often follows from plain fields. `rules` is a list of rows
`{ answer, "condition", ... }`; the first row whose conditions all hold gives the answer, else `rules.otherwise`. An answer
is true, false or `"ask"` (also the default of `otherwise`): then the script is called as before.

| condition | |
|---|---|
| `x`, `not x` | as in Lua |
| `x == y`, `x ~= y`, `x < y`, `x >= y` | the last two for numbers only, else "ask" |
| `empty x` | `next(x) == nil` |
| `touches_not x` | no object in the NPC's touch list has a visual that is a key of table `x` with a true value |

`x`, `y`: `nil`, `true`, `false`, a number, `'text'`; `k.a.b` a field of the table `k` given with the evaluator; `S.a` a field of
`db.storage[k.id]`; `g.a` a field of the table `g`; `g.a[@fact]` with a fact's number as key; `@fact`:

`alive`, `danger`, `critically_wounded`, `smart_cover`, `turning`, `companion` (npcx_is_companion), `strapped`, `unstrapped`: true or false.
`enemy`, `item` (active), `weapon` (best): the id or nil; `item_class`, `weapon_class`, `item_state`, `item_strapping`, `weapon_strapping`,
`enemy_alive`, `enemy_seen`, `enemy_distance_sqr`: nil without one. `enemy_wounded`: false for anybody but a stalker. `community`: text.
`action`: current action of motivation_action_manager, nil while it is not initialized. `time`: time_global().

Same answers as the script's, by construction where the rules are right: fields are read raw, and whatever Lua would do through a metatable, an
`__eq` or an error is "ask". The rules belong to the function `class.evaluate` is while `evaluator_answers` runs; as soon as the class has another
one (a mod, a part of the add-on switched off) that function is called. A rule may answer only where the function changes nothing, and
`strapped`/`unstrapped` bring the weapon's strap mode up to date as the script calls do, so they are to be asked where the
function asks them. The engine does not check either. NPCs that are no CAI_Stalker are always left to the script. `k` is held weakly.
Main thread only, as the evaluators. Code: `script_answer_rules.h`, `evaluator_answers.cpp`; tests: `tests/answer_rules/run.sh [bench]`.

## The visible value

    visible_value_rules{ script=, name=, replacement=, original=, db=, frame=, class=, divisor=, night_factor= }   -- true if taken
    visible_value_rules()                                                                                        -- none

Switched by the console variable `ai_visible_native`: 0 off (default), 1 on, 2 the script is asked, too, and decides; differences go to
the log. With `ai_counters 1` the report says how many values a frame came from the engine and from the script.

For `visual_memory_manager.get_visible_value` of Stealth Overhaul / G.A.M.M.A., asked for every NPC and every object in its view. The engine
works out the same formula while `script[name]` is `original` or `replacement`; with any other function there it calls that one.

- `original`: read and written through its local variables `vision_memory`, `marked`, `actor_marked`, `pewpewmult`, `get_camo_k`,
  `jacketmult`, `is_r1`, at the moment of the question, as the script does. All seven have to be there. Also read: `db.storage[id].active_scheme`.
- `frame()`: called before the first answer of a frame (time_global() has changed). Returns 14 numbers in the order of `frame_values` in
  `visible_rules_core.h`, or nothing: the script answers in this frame.
- `class(clsid)`: 1 stalker or player, 2 monster, 0 neither. Asked once per class id.
- `divisor`, `night_factor`: the numbers in which the known versions of the function differ.

An error in `frame` or `class` is logged and ends the rules until the scripts are loaded again. Values differ from the script's in the last bits
of a double at most, because x^1.6 comes from another library. With 2 there is one more reason: drawing renews the target's brightness on another
thread (`CROS_impl::update`), now and then just between the engine's question and the script's. The report counts these apart (the engine
comes to the script's number with the new brightness); what it calls different is not explained by that. Main thread only: `actor_marked` passes from one question to the next, so the order of the questions
counts. Code: `visible_rules_core.h`, `visible_rules.cpp`; tests: `tests/visible_compare/run.sh`, `tests/equality/visible.sh` of the add-on.

## A friend in the line of fire

    npc_friend_in_line(npc, enemy, actor, ids, storage, close, strictly, slack)

The loop of `check_all_in_los` (rx_ff) in one call: the id of the first of `actor` and the NPCs in the list `ids` who is alive, whose relation is below 2, whom
`npc` sees and whose spine is closer than `close` metres to `npc`'s hand (with `strictly` false also exactly `close`) or
on the line to `enemy`; -1 for nobody. Only ids with `storage[id].object` count. -2: the script has to look itself (a bone is missing, an id is no stalker).
`slack`: as the add-on's `ff_slack`; who is further off by the object's position is not looked at. No switch: nobody calls it but the script.

## Where a HUD marker is

    game.hud_marker_point(id, bone, adjust, pos, ui)

One call for what `utils_catspaw_hudmarks` asks for each marker: the object, its bone (`""`: the center), plus `adjust`, `world2ui`. Writes the place to `pos` and the
screen position to `ui`. 0: no such object, nothing written. 1: not on the screen, only `pos` written. 2: both. 3: the model does not have the bone, nothing
written, the script looks itself. No switch: nobody calls it but the script. Code: `level_script.cpp`.

    game.hud_marker_sleep(dialog, id, bone, adjust, updates)

For a marker that has just found itself off the screen and hidden: the engine leaves out the next `updates` calls of the dialog's `Update`, as
long as `hud_marker_point(id, bone, adjust)` says 0 or 1; it asks that in every frame, so the marker is back in the frame in which
its place comes onto the screen. `updates` 0 ends it. Code: `UIScriptWnd.cpp`, `UIDialogHolder.cpp`.

    game.hud_marker_sleep_far(dialog, id, bone, adjust, updates, nearest, farthest)

For a marker that is on the screen but shows nothing beyond a distance: the same as long as its place stays on the screen (`hud_marker_point` 2), more than
`nearest` and at most `farthest` metres from the player, and the object exists on both sides (`level.object_by_id`, `alife_object`) and has no `parent()`.
The first frame in which one of these is no longer so calls `Update`. Test: `tests/hud_marker`.

## Single calls

- `npc_script_flags(npc)`: 1 `alive()`, 2 `best_enemy()`, 4 `best_danger()`, 8 `critically_wounded()`, 16 `in_smart_cover()`,
  32 `is_talking()`, 64 `has_info("npcx_is_companion")`. nil raises an error. For objects that are no stalkers the calls
  themselves are made, with their messages; `in_smart_cover()` says true there, as always.
- `npc:best_enemy_id()`, `npc:active_item_id()`: 65535 for none.
- `npc:distance_to_sqr(other)`: `npc:position():distance_to_sqr(other:position())`.
- `npc:distance_to(other)`: `npc:position():distance_to(other:position())`, without the two vectors.
- `level.frame()`: `device().frame`.

## Enemy answers by distance

For scripts whose enemy callback (`npc:set_enemy_callback`) answers by rules the script can state in advance.
Engine side and reasons: `docs/hearing.md`.

| call | what it does |
|---|---|
| `enemy_answer_note(npc, table)` | the table whose field `enemy_id` this NPC's callback writes: the enemy's id with "true" when `npc:relation(enemy)` is enemy, nil with "false". Must be a table without metatable. Anything else than a table: none. Forgotten with every `set_enemy_callback`. |
| `npc:enemy_answer_holds(enemy, true_upto, false_beyond)` | only while the callback runs for this NPC about this enemy, and only with a noted table: from now on the engine answers true while both live and their distance is at most `true_upto`, false beyond `false_beyond`, and asks in between. Returns whether it was taken. A callback that returns without saying this again ends the zone. |
| `npc:enemy_answer_between(enemy, memory, height, range, least, slot)` | right after an `enemy_answer_holds` that returned true, in the same answer: the rules that are left between the two distances, as numbers (a number below 0: no such rule). False beyond `memory` unless the enemy sees the NPC; false beyond 0.999 of `height` when the two are more than `height` apart in height and neither sees the other; false beyond `range` and, with `least`, only beyond `least` and then also beyond `range * night * rain` of the slot; true otherwise, with the same write as in the zones. Used with `ai_enemy_between 1`; false when not taken. Ends with the claim |
| `enemy_answers_weather(slot, night, rain)` | in the function given to `enemy_answers_frame`: the two factors of this frame for the pairs that named `slot` (0 to 15). Factors of another frame are not used; the script is asked then |
| `obj:enemy_answers_changed()` | every zone with this object, as NPC or as enemy, ends |
| `enemy_answers_changed()` | all zones end |
| `enemy_answers_frame(f)` / `enemy_answers_frame()` | `f()` is called once per frame before the first answer from a zone, for the script to look for changes; none |
| `enemy_answers_quiet(bool)` | true: from now on the enemy callback of an NPC with a noted table changes nothing that the answer or the hearing of *another* NPC depends on, unless it calls `enemy_answers_quiet(false)` before it returns. Only `mt_hearing 2` uses it, to keep what it has judged beforehand. Wrong promises give answers one frame old. False after every `enemy_answers_frame` and script reload. |
| `enemy_answers_facts(ids, count, facts)` | for `ids[i]`, from `facts[i*5-4]` on: is `alife():object(id)` there; its `group_id` or false; is that object there; `alife():has_info(id, "npcx_is_companion")`; `character_community()` of the online object or false. False, nothing written, without a simulator. Second result: true if the script may stop looking at the dead (console variable `ai_answers_leave_dead`). For a script's look at many NPCs per frame. |
| `enemy_answers_given()`, `enemy_answers_asked()` | answers from zones and calls of callbacks since the start |
| `enemy_answers_counting()` | true with `ai_counters 1`: a script may count for the log why it claimed nothing |

The distance is that of `enemy:position():distance_to(npc:position())`. Zones end by themselves when one of the two
goes offline, on script reload, level change and load.

