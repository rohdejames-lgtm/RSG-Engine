# Paged world, format version 1, AI map version 1

The 29 km Waymark world cut into square pages that the engine can load one by one. Written offline by `tools/worldcook`,
read by `src/xrEngine/world/world_format.h` (header only, C++17 standard library; the caller passes the LZO function).
The header is the exact definition of every record. This file says why, and what goes where.

## 1. What is paged, and where it goes (task 2.0)

"Slot" = section kind reserved in the page, empty today. Opaque slots carry bytes the format does not look into.

| Subsystem | Loaded whole today | Paged how | Task | Slot or limit |
|---|---|---|---|---|
| Ground drawing | `level.geom` / junction tiles | ready vertex buffers per page and LOD | M3.3 | `terrain_vb/_ib/_ranges`, `overlay_vb/_ranges` |
| Ground collision | `level.cform`, one tree (`xr_area.cpp`) | verts, tris and tree per page, no build at run time | M3.2 | `heights`, `tree_spans`, `tri_materials` |
| Buildings, static objects | `level.geom`, `level.cform` | placements by asset; each model once, with its collision mesh and tree. Section 7; used by the engine since 2.0.76: section 5, point 15 | M7 | `instances` (48 B each), `instance_fit`, `instance_nodes`; `assets.wmp`; index table `assets` and five more |
| AI nodes | `level.ai`, 26-bit links = 67M nodes | tile per page, id = place; section 8. Cooked, not yet loaded by the engine | 8.2 | `ai_tile`, index tables 14 to 18 |
| Covers | computed over all nodes at load (`cover_manager.cpp:89`) | cooked with the AI tile | 8.3 | inside `ai_tile`; the list is empty today |
| Access flags | one per node (`level_graph.cpp:76`) | per resident tile | M8 | run time only |
| Cross table | `level.gct`, one entry per node, 2 GB limit | per AI tile | 2.4 coarse, M8 | not in the tile yet |
| Grass | all slots allocated (`DetailManager.cpp:231`), about 4 GB at 29 km; height -200..619 m | slot block per page, height relative to the page | M3.4 | `grass` |
| Sectors | found by a ray down to the ground (`r__sector_detect.cpp:151`), 0 over no ground | one default outdoor sector, always there; interiors per page | M3.4 | `sectors`; `CDB::TRI` sector is 16 bits |
| `level.hom` | whole (`HOM.cpp:83`) | per page | M3.4 | `occluders` |
| `level.som` | whole (`Level_load.cpp:128`) | per page | M3.4 | `sound_occluders` |
| `level.snd_static` | whole | per page | M3.4 | `sound_static` |
| `level.ps_static` | whole (`Level_load.cpp:66`) | per page | M3.4 | `particles` |
| `level.fog_vol` | whole (`Level_load.cpp:162`) | per page | M3.4 | `fog_volumes` |
| Lights | whole | per page | M3.4 | `lights` |
| Game graph points | whole graph, level id u8, 20-bit vertices | stays whole; page list only for tools | 2.4 | `graph_points` |
| Spawns | `all.spawn` / level pack | stays in the pack; page list only for tools | 2.4 | `spawns`; 20-bit object ids |
| Level bounding box | cform header (`xr_area.cpp:265`) | in the index, always the whole world | M3.1 | `IndexHeader::box_min/max`; half size at most 16384 m |

The box also decides where bullets are removed (`Level_Bullet_Manager.cpp:1057`), where helicopters fly
(`HelicopterMovementManager.cpp:178`), what scripts see (`level_script.cpp:836`) and the map window (`UIMapWnd.cpp:871`).
It reaches 256 m below the lowest and 1024 m above the highest ground.

## 2. Files

    world.wmi          index, read whole at world open (29 km: 2.9 MB, with objects 6.1 MB)
    r+00-01.wmp        pack: the pages of one region of 16 x 16 pages (2 km), region x then z
    assets.wmp         pack: all models, each once (only when the world has objects, section 7)

- Little-endian. Pack offsets are 64-bit. Pages start on 4096-byte borders, so unbuffered reads are possible.
- Page (x, z) covers `[x, x+1) * 128 m`; page 0,0 starts at the world origin. Lookup is one array access.
- The page grid is larger than the ground (228 x 228 pages; ground ends at -14490..14486). Outside, the last height is
  repeated and the page has flag `page_edge_fill`. The real limits are in `source_min/max`.
