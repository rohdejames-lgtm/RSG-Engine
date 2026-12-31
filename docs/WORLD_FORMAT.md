# Paged world, format version 1

The 29 km Waymark world cut into square pages that the engine can load one by one. Written offline by `tools/worldcook`,
read by `src/xrEngine/world/world_format.h` (header only, C++17 standard library; the caller passes the LZO function).
The header is the exact definition of every record. This file says why, and what goes where.

## 1. What is paged, and where it goes (task 2.0)

"Slot" = section kind reserved in the page, empty today. Opaque slots carry bytes the format does not look into.

| Subsystem | Loaded whole today | Paged how | Task | Slot or limit |
|---|---|---|---|---|
| Ground drawing | `level.geom` / junction tiles | ready vertex buffers per page and LOD | M3.3 | `terrain_vb/_ib/_ranges`, `overlay_vb/_ranges` |
| Ground collision | `level.cform`, one tree (`xr_area.cpp`) | verts, tris and tree per page, no build at run time | M3.2 | `heights`, `tree_spans`, `tri_materials` |
| Buildings, static objects | `level.geom`, `level.cform` | placements by asset; own collision mesh and tree | M7 | `instances` (48 B each), `mesh_verts/_tris/_nodes`, index table `assets` |
| AI nodes | `level.ai`, 26-bit links = 67M nodes | tile per page, id = tile and local | 8.1 paper, M8 | `ai_tile` |
| Covers | computed over all nodes at load (`cover_manager.cpp:89`) | cooked with the AI tile | M8 | inside `ai_tile` |
| Access flags | one per node (`level_graph.cpp:76`) | per resident tile | M8 | run time only |
| Cross table | `level.gct`, one entry per node, 2 GB limit | per AI tile | 2.4 coarse, M8 | inside `ai_tile` |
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

    world.wmi          index, read whole at world open (2.9 MB for 29 km)
    r+00-01.wmp        pack: the pages of one region of 16 x 16 pages (2 km), region x then z

- Little-endian. Pack offsets are 64-bit. Pages start on 4096-byte borders, so unbuffered reads are possible.
- Page (x, z) covers `[x, x+1) * 128 m`; page 0,0 starts at the world origin. Lookup is one array access.
- The page grid is larger than the ground (228 x 228 pages; ground ends at -14490..14486). Outside, the last height is
  repeated and the page has flag `page_edge_fill`. The real limits are in `source_min/max`.
- Changing any record means a new version number; the reader takes only its own version. New section or table kinds do not
  need one: a reader skips kinds it does not know.

**Index:** header with CRC-32 of the whole file; tables: page directory (48 B each: place, sizes, heights, LOD errors),
packs, materials, LODs, and the *template* that all pages share: index buffers, collision triangles, collision tree.

**Page:** 64 B header, section table (32 B each), sections in this order: coarse LODs, finest LOD, road skins, collision, slots.
- Reading the first `far_bytes` gives every LOD but the finest. That is 11 kB of the average 52 kB.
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
    python test_worldcook.py                                      cooker tests
    sh tests/world_format/run.sh FOLDER [pages]                   reader and collision tests (g++)

- Same input, same bytes, whatever the number of workers. A region is cooked again only when its heights, materials, roads,
  slot files or the cooker's code changed.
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

## 5. How M3 should activate a page (engine 2.0.60 line numbers)

1. **Host level:** a normal level folder whose `level.cform` is a tiny stub, plus a `[world]` section in level.ltx (read at `IGame_Level.cpp:577`). It needs `level.ai`/`level.gct` from task 2.4 and one sector. Do not key on the level name as `xr_area.cpp:235-239` does.
2. **Box first:** at `xr_area.cpp:265-266` use `IndexHeader::box_min/max` instead of the cform's box, before `g_SpatialSpace->initialize`.
3. **Loading:** share one `Index`; one `Reader` per Stream thread. Pass `lzo1x_decompress_safe` (`rt_lzo1x.h:70`), not `rtc_decompress`: that one takes no bounds and only checks with VERIFY. Log `error` with `!` and leave the page out.
4. **Collision registration:** keep the one static `CDB::MODEL`, but give it fixed arrays of N page slots (4225 verts, 8192 tris each; 128 slots = 57 MB with nodes). Hydrate with `Placement{true, slot*4225, slot*8192}`, `OPCODE_Model::Adopt` the nodes (`OPC_Model.cpp:557`). World coordinates are exact, so the 79 `GetStaticTris/GetStaticVerts` uses keep working before the 3.2a audit.
5. **Publish** like `rsg_junction.inl:138` (`update_junction`): one immutable list of roots, swapped at once; ray, box and frustum queries already walk it (`xrCDB_ray.cpp:350`, `xrCDB_box.cpp:260,327`, `xrCDB_frustum.cpp:112`). Drop its per-frame loop and the full table copy; go by page number.
6. **Slot reuse is the danger:** a query's snapshot keeps the tree alive but not the shared arrays. Refill a slot only at a point where game thread, pool and sound have joined, and give slots a generation for ids held longer (bullets, wallmarks).
7. **Materials:** build the u16 table once from `Material::game_material` with `GMLib.GetMaterialIdx`, and set the two suppress bits as `CLevel::Load_GameSpecific_CFORM` does (`Level_load.cpp:275`). Sector = the default outdoor sector, or `r__sector_detect.cpp:151` returns a wrong one.
8. **Where to call it:** `Level.cpp:1433-1435` calls the junction update after `ProcessGameEvents`; the focus update belongs there, and `ensure_resident` before the actor and online objects get physics.
9. **Drawing:** next to `render_junction_tiles(cmd_list)` (`r4_R_render.cpp:610`, body at 276): one immutable vertex buffer per page and LOD, shared template index buffers, `set_xform_world` *and* `set_xform_world_prev` to the page origin (example `r4_portable_lod.cpp:1194`), the four `m_junction_materials` (world material 0 -> 0, 1 -> 2, 2 -> 1, 3 and 4 -> 3), one draw per `DrawRange`. Create buffers on the Stream thread.
10. **Still missing in that path:** it draws only into the G-buffer. Sun, lamp and rain passes need the same page list (task 3.3); it draws with `CULL_NONE`, but page winding is consistent, so culling can go on.
