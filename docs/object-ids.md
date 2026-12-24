# Ids beyond 65535: objects, spawn templates, travel points

For large maps. Object ids, spawn ids and game graph vertices (travel points) were 16 bits wide everywhere. They now go up to 1,048,575 (20 bits, 16 times as many). Nothing changes in packets, saves and files until a map really has more than 16 bits can count.

Numbers are marked: (m) measured, (r) read from the code, (e) estimated.

## 1. The limits

| What | Stock maximum | Now | What counts | At the limit | Kept in |
|---|---|---|---|---|---|
| Object ids | 65,535 (r) | 1,048,574 (m, generator test) | every object of the whole game, online and offline: all spawn templates that were created, NPCs, monsters, every item in every box and backpack, items spawned in play | message, then `R_ASSERT` "Not enough IDs": crash (r) | save chunk `OBJECT_CHUNK_DATA`, spawn packets, events |
| Spawn ids | 65,535 (r) | 1,048,575 | records in chunk 1 of all.spawn, plus those of `spawn_overlays` | overlays: "no free spawn ids left", record skipped; the file itself cannot hold more (r) | all.spawn chunk 1, save |
| Travel points (game graph vertices) | 65,535 (r) | 1,048,575 | all levels together | overlays refuse the level with a message; the file cannot hold more (r) | all.spawn chunk 4, cross tables, objects (`m_tGraphID`) |
| Walk table (cross tables) | 2 GB, not 4 (r) | 2 GB for all.spawn; per level with `level.gct` also 2 GB | 6 bytes per AI node of all levels together (8 in version 14) | the stream position is a signed 32 bit number: reads go wrong, no message (r) | all.spawn chunk 4 |
| AI nodes per level | 67,108,863 with level.ai version 13; a travel point could only name the first 16,777,215 (24 bits) (r) | 67,108,863 | nodes of one level | the bit field cuts the number, no message (r) | level.ai |
| Edges per travel point | 255 (r) | same | | overlays refuse the edge | graph |
| Death points per travel point | 255 (r) | same | | the count is one byte | graph |
| Levels | 254 (r) | same | | "no level id is left" (overlays) | graph header, u8 |
| Story ids, spawn story ids | 4,294,967,294 (r) | same | | | u32 everywhere |
| One spawn or save record | 16 KB (r) | same | one object's packet | `R_ASSERT` "NET_Packet overflow" | packet |
| Shader bus buffer rows | 65,536 (r) | same | a script buffer with a row per object id | "a buffer outside 1 to 65536 rows" | memory |

"Object slots" are the object ids. The map tool's figure "four regions use 47%" is then about 30,800 objects.

### What the stock game uses

Measured on the all.spawn of Anomaly (97,368,972 bytes) with `tests/object_ids/spawn_count.py` (m):

- 18,652 spawn templates, highest id 18,651: 28.5% of 65,535. Each is an object in a new game. What scripts add in play (NPCs, their items, box contents) comes on top and is not in the file; with a running game the log line below tells it.
- 5,345 travel points (8.2%), 13,444 edges, 764,226 death points, 34 levels.
- 11,764,053 AI nodes, so cross tables of 70.6 MB. Largest levels: zaton 1,851,251, jupiter 1,486,320, darkscape 1,049,091.

### How the map side can check its number

Count the records in chunk 1, sub-chunk 1 of the map's all.spawn (or run `python3 tests/object_ids/spawn_count.py all.spawn`): that is the templates. The game needs these plus everything created in play. The log now has a line after a new game and after each load:

    * 23456 game objects, 1025118 object ids left

If the map tool counted something else (only 65,535 as the divisor and the records of its own four regions), that is still this limit.

## 2. The design

| | (a) 32 bits everywhere, new save version | (b) high ids only when the low ones run out | (c) fewer ids |
|---|---|---|---|
| Old saves | need a second way to read every packet | read as they are | read as they are |
| New saves in the stock engine | never | yes, until high ids are used | yes |
| Scripts that parse packets (`r_u16` for an id) | break: every layout moves by 2 bytes per id | work | work |
| Scripts that compare with 65535 | break if the invalid value changes | work | work |
| Raises the limit | yes | yes | no: the map's own templates already are the need |

Chosen: (b) in the stored form with 32 bits in memory.