- Changing any record means a new version number; the reader takes only its own version. New section or table kinds do not
  need one: a reader skips kinds it does not know.

**Index:** header with CRC-32 of the whole file; tables: page directory (48 B each: place, sizes, heights, LOD errors),
packs, materials, LODs, and the *template* that all pages share: index buffers, collision triangles, collision tree.

**Page:** 64 B header, section table (32 B each), sections in this order: instances, coarse LODs, finest LOD, road skins, collision, slots, instance tree.
- Reading the first `far_bytes` gives the instances and every LOD but the finest. Without instances that is 11 kB of the average 52 kB.
- Every section has its own CRC-32 over the *stored* bytes and is checked before it is unpacked. Header and section table have
  one too, also kept in the index, so a pack from another cook is refused.
- Codecs: raw; LZO1X (already in xrCore); the same after regrouping bytes by their position in the record. The cooker keeps the smallest.

## 3. Ground

- 64 x 64 quads of 2 m, split and wound as in `world.wmt` (sw nw ne, sw ne se; normals up).
- Heights are rounded to 1/1024 m. So page-local values, the shared border of two pages, and world coordinates in a float
  (up to 16384 m) are all exact, not only close.
- Page-local coordinates; the origin is in whole metres, y included.

**Drawing.** Vertices are byte for byte `rsg_r4::JunctionVertex` (32 B, `junction_vertex_declaration`), indexed, smooth normals.
Copy the unpacked section into a D3D11 buffer; nothing to compute. LODs with a vertex every 2, 4, 8 and 16 m; all four are
197 kB. Each has a skirt (a wall hanging down at the rim), deep enough for any pair of LODs side by side. `terrain_ib` and
`terrain_ranges` exist only where a LOD has more than one material; else draw the shared template indices with `base_material`.
Roads are clipped skins 3 cm above the ground (`overlay_*`), for LOD 0; coarser LODs take the road material per quad.
Texture coordinates start at the page centre and repeat every 4 m, continuous across pages.

**Collision.** `hydrate_collision()` returns arrays with the bytes of `Fvector`, `CDB::TRI` and `Opcode::AABBNoLeafNode`.
All pages share the tree's shape; a page stores only the height range of each node (1/64 m, rounded outward). No tree is built.
4225 vertices, 8192 triangles, 8191 nodes, 444 kB in memory.

**Materials** are named in the index: `ground, asphalt, concrete, dirt, gravel`, each with its game material (footsteps, bullets)
and two textures. Triangle materials come from the regions' `kind.npy` and the road lines.

## 4. Cooking

    tools\worldcook\native\build.cmd                              once: LZO from src\xrCore as a DLL
    python export_v5.py "X:\Waymark Outlands Supermap" OUT\source     describes the map team's v5 world
    python worldcook.py cook OUT\source\world.json OUT\29km [--window X Z NX NZ]
    python worldcook.py verify OUT\29km
    python objects.py check OUT\source\world.json OUT\29km         every placement once, every model as its source (section 7)
    python test_worldcook.py                                      cooker tests
    python test_objects.py                                        objects: cooker, planted faults, the engine's reader (g++)
    python test_ai.py                                             AI map: cooker, planted faults, the engine's reader (g++)
    python test_ai.py world WORLD.json X Z NX NZ                   the same on a window of a real world
    sh tests/world_format/run.sh FOLDER [pages]                   reader and collision tests (g++)

- Same input, same bytes, whatever the number of workers. A region is cooked again only when its heights, materials, roads,
  slot files, AI limit or the cooker's code changed. Any change of the cooker's code gives the world a new id: run `coarse.py` after the cook.
- Refused: a world whose middle is more than one page off the origin, or whose pages pass 16384 m (spatial tree, `ISpatial.h:32`).
- Slot data: files `<x>_<z>.<slot>` in the folder named by `"slots"` in world.json.

Cooked 31 Dec 2026 on the 5950X (24 workers) to `X:\Waymark Outlands Supermap\paged\v1`, from heights.npy 4CDDE955:

| World | Pages | Size | Cook time | Checked |
|---|---|---|---|---|
| `2km` (Loners road, x -3200..-1152, z -1024..1024) | 256 | 14.5 MB | 4.5 s | 480 borders equal |
| `8km` (x, z -4096..4096) | 4,096 | 221 MB | 13.5 s | 8,064 borders equal |
| `29km` | 51,984 | 2.79 GB | 109 s; 2.4 s when nothing changed | 103,512 borders equal |

