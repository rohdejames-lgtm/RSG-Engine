# Script worker examples

Add-ons for an engine built with script workers (`lua_workers`). Each folder is
one add-on: copy its `gamedata` over the game's, or install it as a mod.
Nothing here is loaded by default, and with `lua_workers 0` (the default) the
add-ons call the original functions and change nothing.

| Folder | For | What it does |
|---|---|---|
| `anomaly_enemy_range` | unmodified Anomaly 1.5.x | the distance rules of `xr_combat_ignore.is_enemy` answered by a worker |
| `gamma_stealth` | G.A.M.M.A. | the same for Stealth Overhaul's `is_enemy`, and `visual_memory_manager.script` with its per-frame facts worked out once per frame |

Use one of the two, not both: they answer the same kind (`enemy_range`).

`anomaly_enemy_range` is for the `xr_combat_ignore.script` packed in Anomaly
1.5.x, `gamma_stealth` for the one of 45- Stealth Overhaul. If either finds the
version made for the modded exes (it has `on_update_enemy_id`; G.A.M.M.A. brings
it in `modpack_patches`) it switches itself off and says so in the log.

`gamma_stealth/.../visual_memory_manager.script` replaces a file that three
G.A.M.M.A. mods bring. Set `VARIANT` at its top to the one that wins:

| `VARIANT` | Mod | When it wins |
|---|---|---|
| `atmospherics` (preset) | 290- Atmospherics Shaders Weathers and Reshade Latest | switched on, as in the profile G.A.M.M.A. installs |
| `crash_fix` | G.A.M.M.A. Stealth Crash Fix | Atmospherics is switched off |
| `stealth_overhaul` | 45- Stealth Overhaul | neither of the two is switched on |

With the wrong variant NPCs see better or worse than your mods want.

## The two halves of an add-on

`gamedata/scripts_worker/*.lua` is loaded by the engine into every worker
state, not by the game's script system. It returns a table:

```lua
return {
  kind = "enemy_range",   -- the name scripts ask for
  version = 1,
  stateful = false,       -- true: judge gets a table "mem" that it may keep (one per shard)
  pairs = "enemy",        -- which pairs: "enemy" (remembered enemies) or "vision"
  max_age_ms = 200,       -- how long an answer may be used
  judge = function(o, t, pair, mem, frame) ... end,  -- true, false, a number, or nil for "cannot tell"
  forget = function(mem, id) end,                    -- stateful only: an object left
}
```

`o`, `t` are read-only `npc_row`, `pair` a `pair_row`, `frame` the
`npc_frame_head` (`src/xrGame/npc_frame.h`). A worker sees no game objects, no
`db.storage`, no `level.*`; it has `math`, `string`, `table`, `bit`, `ffi`.
What only scripts know reaches it as numbers: `row.script[0..15]` per object
and `frame.script[0..15]` per frame.

`gamedata/scripts/*.script` runs on the game's state as always:

```lua
lua_workers.publish(npc, slot, number)        -- a fact about one object
lua_workers.publish_frame(slot, number)       -- a fact about the frame: once per frame, not once per pair
local ok, value, age_ms = lua_workers.answer(kind, npc, target)   -- ok false: do what the original did
lua_workers.loaded(kind)                      -- workers are on and the kind is in use
lua_workers.comparing()                       -- ai_compare 1: decide the old way and report
lua_workers.compare(kind, npc, target, old)   -- writes differences to logs/ai_compare_*.csv
lua_workers.engine_route(npc, true)           -- kind "enemy" may stand in for this NPC's enemy callback
lua_workers.finish("enemy", fn [, pure])      -- fn(npc, target, verdict) on the game's state after such an answer
```

## How old the facts are

* Positions: an answer is used for up to `max_age_ms` (200 ms), and the enemy
  manager keeps a verdict for about 200 ms on top, as it does without workers.
* Which pairs there are, `pair.relation` and `pair.memory_time`: collected again
  every quarter of `max_age_ms` (50 ms at 200 ms). Until then a pair an NPC has
  just got is answered by the game's script. Positions in the rows and
  `pair.dist` are of the frame itself.
* Weather, hour, surge, level: published once a frame, so one frame older.
* Facts about an object (faction, zombied or monster, story id of it or its
  squad): published when it spawns and again when it is asked about and the
  last time is more than 5 s ago (`REFRESH_MS`). An NPC that changes its faction
  or gets a story id is judged by the old one for up to 5 s, plus the age of
  the answer. Lower `REFRESH_MS`, or call `lua_workers.publish` where the change
  is made, if a mod needs it sooner.

## What must stay on the game's state

Anything that calls into other mods or changes the game: `SendScriptCallback`,
writes to `db.storage`, `save_var`, relations. In `is_enemy` that is almost
everything except the distance rules, which is why only those are a worker
function here. The surge test in `is_enemy` reads `xr_conditions.surge_started`
without calling it, so it is always true; the copies keep that.

## Checking an add-on

`ai_compare 1` with `lua_workers 1`: the scripts decide the old way and every
worker answer is compared with it. Differences at distances near a rule's
limit are expected (the worker's positions are up to `max_age_ms` old);
differences elsewhere mean the worker function is not the same function.
`lua_workers_dump` prints questions, misses, errors and memory.
