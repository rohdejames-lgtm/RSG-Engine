# Users of the static triangle and vertex arrays (task 3.2a)

Lines are those of commit 811c668 (2.0.64), before the change.

## 1. The rule

- `CObjectSpace::resolve_tri(id)` (or `MODEL::resolve`) gives a `CDB::StaticTri` BY VALUE: material, sector, corner numbers, `v[3]`, `normal()`. `found()` is false when the page has been unloaded; then it is flat, faces up and has material 0.
- `RESULT` of a query already has the vertices, material and sector by value: with a RESULT nothing needs to be looked up.
- `GetStaticTris` and `GetStaticVerts` are gone from `CObjectSpace`. `MODEL::get_tris/get_verts` are only for models that are not a paged world.
- Never keep a pointer or an index into the arrays; keep the id or the StaticTri. `StaticTri::verts` only tells whether two triangles of one page share a corner.

## 2. The number of a triangle in a paged world

Bits 0..22: place in the arrays (since 2.0.76: first 2^21 for 256 ground pages, then pieces of 4096 for objects). Bits 23..30: generation of the page in that slot or piece, 1..254; 255: the coarse world. The trees hold plain numbers; `visit_roots` puts the generation on the results while the query still holds the pages. A page that leaves gets generation 0 after the new set is published; the next page in the slot gets the next generation. A level that is not paged has plain numbers.

## 3. Bodies

- `cashed_tries` is asked for again whenever the set of pages has changed (`world_pages`, `MODEL::world_ground`); a kept contact (`neg_tri`, `b_neg_tri`) is a value and is dropped when its page has left.
- A body above a page that exists but is not loaded is held where it is by a contact of depth 0 (`missing`), so it does not fall out of the world. The count is `held` in the log line `event=close`.

## 4. The list