29,907 random `world.wmt` vertices differ from the cooked ones by at most 0.0005 m (the rounding).

Page size, on the 2 km world (one thread, Linux PC, g++ -O2; disk reads came from the file cache):

| Page | Disk, 2 km | Unpack vertices | Collision | Collision memory |
|---|---|---|---|---|
| 64 m | 18.9 MB | 0.08 ms | 0.03 ms | 111 kB |
| **128 m** | 14.5 MB | 0.31 ms | 0.12 ms | 444 kB |
| 256 m | 13.3 MB | 1.33 ms | 0.46 ms | 1773 kB |

128 m stays: 256 m saves little disk and needs 32-bit indices; 64 m needs four times the draw calls. `--page` can change it.

Collision was compared with trees the engine's own code builds from the same triangles (128,000 rays per world, half of them in
world coordinates out to the edge): same hit distance every time. Box and frustum queries were not compared.

## 5. How the engine uses the pages (M3 first slice, since 2.0.62)

Code: `xrCDB/world_pager.h`, `world_pager.inl` (loading, collision), `xrRenderPC_R4/r4_world_pages.inl` (drawing).

1. **Host level:** a normal level folder with `level.rsgworld` (`[world]`: `index` in quotes, `offset`, `spawn`). World metres = level metres + offset. Its `level.cform` only tells the sector; `level.ai` may cover less than the world. `tools/worldcook/levelpack.py` makes such a level (section 6). Without the file, or when the index does not open, the level loads as before.
2. **Box:** `CObjectSpace::Load(callback)` in `xr_area.cpp` opens the world and sets the bounding box before `g_SpatialSpace->initialize`. (An ordinary level sets its box in `Load(IReader*)`, not there.)
3. **Loading:** Stream jobs with a `Reader` each; the results are polled in `CLevel::OnFrame`. `main_apply` is not used: it does not drain in load frames and has no cancel. `~WorldPager` cancels its jobs and waits for them, so nothing runs after the level is gone.
4. **Collision:** 256 page slots in the arrays of the one static `CDB::MODEL`. `OPCODE_Model::Adopt` takes ownership and frees the nodes with CFREE: give it CALLOC memory, never that of a vector, and CFREE it when Adopt fails.
5. **Publishing:** one immutable list of trees, swapped at once; ray, box and frustum queries walk it (`visit_roots`).
6. **Slot reuse:** only when every list that held the slot is gone (weak pointers) and 120 frames have passed. Since 2.0.65 a triangle number carries the generation of its page: `resolve_tri(id)` gives the triangle by value, or none when the page has left. All users and the rules: `docs/TRI_USERS.md`. Since 2.0.76: 23 bits for the place, 8 for the generation (1..254); 255 is the coarse world (point 13).
7. **Materials:** by name through `CDB::world_material`, set by CLevel. Names, material ids and draw ranges are checked.
8. **Ground now:** `update_world` waits for the pages within 24 m of the actor: each frame, in `CActor::net_Spawn` and in `set_actor_position`.
9. **Distances:** collision and all LODs 320 m, coarse LODs 1536 m. LOD 0 to 160 m, 1 to 400 m, 2 to 800 m, then 3.
10. **Still missing:** the lamp and rain passes do not draw the pages (the sun does since 2.0.64: `render_world_casters`, pages within 1200 m, only inside the sun cascades near the camera); a road of a page is drawn only with LOD 0.
11. **Pins (since 2.0.68):** every 8 frames `CLevel` gives `MODEL::pin_world` the places of all online objects with a physics shell or AI, and where the moving ones will be in 1.5 s. The pages within 8 m of them load and stay, however far the actor is; the count is that of the objects, and a page goes 300 frames after the last left. At most 64 far pages (`pin_max`); beyond that `event=pin_limit` is logged and bodies there are held still.
12. **Hold (the fallback):** a body over a page that is not loaded is kept at a fixed height by a contact with depth, so it does not sink. What moves faster than 3 m/s above the highest ground of that 32 m cell flies on until it comes down there. A held body falls asleep; the physics thread wakes it when its page comes (since 2.0.70: `MODEL::world_came`, `CPHWorld::WakeHeld`, log `event=wake`).
13. **Coarse world:** `world.wmh` next to the index (`python tools/worldcook/coarse.py WORLD.json OUT`, again after each cook; it carries the world id). Heights every 32 m, 7.4 MB for 29 km. Rays (not boxes or frustums) meet it where no page is loaded, from above only; the triangle numbers resolve like any other. Without the file rays end at the loaded pages, with a `!` line in the log.
14. **Grass (since 2.0.75, `CDetailManager::world_slot`):** a page with collision also keeps, for each slot of 2 m, how high its ground is (1/64 m above the lowest ground of the page) and at which corners grass may grow: only where every triangle has a game material with `grass` in its name. 6 bytes a slot, 24 KB a page, for the near pages only. Kinds and colours come from `level.details` of the host level in its stock format: the middle of it, at most 256 x 256 slots, repeats over the world; its heights are not used. So any `level.details` can be put there. Without one there is no grass and no slot memory. A page has no `grass` section yet: where forest or field grass grows cannot be said. Log: `event=grass`, `event=grass_memory`.
15. **Objects (since 2.0.76, `xrCDB/world_objects.inl`, `r4_world_objects.inl`):** classes 0, 1 and 3; plants are neither drawn nor solid yet (`world_classes`).
    - *Room:* the ground keeps its 256 pages (2.1 million triangle numbers). Behind them lie 6.3 million for objects, given out in pieces of 4096. The worst 3 x 3 pages need 3.2 million, the worst 5 x 5 4.3.
    - *Whose:* a building reaches up to 162 m over the rim of its page, so since 2.0.79 everything below measures to the box of the page's objects (`PageObjects::box_min/max`), not to the page; `ObjectOwners` finds the owners near a point.
    - *Solid:* objects that reach within 256 m, and those within 8 m of a body or a person (`object_pins`, apart from the pins of the ground), the nearest first; kept to 352 m. Within 256 m that is at most 4.2 million places, within 352 m 5.3. Without room a page that is nearer by 64 m takes the place of the furthest one that no body needs, or else of the furthest. A Stream job writes vertices and triangles straight into the place (36 ms for the worst page); the main thread only takes over the tree. What reaches within 24 m of the actor is waited for, like the ground. Numbers of old pages do not resolve, by the generation of each piece.
    - *Hold:* a body within 2 m of the box of objects that are not in is held like one without ground (`WorldRoots::objects` are those that are), and woken when they come.
    - *Models:* each read once, when one of them is to be drawn, dropped 3600 frames after the last use; indices above 16 bits are cut into parts. Collision meshes: a cache of 256 MB.
    - *Drawing:* an object is seen up to `r4_world_objects` (150) times its radius, in shadow maps up to 60 times and 300 m. All of one model in one call per material. The vertex shader is the game's own file, compiled once more with its matrices from a buffer (name ending `@rsg_objects`); if a shader pack does not allow that the log says `event=objects_off`.
    - *Not drawn:* glass, wallmarks on walls and light planes (`world_surface`). Barbed wire, nets and fence mesh are blended in the game and drawn with holes (alpha test) here.
    - *Known:* walls are drawn further away (up to 1536 m) than they are solid (256 m): a shot from far passes through them.
    - *Log:* `event=objects`, `load_objects`, `objects_state`, `no_place`, `reject_objects`; `[RSG-WORLD-R4] event=objects`. Test without the game: `tests/world_objects/run.ps1`; in the game: `tests/world_objects/zz_wmk_test_objects.script`.

