# What a shot costs everyone who hears it

Tests: `tests/hearing/run.sh` (`time` prints what the lookups take).

Always on, same answers as before:

- `relation_cache.h`: the part of a relation that is in the relation registry (personal goodwill, goodwill of the
  community), remembered per pair until something writes to the registry. **Whoever adds a writer has to call
  `relation_cache::changed()` after the write**; the list of writers is at the top of `relation_registry.cpp`. Rank,
  reputation and the table between communities are read each time. Exact for ids of up to 24 bits: an entry does not hold
  the lower half of the first id, its place in the table tells it.
- `first_callbacks.h`: `CGameObject::callback` goes straight to the entries up to `eSound`.
- `find_remembered.h`: the entry of a hit or sound memory is found by its pointer; ids only if there is none.

Console variables, off by default:

| variable | |
|---|---|
| `mt_hearing` 0/1/2/3 | 2: see "Judged beforehand" below. 3: see "Sounds nobody needs". 1 = hearing is a phase on several cores, 2 to 8 by the processor (1 on a single core, never more than `-max-threads`; `CPU::ParallelThreads`). 0 = the old path on the game thread. Same events, same order, same results for every number of threads. The first part needs `snd_mt_update 1`, the second does not. |
| `g_heard_enemy_answer_ms` 0..3000 | a noise may be judged with an answer of the script's `is_enemy` up to this old. **Not the same behaviour**: an NPC may take a noise for that of an enemy, or not, by an older answer. Never for the actor; death and relation are always tested now, a hit forgets the answer, and sight and the choice of an enemy ask as often as before. |

## The phase on several cores (`mt_hearing 1`)

1. **Who hears what** (`hearing_batch.h`): boxes, distance, occlusion rays for all sounds of the frame at once.
2. **What each listener can know without changing anything** (`hearing_judge.h`, `Feel::Sound::feel_sound_facts`): the
   casts of the source and, for a stalker, the relation to it with everything the relation was worked out from
   (rank, reputation, community of both, the table of communities, the number of changes of personal relations).
   Runs of 64 events, each run one job, a pair that occurs twice in a run is worked out once: so the facts do not
   depend on the number of threads.
3. **Applying** on the game thread in the old order (`feel_sound_judged`, `CSoundMemoryManager::heard`): threshold,
   memories, script callbacks. A fact is used only while what it was worked out from is still so
   (`heard_relation`); a script that changed a rank in between gets the relation worked out anew. The relation is
   worked out once per sound where the old path did so up to three times.

What stays on the game thread and why: the threshold of a listener and its sound and hit memories are changed by every
sound in order, and Lua runs in between (enemy callback, hit callback, sound callback).

Tests: `tests/hearing` (events, order, 1 to 8 threads, thread sanitizer), `tests/hearing_mt` (the functions of
`sound_memory_manager.cpp`, `hit_memory_manager.cpp`, `enemy_manager.cpp` as they are, old path against facts and
applying, in a world where scripts change ranks, communities, relations, teams and lives in the middle of a frame).

## Judged beforehand (`mt_hearing 2`)

With 1 the game thread still decides about every sound. With 2 each listener decides about all its sounds of the frame
in the parallel phase, one listener per job, in the order they will be given out (`hearing_listeners`,
`CSoundMemoryManager::judge`, `decide`). Deciding writes nothing but the sound's facts: threshold, relation, the
remembered answer to "is this my enemy" or a zone's, where the source is. The game thread then goes through the sounds
in the old order and stores what was decided (`commit`). Memories are shared by a group, so the order must stay the old
one. What a listener will remember from an earlier sound of the same source is carried on inside the frame.

A decision is used only while it cannot be out of date:

- no script has run since that may have changed something (`hearing_state::turn`). Whoever adds a call into Lua, or a
  write that others' decisions read, on the way of `feel_sound_judged` has to do `++hearing_scripts::ran()`;
- the listener is in the state the decision started from (`facts.order`, `m_run.next`).

Otherwise the same function decides again on the game thread. What needs a script (an enemy answer nobody remembers,
hit callback, a loud sound of a living enemy out of sight, mutants as enemies) goes the way of `mt_hearing 1`
(`heard_in_full`). The threshold after such a sound is known all the same, so the listener's later sounds are decided
too; only those of the same source that need the enemy answer wait (`heard_waits`).

A loud sound of an enemy that is dead or in sight calls nothing and is decided beforehand. "In sight" is looked at again
when it is stored: the visual memory belongs to the group, and another member may have pushed the enemy out.

Voices (`CStalkerSoundData`): what a listener learns from the shout of another stalker is worked out beforehand by
`voice_effect`, with the conditions `CStalkerSoundDataVisitor::visit` itself uses. Mostly it is nothing, as a listener with
an enemy does not listen. Otherwise the voice is taken on the game thread at its place. It calls no script and writes only
the listener's dangers and the group's visual memory, so no judgement of others gets out of date.

The enemy callback itself would make everything out of date each time. An answer with a claim (zones, below) does not,
and neither does one while the script has said `enemy_answers_quiet(true)`: "a callback with a noted table changes
nothing others depend on". The add-on says so once per frame, and takes it back for the rest of the frame before it runs
a condition list, ends a safe zone, or when the answer about the player changes who fights the player.

**Difference to 1**: the once-per-frame look of the zones is taken before the first sound, not before the first answer
of a zone. A change a script makes while sounds are given out, without telling the engine, counts one frame later.

