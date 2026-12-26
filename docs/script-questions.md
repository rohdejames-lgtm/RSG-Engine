# Script questions answered without the game's script

A "question" is a script call that only answers and changes nothing (or, like the enemy callback, writes one known
field). This page says, for each question that costs something on the game thread, what it reads, how an answer
outside the game's Lua state would get that, how a script changed by a mod is noticed, what happens with old data,
and whether it is built. Costs are script time on the game thread per frame from the profiles of V1.3.3 with 160 NPCs:
night (game thread 10.5 ms, 3.9 ms of it in scripts) / day (5.5 ms, 2.05 ms in scripts).

The rule that decided: an answer worked out elsewhere needs everything the script reads. Engine data can be read at the
moment of the question; tables of the game's scripts cannot, they have to be handed over by the game thread, once per
frame and NPC. That hand-over costs about 1.3 microseconds per NPC and frame for 13 values (measured: the look of
the enemy zones, 0.21 ms at night). One asked evaluator costs about 1 microsecond, and an NPC asks only when it
thinks, every 9 to 27 frames. So a question pays only when what it reads from scripts rarely changes and can be told
as a few numbers. Sight (`ai_visible_native`), the enemy zones and the friend in the line of fire went that way
before; `lua_workers` (answers up to 200 ms old) and `ai_evaluator_rules` (85 % answered, 3.15 against 3.16 ms)
showed the other outcome.

## Built: enemy, between the two distances (`ai_enemy_between`)

- **Cost before:** 0.22 / 0.07 ms for the enemy callback's script. In the fights counted earlier 64 to 95 % of the
  questions that still reached the script were of this kind (190 to 440 a second).
- **Reads:** the distance, both heights, who sees whom (engine, at the moment of the question); memory distance,
  height limit, range, least range of the pair (the mod's settings, by community, story id, level); what the hour and
  the rain leave of the range.
- **Hand-over:** the four numbers and a slot go to the engine with the pair's claim (`npc:enemy_answer_between`),
  once per answer of the script, not per frame. The two factors of each slot are told once per frame in the look
  the zones already have (`enemy_answers_weather`); GAMMA has three slots at most.
- **Threads:** the game thread, and the threads that judge sounds (`mt_hearing 2`) while no rule needs to know who
  sees whom; that is asked on the game thread only.
- **A changed script:** nothing new to watch. Rules are told only by the add-on's own `is_enemy`, which is in place
  only while the mod's function, its settings, its night and rain functions, the enemy callback and every listener
  are versions the add-on knows. Anything else: no claim, the callback is asked.
- **Old data:** the pair's numbers end with its claim (the three change numbers of the zones). Factors are used only
  in the frame they were told in; without them the callback is asked. Distance, heights and sight are never stored.
- **Compare:** `ai_enemy_between 2`, the callback answers, the engine's answer is held against it; the count goes to
  the log every 600 frames and, with `ai_counters 1`, into the line `enemy zones:`.
- **Expected:** up to 0.2 / 0.05 ms. Not measured in the game.
- **Tests:** `tests/hearing_mt/zones_test.cpp` (the engine's own functions); in the add-on `tests/equality/zones.lua`.

## Not built

| Question | Cost night / day | Why not |
|---|---|---|
| Enemy, the rest of the callback's questions (companions, the player, mutants, NPCs with combat_ignore lines, a pair after a change) | 0.02 to 0.08 / under 0.03 | reads condition lists that may call any function, and six listeners of other mods; a copy cannot know what they read |
| Enemy asked by a script itself (xrs_facer's evaluator and others, about 400 a second) | 0.11 / 0.06 | does not come through the engine. A script function that returns the engine's zone answer would serve it; not built, the next candidate (calculated up to 0.1 / 0.05) |
| The look of the enemy zones | 0.21 / 0.07 | it is the hand-over itself: it reads script tables |
| Friend in the line of fire (`npc_friend_in_line`) | 0.12 / 0.07 | already one engine call. Asking ahead on other threads needs the scripts' list of online NPCs at the moment of the question, nobody knows which NPC will ask in a frame, and the two bones, the player's test and the call stay. Calculated 0.02 to 0.05 |
| Scheme evaluators (about 25: danger, corpses, items, panic, facer ...) | 0.03 to 0.07 each, all evaluators 2.2 / 1.1 with the engine's part | each reads its NPC's script tables; the larger ones also write (meet 0.15, wounded 0.10, script combat 0.07); see the rule above |
| State manager evaluators | inside 0.77 / 0.43 of its update | asked in the middle of state_mgr's update, between actions that change what they read; 17 are the engine's already |
| Sight | - | the engine's already (`ai_visible_native`), script lanes behind it |

All questions that only answer, added up, are about 0.8 ms at night and 0.4 ms by day. The larger part of the game
thread's script time is not questions: the NPC update of xr_motivator (1.65 / 0.88) with the state manager and the
callbacks of other mods.