## 6. A world as a level of the game (task 2.4)

`tools/worldcook/levelpack.py make WORLD.json COOKED PACK --name LEVEL` writes a level pack (`docs/spawn_overlays.md`) with only new files under `PACK\gamedata`;
`verify` reads it back, `install` and `remove` copy it into a gamedata folder or delete exactly those files. Level metres are world metres.

| File | Holds |
|---|---|
| `levels\<level>\level.ai` | format 13, one node per 8 m, all neighbours joined, real height and slope. 29 km: 13,111,641 nodes, 328 MB |
| `spawns\<level>.spawn` | graph points every 256 or 512 m, cross table (there is no `level.gct`), no objects. Format 10, so at most 65,534 points and 16.7 million nodes |
| `levels\<level>\level.rsgworld`, `level.cform` | the index of the pages; two triangles that only name the sector |
| `levels\<level>\level`, `level.geom`, `lmap*`, ... | from `level_seed`: shaders, sun, one sector, one small thing drawn under the ground |
| `configs\mod_game_<level>.ltx` | `[levels]`, `[level_<level>]` (offset, `id = auto`), `[level_maps_single]`, the level's section (map square, weather, music) |
| `configs\mod_spawn_overlays_<level>.ltx` | one `[graph_links]` line to `k01_darkscape`; without a link travel over the graph does not reach the level |
| `configs\text\eng\st_<level>.xml`, `textures\map\map_<level>.dds` | name and PDA picture |