`ai_counters 1`, every 10 s: `hearing: ... judged beforehand N, judged again N, in full N`. Most should be beforehand.
The second line says how many were below the threshold ("too quiet"), how many voices told something, how many were judged
again although no script had run since, the reasons for "in full" (their sum is "in full"), and what made judgements out
of date (their sum is "out of date").

## Beside the start of the frame (`mt_hearing_ahead 1`, off)

Step 1 of `mt_hearing 1` (who hears what, with its rays) cost the game thread 1.31 ms a frame (M, d-1/2/3-hear2), most of it on that thread
alone: random points, events, references. It needs nothing the start of the frame makes, except where everybody is. So
`CLevel::OnFrame`, before anything moves, takes over what the sound task has found and notes the sounds and the places of the listeners around them
(`hearing_ahead.h`), and a task works beside the start on nothing but these notes and the occlusion model. The game thread makes
the events of it, in the old order. If no worker was free it does the work itself; if the sound task was not done yet, everything is as without the switch.

At 160 NPCs the sound task was hardly ever done that early: it starts at the end of a frame and works through the first 2 ms
of the next one, `CLevel::OnFrame` begins at 1.4 ms (M, q-1-all, s160-*-on), so with the switch the game thread still did
the work in 95 to 98 % of the frames that had any. The start therefore asks again after the objects have moved (3.0 to 3.5 ms)
and at its end (`OnAfterFrameMove`), 1.3 to 2 ms before the game thread begins.
The main thread gets the taking over (about 0.05 ms, E) that the game thread had. Needs `mt_hearing` 1 or more and `snd_mt_update 1`.

**Different**: distance, and the ray, go from where the listener (and a sound that moves along) was at the end of the last
frame, not after this frame's movement: some centimetres. Taken over by one of the later questions, they go from where it is
after the movement, as without the switch. The rays' random points come from a row of their own. An NPC that
appears in this very frame does not hear the last frame's sounds. Stopped sounds and listeners that are gone are dropped as before.
The collector of `lua_gc_pace 2` works on another core while the game thread is in the loops of `mt_hearing`; with one loop less it has less time there.

What must stay after the start: judging and giving out. They read relations, memories, enemies, health and what scripts
have changed, all of which the start writes (hits, player's scripts).

Test: `tests/hearing` (`ahead`): the old code before everything moves, less what is gone afterwards, against the task, 1 to 8 threads, thread sanitizer.

## Sounds nobody needs (`mt_hearing 3`)

Most sounds arrive below `sound_threshold` and only lower the listener's threshold, which is at its lowest already. With 3
such a pair of sound and listener is left out before its occlusion ray (`Feel::Sound::feel_sound_misses`,
`CSoundMemoryManager::misses`): no ray, no event, no judging, no storing for the sound callback. A sound is left out only
if it has no voice data, would stay below the threshold even with nothing between, no sound of the frame can raise the
threshold so far that this one would matter for lowering it, and the listener's sound callback is not set or its filter
(`set_script_sound_filter`, `skip_fight_sounds`) drops the kind. The random point of its ray is still drawn, so all other
rays stay the same. Only stalkers leave sounds out, not mutants or the player.

**Difference to 2**: the filter is asked when the sound arrives, not when the callback would run. An NPC that loses its
enemy, or gets another filter, between the two does not get those quiet sounds in its callback. Without `snd_mt_update 1`
nothing is left out.

A second one, for scripts only: a quiet sound sets the listener's threshold back to its lowest value, one that is left out
does not. After a loud sound `get_sound_threshold()` can therefore stay higher until the next sound that is kept. No sound
is judged differently for it, because 3 leaves out nothing while `self_sound_factor` times the loudest possible threshold is
above the lowest one. No script of G.A.M.M.A. asks for the threshold.

How many (M, `ai_counters 1`, "too quiet"): 11 to 18 % of the sounds given to NPCs in a fight, 98 to 100 % before it. The
sounds of a fight are loud; most of them are not stored for other reasons, which 3 does not look at.

## The enemy question without the script (`enemy_answer_zones.h`)

The enemy callback of the scripts is the largest single part of a heard shot. Whether its answer may be reused is known
to the script only, so the script says it: after an answer about an enemy it may tell the engine "up to this distance
I will say enemy, beyond that one no enemy, and all I do besides is write the enemy's id (or nil) to this table".
The engine then answers by itself, with the same write, until the script says that something changed: for everybody
or for one object. Between the two distances, and after any change, the callback is asked as before. Once per frame,
before the first such answer, the engine calls a function of the script so that it can look for changes.
With `ai_enemy_between 1` a script may add the rules that are left between the two distances as numbers
(`npc:enemy_answer_between`, and the night and rain factors of each frame with `enemy_answers_weather`): the engine
then answers there too, also on the threads that judge sounds as long as no rule needs to know who sees whom (that is
asked on the game thread only). 2: the callback answers and the engine's answer is compared, `docs/script-questions.md`.
Without a script that does this nothing is different. Script functions: `docs/script-help.md`; the script side for
G.A.M.M.A. is the add-on's part `enemy_zones`. `enemy_answers_given()` and `enemy_answers_asked()` count both kinds.

`ai_counters 1` writes every 10 s how many questions a zone answered, why the others went to the script, and the claims
made, refused and dropped (`enemy zones:`); the add-on adds by which of its conditions it claimed nothing
(`[gamma_perf] zones:`). "listener x.script:91" there means: a script the add-on does not stand in for listens to
`on_enemy_eval`, so nobody has zones.