| File | Lines | Use | World path | Fixed |
|---|---|---|---|---|
| src/Layers/xrRender/DetailManager_Decompress.cpp | 105, 106 | grass on the ground | yes | yes: values of the query result |
| src/Layers/xrRender/HOM.cpp | 248, 249, 430, 431 | occlusion model, its own MODEL (level.hom) | no | not needed |
| src/Layers/xrRender/ParticleEffectDef.cpp | 173, 174 | particle bounce, normal of the hit | yes | yes; none: up |
| src/Layers/xrRender/WallmarksEngine.cpp | 268 | cutting a wallmark | yes | yes: takes a StaticTri; neighbours from the query result |
| src/Layers/xrRender/r__sector_detect.cpp | 64, 144, 151, 166, 193 | sector under a point; 64, 144, 166, 193 are the portal model | yes | yes (151): sector of the query result |
| src/Layers/xrRenderPC_R1/LightPPA.cpp | 94, 95 | R1 point lights | no (R1) | yes |
| src/Layers/xrRenderPC_R1/LightShadows.cpp | 386, 387 | R1 shadow casters | no (R1, not built with DX11) | no: rewrite if R1 is ever built |
| src/Layers/xrRenderPC_R2/light_GI.cpp | 19, 20 | light bounce | no (R2) | yes |
| src/Layers/xrRenderPC_R3/light_GI.cpp | 19, 20 | light bounce | no (R3) | yes |
| src/Layers/xrRenderPC_R4/light_GI.cpp | 32, 33 | light bounce | yes | yes: values of the query result |
| src/xrCDB/rsg_wm14_wall_intact_geometry.h | 294 | fixture of the wall mission, own model | no | not needed |
| src/xrCDB/xrCDB.h | 123, 124, 126, 127 | the accessors of MODEL, for whoever knows the model is not a paged world | no | kept, comment added |
| src/xrCDB/xr_area.cpp | 207, 220, 221, 223, 345, 346 | preview loader and comments, before the level runs, never a paged world | no | not needed |
| src/xrCDB/xr_area.h | 112, 113 | GetStaticTris, GetStaticVerts | yes | REMOVED: resolve_tri takes their place |
| src/xrCDB/xr_area_raypick.cpp | 105, 106, 331 | 105 ray cache, 331 check of sight rays | yes | yes |
| src/xrEngine/Feel_Vision.cpp | 291, 292 | sight cache of NPCs | yes | yes |
| src/xrEngine/IGame_Level.cpp | 623, 624 | collision preview (Ohio) | no | uses GetStaticModel |
| src/xrEngine/rsg_wm14_wall_intact_loader.h | 159, 160 | identity check of the wall mission | no | uses GetStaticModel |
| src/xrEngine/xr_efflensflare.cpp | 213, 217 | sun flare behind materials | yes | yes; none: goes on |
| src/xrGame/Actor_Feel.cpp | 91 | may an item be picked up | yes | yes; none: goes on |
| src/xrGame/CustomRocket.cpp | 266, 275 | rocket contact (neg_tri) | yes | yes: neg_tri is a value |
| src/xrGame/DynamicHeightMap.cpp | 136 | old code, ExcludedFromBuild | no | no: is not compiled |
| src/xrGame/Explosive.cpp | 223, 692, 693 | 223 fragments, 692 normal of the ground | yes | yes; none: goes on / up |
| src/xrGame/GameObject.cpp | 111, 112 | placing items on the ground | yes | yes; none: skipped |
| src/xrGame/Grenade.cpp | 505 | grenade contact (neg_tri) | yes | yes: neg_tri is a value |
| src/xrGame/HUDManager.cpp | 398 | crosshair target | yes | yes; none: goes on |
| src/xrGame/Level_Bullet_Manager.cpp | 882 | bullet hit, material | yes | yes; none: material 0, the bullet stops |
| src/xrGame/Level_bullet_manager_firetrace.cpp | 202, 203, 400, 401 | bullet event, run later: wallmark, normal | yes | yes; none: no mark, normal against the shot |
| src/xrGame/PHMovementControl.cpp | 1236, 1244 | deadly ground | yes | yes; none: skipped |
| src/xrGame/ai/monsters/poltergeist/poltergeist_ability.cpp | 152 | sounds on surfaces | yes | yes; none: skipped |
| src/xrGame/cameralook.cpp | 83 | camera target | yes | yes; none: goes on |
| src/xrGame/entity_alive.cpp | 451, 457 | blood marks | yes | yes; also: a hit on an object no longer uses its bone as a triangle |
| src/xrGame/ik_foot_collider.cpp | 64, 96, 104, 105, 221, 226 | feet of NPCs | yes | yes; none: no ground for this foot in this frame |
| src/xrGame/level_script.cpp | 2829 | PickMaterial for scripts | yes | yes; none: "$null" |
| src/xrGame/physics_game.cpp | 166 | wallmark of a physical hit, run a frame later | yes | yes: holds the value |
| src/xrGame/raypick.cpp | 52, 53 | normal for scripts | yes | yes; none: 0,0,0 |
| src/xrGame/raypick.h | 76 | material for scripts | yes | yes; none: material 0 |
| src/xrGame/script_wallmarks_manager.cpp | 82, 87 | wallmarks by scripts | yes | yes; none: no mark |
| src/xrGame/visual_memory_manager.cpp | 727 | transparency for the sight of NPCs | yes | yes; none: transparent |
| src/xrGame/wallmark_manager.cpp | 29, 35, 111, 112 | blood and explosion marks | yes | yes; none: no mark |
| src/xrPhysics/CalculateTriangle.h | 15, 26, 94 | comments; its functions took the array | yes | yes: take a StaticTri |
| src/xrPhysics/PHSimpleCharacter.cpp | 56, 57, 58, 2074 | 56 side test of a character, 2074 material | yes | yes; none: no contact |
| src/xrPhysics/tri-colliderknoopc/dSortTriPrimitive.h | 112, 113 | contacts of bodies with the ground; keeps numbers between steps (cashed_tries, neg_tri, b_neg_tri) | yes | yes, see 3 |
| src/xrPhysics/tri-colliderknoopc/dTriCylinder.cpp | 638 | corners and sides already used | yes | yes: tries |
| src/xrPhysics/tri-colliderknoopc/dTriSphere.cpp | 209 | corners and sides already used | yes | yes: tries |
| src/xrPhysics/tri-colliderknoopc/dcTriListCollider.h | 149, 163 | corners and sides already used | yes | yes: tries |
| src/xrSound/SoundRender_Core.cpp | 520, 521 | sound rooms, its own MODEL (level.snd_env) | no | not needed |
| src/xrSound/SoundRender_Core_Processor.cpp | 628, 629 | is a sound behind something | yes | yes: values of the query result |

Also changed because they passed the arrays on: `add_StaticWallmark` in Render.h and R1 to R4, `ContactCallbackFun`, `DBG_DrawTri`, `Physics.cpp`, `Helicopter.cpp`.