The pack changes the spawn GUID: a game saved without it does not load with it, nor the other way round. The log and the loading screen say so.
Everything is one install: names starting `wmk_` sort after `wm01`..`wm20`, so with `id = auto` those regions keep their ids.

**The nodes are not for walking people.** They cross walls of rock and water, and one node is 8 m wide. Finer maps come with the page tiles.

### What GAMMA keys by level name

Needed by every level (the pack brings them): `[levels]`, `[level_*]`, `[level_maps_single]` and the level's section in `game.ltx`; `level.ltx`; the name in `text\*\st_levels.xml`.
Optional; a level that is missing there gets the default or nothing, and no script error came up on any of the three worlds:

| Subject | Where |
|---|---|
| Weather | `level_weathers.script` (inside/underground list, outlines of the levels), `level_weathers_mcm.script`, `ui_st_level_weathers.xml`, `ssfx_underground_check.script`, `ssfx_lut.script`, `ssfx_terrain_parallax.script`, `configs\plugins\radioactive_water_settings.ltx` |
| Music, sounds | `configs\game_levels_music.ltx`, `eft_jump_sounds.script`, `footstep_sounds.script` |
| Travel, map | `txr_routes.script` (short name and neighbours of each level), `configs\scripts\fast_travel\travel_destinations.ltx`, `configs\plugins\new_game_start_locations.ltx`, `revive_local_map_restrictors.script` |
| Smart terrains, simulation | by name of the smart terrain, not of the level (`simulation_objects_props.ltx`, `sim_*.ltx`, `configs\scripts\<level>\smart`); by level: `smr_spawns_mcm.script`, `smr_pop.script`, `blacklist_helper.script`, `grok_no_north_faction_in_south.script`, `night_mutants.script` |
| Items, stashes, tasks | `configs\items\settings\dynamic_item_spawn.ltx`, `treasure_manager.script`, `drx_da_main*.script`, `configs\drx\drx_da_config.ltx`, `tb_rf_receiver_packages.script`, `tasks_guide.script`, `nta_utils.script`, `new_tasks_addon_tasks_utils.script` |
| Pictures (missing ones are only logged) | `intro\intro_<level>_1`, `water\<level>_flowmap` |

## 7. Objects: buildings, props, plants (plan 7.1; cooker: job E12a, engine: job E12b)

`tools/worldcook/objects.py`. world.json gets

    "objects": {"placements": folder of <region>.npz, "models": "H:/Waymark Map", "flora": folder written by flora_export.py,
                "repairs": {"wm13_neon_basin": "...\\repair-wm13\\out"},
                "region_numbers": {"<region>": 0..31}}        only for file names that do not start with wmNN_

- A repaired region takes its placements from the repair folder, and every model of it is opened through `repair.model_file`.
  A repaired model is a model of its own (`n6_motel_a@repair-wm13`). A repair that nothing uses stops the cook.
- Trees and rocks exist only in `flora.blend`; `flora_export.py` (inside Blender) writes them as model files. A tree whose model is higher
  than 6 m gets the post of the old level builder as collision: 0.22 m * scale to each side, from 0.5 m below to 3 m above its foot whatever
  the scale, not turned. Rocks get their own mesh (in the old levels they had none).
- **Versioning:** still version 1; no old record changed. The reader of 2.0.75 skips table kinds it does not know (`Index::parse`, `default:`)
  and never looks at a section it does not ask for (`Page::find`). `test_objects.py reader FOLDER` proves it with the real `world_format.h`.
  Without `"objects"` the pages are byte for byte what they were.

**In the page** (an object belongs to the page under the middle of its box; it may reach up to about 160 m over the rim):