- **In memory** an id is `xr_wide_id` (src/xrCore/wide_id.h), 32 bits, a type of its own for each kind. It does not convert to or from `u16`, `s16`, `u8` or `bool`, is not compared with them, not compared by `<` with a literal, and is not written with `w(&id, sizeof(id))`. A place that was forgotten does not compile. `tests/object_ids/must_not_compile.sh` checks this list.
- **65535 stays the invalid id** and is never given to anything, so `id == 65535` in scripts keeps its meaning.
- **Low ids first.** Ids 0 to 65533 are handed out in the order of the stock generator (the test compares the two over 300,000 steps). Only when 1,024 or fewer low ones are free do new objects get ids from 65,536 up. Id 65534 is not handed out any more; an old save that has it keeps it.
- **Stored form.** An id is the two bytes it always was. An id that does not fit is `u16 0xFFFE`, then `u32 (0xA5A00000 | id)`: 6 bytes. A plain 65534 of an old file is recognised, because what follows it is not that mark.

The idea to keep 65535 reserved, to hand out low ids first, and the list of places to look at come from NextRay-Engine (commit 1a009a857ee3, by Chad), which widened the object ids with 4 bytes in all packets. No other fork we have (monolith, quark, OGSR, ixray, OpenXRay) did it.

### Saves

- Without an id above 65533 a save is in the stock form, version 6, and the stock engine reads it (r; to be tried in the game).
- With one, the save says version 1. The stock engine refuses it with "Saved game version mismatch" instead of loading nonsense. This also stays so for later saves of the same game, because scripts may have stored such an id.
- Saves of the stock engine load unchanged.

### Scripts

- Every engine function takes and returns ids as Lua numbers, high ones as well: `alife():object(id)`, `level.object_by_id(id)`, `obj:id()`, `se_obj.id`, `parent_id`, callbacks.
- `packet:w_u16(v)` writes a value from 65536 to 1048575 in the 6 byte form and `packet:r_u16()` reads it back, so scripts that take server object packets apart (`utils_stpk` and similar) stay in step. Values up to 65535 are two bytes as before. Before, 70000 was silently cut to 4464.
- Lua tables, `m_data` and `marshal` hold numbers: nothing to do.

- `alife_object(id)` of `_g.script` refuses every id from 65535 up and warns from 64,000 objects on; `gamedata/scripts/_g_patches.script` of this engine corrects both.

What mods cannot do with a high id (they work as long as ids are low):

1. pack an id in 16 bits by themselves, for example `id * 65536 + other`, `bit.band(id, 0xffff)`, `w_s16(id)`;
2. treat "greater than 65534" as "no object", as in `if se_obj.parent_id < 65535`: a high owner counts as none. Comparing with `== 65535` or `~= 65535` is fine. 12 places in the scripts of Anomaly, 11 files of GAMMA (m, search);
3. find objects with `for i = 1, 65534 do alife():object(i)`: objects with high ids are not found. 54 loops in 31 script files of Anomaly, 27 files of GAMMA (m, search). `alife():iterate_objects(function(se_obj) ... end)` finds all of them and is there already. Return true from it to stop;
4. jump over ids with a fixed `r_advance(2)` or `r_seek`, or expect a fixed packet length;
5. keep a shader bus buffer with one row per object id (65,536 rows are the maximum).

So a map that really goes beyond 65,535 objects runs, but these loops and comparisons have to be corrected in the scripts it uses. A map below that needs nothing. Objects that no script looks for (lamps, smart covers, breakable and physics objects: 7,776 of the 18,652 stock templates (m)) could be given high ids first, to leave the low ones for the rest. That is not built.

Of the scripts in GAMMA these do harm with a high id (r): `smart_terrain.script` line 989 forgets arriving NPCs at load, `meat_spoiling.script` (185, 216, 241) and `z_task_marker_delivery_fix.script` (26, 81) take an item with a high owner for one on the ground, `grok_artefact_despawner.script` (87, 120) too and may remove it, `xr_wounded.script` 182, `xr_conditions.script` 2475 and `dialogs.script` 1064, 1075 do not see who somebody surrendered to, `ish_kill_tracker.script` 311 does not count the kill.

### Order of the ids

Ids above 65535 come behind the invalid id, all others before it. Code that relied on "no object" being the last entry of a sorted list is wrong now, and the type cannot find it. One such place was found: `CObjectHandlerPlanner::remove_evaluators` and `remove_operators` had no check for the end of the list, because the entries of "no item" (65535) always came behind those of a real item. When an NPC lost the weapon or grenade with its highest id, and that was a high one, they removed an entry behind the end, which moves the memory behind the list by one entry until the first page that is not there (r). `tests/object_ids/planner_test.cpp` covers it.

### Trying it on a small map

The command line switch `-test_high_ids` gives every new object an id from 65,536 up, as on a map that has used up the low ones. For tests only.

### Cost

