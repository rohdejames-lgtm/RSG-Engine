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
| `mt_hearing` 0/1 | who hears the sounds of a frame is worked out for all sounds at once on the workers (`hearing_batch.h`). The game thread waits and works along. Same events in the same order. Only with `snd_mt_update 1`. |
| `g_heard_enemy_answer_ms` 0..3000 | a noise may be judged with an answer of the script's `is_enemy` up to this old. **Not the same behaviour**: an NPC may take a noise for that of an enemy, or not, by an older answer. Never for the actor; death and relation are always tested now, a hit forgets the answer, and sight and the choice of an enemy ask as often as before. |