| Kind | Record | Holds |
|---|---|---|
| 19 `instances` | `Instance`, 48 B | largest first, so a far page can draw the first ones only. In the part that `far_bytes` covers |
| 31 `instance_fit` | u32 instance, f32[9] | fences stretched and sheared to the ground (409 in the world): this matrix replaces turn and scale. Flag bit 0. Far part too |
| 32 `instance_nodes` | `CollisionNode` | tree over the solid instances, a leaf is an instance number; absent when fewer than two are solid |

`Instance`: point = position + scale * rotate(rotation, v), rotate(q, v) = v + 2 cross(q.xyz, cross(q.xyz, v) + q.w v). flags: bit 0 fitted, bit 1 solid, bit 2 post,
bits 8-9 class (0 building, 1 prop, 2 plant or rock, 3 line object). material_set is 0.
**Post (bit 2):** for the collision only, point = position + (scale * x, y, scale * z), no turn and no scale in height. It is drawn like any other.
**id** = region number << 27 | row in the region's file. The number is NN of `wmNN_...`, else from `region_numbers`; a missing, double or too
large one (32 regions) stops the cook. So other files do not change it; rows put in or taken out of the same file do.

**In the index:**

| Table | Record | Holds |
|---|---|---|
| 8 `assets` | text | model names, zero-terminated, position = `Instance::asset` |
| 9 `asset_pages` | `PageEntry` | where the model is (pack = the last one) |
| 10 `asset_info` | 64 B | box min, max (f32[6]); u32 vertices, indices, collision vertices, collision triangles, uses, flags (4: the collision is a post); u32[4] reserved |
| 11 `asset_materials` | 192 B | shader (56), compiler shader (24), texture (108), u32 flags: 1 two-sided. 1,694 pairs |
| 12 `game_materials` | 64 B | name (56): a number is an id of gamemtl.xr; u32 flags: 1 suppress shadows, 2 suppress wallmarks; u32 reserved |
| 13 `page_objects` | 48 B per page | box of the objects, world (f32[6]); u32 objects, solid ones, their collision vertices and triangles, drawn triangles; u32 reserved |

**A model** is stored exactly like a page, so `Page::parse(entry, number, INT32_MIN)` and `Page::section` read it. Axes of the game, origin at its placement point.

| Kind | Record | Holds |
|---|---|---|
| 33 `asset_vb` | `Vertex`, 32 B | `v_static_color` as in level.geom: hemi in normal.a, sun in color.a, colour = light; u, v 1024 per repeat, the rest in tangent.a and binormal.a |
| 34 `asset_ib` | u16, or u32 above 65,535 vertices (19 models; see the stride) | wound like the ground |
| 35 `asset_ranges` | `DrawRange` | one per material (table 11) |
| 16-18 `mesh_verts/_tris/_nodes` | as in section 1 | collision; the low 14 bits of `data` are a row of table 12. A model with one triangle has no nodes |

**Collision of a page** (`objects.page_collision` is the reference, 40 lines): copy the arrays of each solid instance, transform the vertices (mind the posts), add the
first triangle to the leaves, hang the trees under `instance_nodes`, then set all boxes anew from the last node to the first (children always come later). No tree is built.

Cooked 31 Dec 2026 (24 workers) from `paged\objects-v1\world.json`:

- Ground: the heights and kinds of v7, changed only at the wall near 1840,5848 (`repair-wm13\cooked\world`).
- **The repaired ground of wm13 (`repair-wm13\out\height.npy`, `kind.npy`) is NOT in it**, but its placements are the repaired ones. Where that
  repair moved the ground (pond, slots, river bed) objects can hang or sink until the ground is put in too.

| | wm13 (39 x 38 pages) | 29 km |
|---|---|---|
| Objects | 84,423 of 84,423 rows | 3,089,206; 3 rows have no model |
| Time, models included | 28 s | 166 s |
| Disk, objects in the pages | | 117 MB; 2.2 kB a page, worst 93 kB |
| Disk, models | 339 MB, always all 2,353 | the same |
| Collision in memory if copied per page | mean 0.97 MB, worst 35 MB | mean 0.37 MB, 99 % of the pages with objects below 7.7 MB, worst 45.8 MB (676,925 triangles, page -1,0) |
| The same for the worst 3 x 3, 5 x 5, 7 x 7 pages | | 207, 279, 344 MB; 3.2, 4.3, 6.2 million triangles |

