# Moving processor work to the graphics card

Marks: **M** measured, **R** read from code, **E** estimated.
Profile: first.prof, 40 v 12 fight, 52 NPCs, mean frame 7.18 ms; "slow" = frames of 12 ms and more, mean 14.8 ms.
"Path" = on the critical path (FrameMove, GameThread, or what the main thread itself does): only that shortens frames.
"Worker" = saves processor time, but no frame time while workers are idle.

## Verdict

Nothing found is worth moving to the card for frame time. The slow part is GameThread, 10.65 of 14.8 ms in slow
frames, and most of that is Lua, which cannot run there. The largest movable piece on the critical path is static
collision rays: 0.24 ms of 7.18, 0.35 of 14.8 (M). That is the ceiling, before the cost of upload and readback.

A compute shader for those rays was written and tested on two real levels: 314,903 answers, 0 different (M). It is
fast in large batches. It is **not connected to the game**, because sight rays already run on workers and a cheaper
walk on the processor (`sight_rays`, built) removes more than half of their cost with no delay and no card.

Late answers do not change this for visibility: the question is not whether an answer may be late but what
the frame draws. They do help NPC sight, which is why that was the candidate tested.

## Where the main thread waits, by frame length (M)

| frame | share of frames | GameThread busy | main waits for it | main waits in Render |
|---|---|---|---|---|
| under 5 ms | 31 % | 2.03 | 0.35 | 1.21 |
| 5 to 6.3 | 19 % | 3.50 | 1.02 | 1.23 |
| 6.3 to 8 | 19 % | 5.11 | 2.39 | 1.26 |
| 8 to 12 | 22 % | 7.06 | 4.49 | 1.33 |
| over 12 | 9 % | 10.68 | 8.69 | 1.43 |

The longer the frame, the more it is GameThread alone. Work taken off the renderer mostly turns into waiting.

## Candidates, ranked

Times in ms per frame, all frames / slow frames, 52 NPCs (M). 200 NPCs is E.

| # | Candidate | Now | Where | 200 NPCs and growth | Up / back | May be late | Verdict |
|---|---|---|---|---|---|---|---|
| 1 | Sound occlusion rays, static mesh | 0.156 / 0.205 | path, GameThread | with sounds, not NPC pairs | ray / hit | yes, it is smoothed | best client of a ray shader, but small; sound is another branch |
| 2 | NPC sight rays, static mesh | 0.15 to 0.2 (E) | worker | 3 to 5, with pairs | 32 B / 8 B a ray | one NPC turn | shader tested, exact; no frame time. `sight_rays` instead |
| 3 | Fire rays, static mesh | 0.044 / 0.079 (all of can_kill: 0.12 / 0.20) | path, main | 0.5 / 0.8 for all, linear | as above | no: decides whether to shoot past a friend | `mt_fire_rays` and `sight_rays` |
| 4 | Sky rays for object lighting | 0.029 / 0.033 | path, main | 0.12 to 0.15, linear | ray / bit | yes, it is smoothed | possible, too small alone |
| 5 | Particle vertices | 0.131 / 0.218 | main | with effects | particle state / none | no | input is about as large as output; workers do it on draw-sound |
| 6 | Particle movement | off the main thread | worker | with effects | all state both ways | no: count and end of life steer the game | no |
| 7 | Particle sorting | not separable in the profile | main | with effects | positions / order | visible errors | no |
| 8 | Wallmarks, with characters | 0.074 / 0.087 | main | with marks | skinned triangles | no | draw-sound works on it |
| 9 | Bone matrices | 0.039 / 0.049 main, 0.009 GameThread | path | linear | keys / matrices | no: hits, weapons, sight points read them in the same frame | no |
| 10 | Skinning | on the card already; software above 77 bones (R) | | | | | done |
| 11 | Occlusion culling (HOM) | main waits 0.069 / 0.087 | worker | little | boxes / bits | late = things pop in | no: 64 x 64 image, already on a worker |
| 12 | Object, sector and static visibility | main waits 1.08 / 1.26 | worker, main waits | with scene and objects | boxes / lists | late = things pop in | no: the processor still needs the list to issue the draw calls |
| 13 | Light culling, objects per light | 0.055 / 0.123 | main | with lights x objects | boxes / lists | shadows pop in | no: same reason |
| 14 | View cone query of NPCs | 0.134 / 0.256 | path, GameThread | linear or worse | objects / lists | yes | no: tree walk with virtual tests per object; `mt_npc_gather` |
| 15 | Moving obstacles around NPCs | 0.096 / 0.103 | path, main | linear or worse | boxes / lists | no | `mt_npc_gather` |
| 16 | Rain, weather | rain 0.002; environment 0.323 / 0.541, mostly Lua | main | none | | | nothing to move |
| 17 | Path search, cover evaluation | no separate cost seen; samples named "smart_cover" are Lua planners | | with NPCs | | path wanted in the same turn | no: each step depends on the last |
| 18 | Grass | 0.01 to 0.05 left | | | | | decided earlier, PLAN.md |