- Memory: `map_NETID` (id to object) 8 MB instead of 512 KB; the id generator 1.03 MB instead of 66 KB (m, `sizeof`). The game graph in memory: 44 instead of 42 bytes per vertex, 8 instead of 6 per edge; the old files are converted at load, about 343 KB for the stock graph.
- Per frame: `net_Find` is still one comparison and one array access. Giving out and freeing an id: 168 ns, stock 163 ns (m, g++, not the shipped compiler). The snapshot of the NPC frame has 65,536 slots and grows only when an NPC has a higher id. Reading the cross table has one more branch per call. No frame rate was measured.

## 3. Files for the map tools

All numbers little endian. Structures have no padding.

### Which version to write

Write the old form as long as everything fits (up to 65,535 travel points, ids up to 65533): then the map also runs in the stock engine. The engine reads all of them at any time.

- 10: stock. 13: the same layouts for the graph and the cross tables; it stands for the large level.ai.
- 14: the wide form below, for the game graph and for a cross table, each with its own version field. The two need not have the same. The header of all.spawn (chunk 0) may say 10, 13 or 14; its layout is the same. level.ai stays at 10 or 13.

### all.spawn, chunk 4: game graph, version 14

    header
      u8     version = 14
      u32    vertex_count            (version 10 and 13: u16)
      u32    edge_count
      u32    death_point_count
      16     game graph guid
      u8     level_count
      level_count times:
        string  name, ends with 0
        3 float offset
        u8      level id
        string  section, ends with 0
        16      level guid
    vertices, vertex_count times 44 bytes      (version 10 and 13: 42 bytes)
      3 float level point
      3 float game point
      u32     level vertex id        (AI node, the full 32 bits)
      u32     index of its first edge in the edge array       (was: byte offset from the first vertex)
      u32     index of its first point in the death point array  (was: byte offset)
      4 u8    location types
      u8      level id
      u8      number of edges
      u8      number of death points
      u8      0
    edges, edge_count times 8 bytes            (version 10 and 13: 6 bytes, u16 vertex)
      u32     vertex id
      float   distance
    death points, death_point_count times 20 bytes, as before
      3 float point
      u32     level vertex id
      float   distance
    cross tables, one per level in the order of the level ids
      u32     size in bytes, these four counted in
      cross table (below)

For comparison, a vertex of version 10 and 13: 3 float, 3 float, u32 (level id in the low 8 bits, level vertex id in the high 24), 4 u8 location types, u32 edge offset, u32 point offset, u8 edges, u8 points.

**Vertex 65535 is not a vertex.** With more than 65,535 of them, put a copy of vertex 65534 at index 65535 with 0 edges and 0 death points, and go on with real vertices at 65536. No edge, cross table cell, object or path point may name 65535. The engine's own level packs do the same.

### Cross table

    u32  version                 10 or 13: 6 byte cells, 14: 8 byte cells
    u32  number of AI nodes of the level
    u32  number of vertices of the game graph
    16   level guid
    16   game graph guid
    cells, one per AI node
      version 10, 13:  u16 vertex id, float distance
      version 14:      u32 vertex id, float distance

### Spawn records and saves

Wherever the packets have an object id, spawn id or travel point as two bytes, a value of 65534 or from 65536 to 1048575 is written as `u16 0xFFFE, u32 (0xA5A00000 | value)`; everything else as plain u16. That is:

- all.spawn chunk 1, sub-chunk 1, record: chunk 0 (vertex id of the record), and in the `M_SPAWN` packet: ID, ID_Parent, ID_Phantom, the spawn id, and `m_tGraphID` as the first field of the state; in a level changer also the destination vertex;
- chunk 3, patrol points: the game vertex id of the point.

The size field in front of a packet is the real size, with the longer ids. Packets stay below 16,384 bytes. In `patrol_paths.ltx` the `game_vertex_id` is a plain number.

## 4. The walk table

The map notes say 4 GB. The size fields would allow that, but the engine's reader counts in signed 32 bits, so the real limit is **2 GB for all.spawn as a whole**: 357 million AI nodes with 6 byte cells, 268 million with 8 byte cells. The stock game has 11.8 million. Four regions would have to be 30 times all of Anomaly to reach it.

The cheap way round it is built, since it came almost free with the new graph: a cross table may lie next to its level. In the graph the level then has only a size of 4 (the size field alone, no table), and the engine opens `gamedata\levels\<level name>\level.gct` when that level is loaded:

    chunk 0:  u32 0, u32 44, then the 44 bytes from version to game graph guid
    chunk 1:  u32 1, u32 size, then the cells

This is the form in which the AI compiler part of this source reads `level.gct` (r). Each level then has its own 2 GB: more than the 67,108,863 nodes a level.ai can have need (537 MB). all.spawn gets small, and only the table of the current level is open (the stock game keeps the 70.6 MB of all levels open). Limits: `spawn_overlays` can use such a graph as the base but does not take levels without a table from a pack, and a missing file ends the game with a message naming it.
