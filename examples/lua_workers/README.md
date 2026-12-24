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