Number 12 is the only large one. A renderer driven by the card (indirect drawing, one material table) would be needed;
the shader files that mods replace bind textures and constants per draw call, so it would not work with them (E).

Mods that replace shaders: rays (1 to 4) use a file of their own and touch no existing shader. 5 to 9 would have to
feed the present vertex formats, or every replaced particle and model shader breaks.

### How the estimates were made

- Sight rays, 52 NPCs: 20 rays a pass x 52 / 0.2 s = 5,200 a second, 37 a frame at 139 fps, 4 to 5 us each.
- 200 NPCs: 80 x 200 / 0.25 s = 64,000 a second, 800 a frame at 80 fps, 4 to 6 us each. Assumes that the rays of
  an NPC grow with the number of others in view. If all fight in one place it is more.
- Fire rays: linear in armed NPCs.

## The ray test (M)

`tests/gpu_rays/run.sh`: engine code built with g++, one core of a Ryzen 9 5900X, against the shader on an RTX 4070
SUPER through Vulkan. The machine was doing other work, so times vary between runs; compare within a run. Card
time is the shader only, without upload, readback and driver. People stand at random on the AI map, within sight range.

| level | people | rays | full ray, us each | sight_rays, us each | card, us for the batch |
|---|---|---|---|---|---|
| Escape | 12 | 132 | 2.8 to 4.6 | 1.9 to 3.1 | 105 to 149 |
| Escape | 52 | 2,652 | 3.7 to 3.9 | 2.1 to 2.4 | 217 to 306 |
| Escape | 200 | 39,800 | 4.1 to 11.9 | 2.0 to 3.8 | 327 to 5,618 |
| Pripyat | 12 | 132 | 6.1 to 13.7 | 3.5 to 5.5 | 162 to 301 |
| Pripyat | 52 | 2,652 | 6.1 to 9.5 | 3.5 to 4.4 | 259 to 325 |
| Pripyat | 200 | 39,800 | 12.1 to 14.5 | 4.0 to 5.6 | 3,885 to 9,169 |

Mean of all rays: Escape 6.59 to 2.93 us (2.2 times less), Pripyat 11.86 to 4.42 us (2.7 times less).
Differences: 0 of 314,903 for the shader (blocked or not), 0 for `sight_rays` (every hit up to the first opaque one).
Card memory: 153 MB on Escape, 134 MB on Pripyat, prepared in 60 to 96 ms on one core.

A game frame has tens to hundreds of such rays, not thousands. At 132 the card needs 0.1 to 0.3 ms and the processor
0.25 to 0.7 ms on a worker. The break is in favour of the card only in batches the game does not have yet.

## Built: `sight_rays` (0 = off, default; 1 = on; 2 = on and compared)

Used by NPC sight (worker), fire rays and the crosshair (critical path). The old ray collects every surface up to its
end, also behind a wall. The new one goes to the nearer half first and ends at the nearest surface that lets nothing
through, where the callbacks end anyway. Same answers in the same turn. It needs no new thread and no join.

Critical path share: 0.064 / 0.115 ms (fire and crosshair, static part, M). With the saving of the test that is 0.03 to
0.04 / 0.06 to 0.07 ms (E). The rest is worker time.

## If the card should take rays later

Worth it only with a client on the critical path or thousands of rays a frame. Design, from the code (R), not built:

1. Threads put rays into a batch and keep a ticket. An answer is ready, pending or lost; lost or late means the processor traces.
2. Main thread only, immediate context only, once a frame in `CRender::Render` after `wait_main_calculation`: read the oldest
   staging buffer with `D3D11_MAP_FLAG_DO_NOT_WAIT`, then upload, dispatch and copy the next batch. Recorders on
   deferred contexts never touch it. The compute state cached in RCache must be reset afterwards.
3. Mesh buffers are made on a worker at level load; level change, device reset and exit make all tickets lost.
4. The shader is a new file, `r3\gpu_sight_rays.cs`. Missing or not compiling: a log line and the processor path.
5. Moving objects stay on the processor. A sight answer is then one NPC turn old.