All models in memory once: 458 MB to draw, 329 MB of collision. The engine has room for 6.3 million triangles of objects
(section 5, point 15).

## 8. The AI map (plan 8.2, step 4)

Rules and reader: `src/xrEngine/world/world_ai.h`. Cooker: `tools/worldcook/ai.py`. Both hold the same rules; `test_ai.py` compares them cell by cell.
Nothing in the engine loads it yet. world.json asks for it:

    "ai": {"max_slope_deg": 45}        {} takes this default; without "ai" no tile and no table is written

- **Versioning:** the world format stays version 1: one section kind that was reserved, and five new table kinds, which older readers skip. The AI map
  has its own version (`world_ai::version`, in every tile and in `ai_info`). With "ai" all other sections and tables keep their bytes (only the places of
  the pages in the packs, and so the tables `pages` and `packs`, change). A world without it loads; `World::present()` is then false.
- **Needs** pages of 128 m and a sample step that divides 16 m. Slot files named `ai_tile` and "ai" together are refused.

**Cells and ids.** 181 x 181 cells of 128 / 181 m (0.707 m) a page, cell = x * 181 + z. Id: bit 31 storey, bits 30..15 page `(x + 128) << 8 | (z + 128)`, bits 14..0 cell.
Ground ids are computed from the place and never change with a new cook. None is 0xFFFFFFFF. Sides and links: 0 = -x, 1 = +z, 2 = +x, 3 = -z, as in the level graph.

**Rules.**
- Height and slope of a cell are those of the collision triangle under its middle. Whole numbers decide which triangle that is, so cooker and engine cannot differ.
- Free: rise of at most tan(max_slope_deg), the limit as stored in `ai_info`. Two neighbours are linked when both are free, also over a page edge.
- At the outer rim of the whole world no link leads out. At the rim of a cooked *window* links do lead out: to ids of pages that are not there, so a page is the same in every window.
- Ground past the source (`page_edge_fill`) is flat and free, like its collision.

**Section 20 `ai_tile`** (after the collision, not in the far part). No section: no free cell.

| Part | Size | In kind |
|---|---|---|
| `TileHeader`: version, kind, u16 free cells, covers, storeys, u16[4] reserved | 16 B | 0 and 1 |
| free bits, bit = cell | 4096 B | 1 |
| edge bits, bit = side * 181 + place along the side: this rim cell leads to the next page | 92 B | 1 |
| `Cover`: u16 cell (bit 15: cover point), u16 high, u16 low | 6 B each | 1 |

Kind 0: all cells free and all rim cells linked. Kind 2 (storeys) is reserved. `expand_tile` makes the 28-byte nodes of a slot (the bytes of `LevelGraph::CVertex`) from the tile and the
section `heights`.

**In the index:**

| Table | Record | Holds |
|---|---|---|
| 14 `ai_info` | 48 B, one | version, cells a side, height step, heights in x and z, lowest height, height unit, slope limit |
| 15 `ai_tiles` | 8 B a page, and one to end the last | first region, free cells, kind (255: no tile) |
| 16 `ai_regions` | 8 B, and one to end the last | a connected part of one tile: first edge, cell next to its middle, cells. The largest first; region 0 is the main one |
| 17 `ai_edges` | 8 B, stored with both regions | region on the other side, cell to cross at (middle of the widest gap), cost in 0.1 m (straight lines centre, gap, centre) |
| 18 `ai_heights` | u16 [x][z] every 16 m | ground where no page is loaded |

A tile numbers at most 255 regions; cells of smaller parts get `no_region` (255) and are not in the tile graph, though their nodes and links exist.

Cooked 1 Jan 2027 from the v1 source (ground only, 45 degrees):

| | 2 km (-25 -8 16 16) | 29 km |
|---|---|---|
| Tiles open / ground | 176 / 80 | 45,105 / 6,879 |
| Cells free | 99.75 % | 99.69 % |
| Regions, edges | 268, 982 | 60,861, 213,778 |
| Index | 45 kB | 9.3 MB, of it heights 6.7 |
| Cook; again with nothing changed | 5 s | 138 s; 7.4 s |

**Not in it yet:** obstacles (buildings, trees, rocks) and so covers: both need the placements (8.3); the cover list is written empty. Water: world.json has none,
so ground under water is free. Game points. The levels of the radiation edge.
