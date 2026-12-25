# Added on 25 December 2026: this report was written for version 1.0 (build final11) before the first test on Windows. Newer: README.md and windows-tests.txt.

# X-Ray multi-core engine: report

Updated 2026-12-24. Every number is labelled: **measured** (by us, on this PC), **estimated** (from reading code), or **others'** (reported by someone else, not checked).

## Summary on one page (state: 24 December, night; the release is build final11)

Marks used from here on: [M] measured here, with the number of runs; [E] estimated; [C] calculated from measured values; [PENDING] was not done. All fights: full GAMMA (590 mod folders), Cordon, 30 s, player alive, under Linux with Proton. Not tested on Windows.

**Release build:** engine branch `xray-mt/final11` (`9cf31cf1`), add-on `fa94dee`, built clean (all 336,052 functions compiled). It is `final5` (eight switches on by default: `ai_visible_native`, `ai_planner_answers`, `mt_hearing_ahead`, `sight_rays`, `mt_bones_no_wait`, `r2_mt_wallmarks`, `r2_mt_calculate_lights`, `r2_mt_particle_vertices`) and the repairs of the last evening, see "The last evening: final5 to final11" at the end. The eight were measured together inside the same fight: 160 NPCs, 3 fights, 30 pairs, 12.80 ms (78.1 fps) off, 10.52 ms (95.1 fps) on, -2.29 +-0.28 ms [M]. The share of each one is not known.

| Fight | Before: GAMMA's own engine | Now: our engine + add-on | Target | Release candidate |
|---|---|---|---|---|
| 52 NPCs (40 v 12) | 11.0 / 12.3 / 13.8 fps [M, 3 runs] | 145.9 / 139.0 / 184.9 fps [M, 3 runs, build next2] | none set | final8: 310.2 / 309.4 / 302.0 [M, 3 runs] |
| 100 NPCs | 6.8 / 6.9 [M, 2 runs] | 133.6 / 114.8 / 133.8, mean 127.4 [M, 3 runs, combo9] | none set | final8: 252.1 / 185.5 / 216.9, mean 218.2 [M, 3 runs] |
| 140 NPCs | not run | 85.8 / 80.5 / 79.4, mean 81.9 [M, 3 runs, combo9] | none set | final8: 124.9 / 138.4 / 142.9, mean 135.4 [M, 3 runs] |
| **160 NPCs** | 4.4 fps (slowest 1 %: 512 ms); a second run crashed [M, 1] | combo9: 51.4 / 53.8 / 53.8, mean 53.0 [M, 3]. combo13, default switches: 62.7 / 55.7 / 44.0, mean 54.1 [M, 3]. combo13, nine trial switches + marker parts: 57.2 / 69.0 / 56.1, mean 60.8 [M, 3] | **70 fps average** | final5: 104.5 / 101.8 / 85.6 / 92.2 / 105.8 / 94.9, mean 97.5 [M, 6]. final10: 105.7 / 118.2 / 99.0, mean 107.6 [M, 3]. final11: 111.3 [M, 1]. **Reached** |
| **200 NPCs** | 3.1 / 2.6 [M, 2 runs]; 2.1 [M, 1 earlier run] | combo9: 35.6 / 38.3 [M, 2]. combo11, default switches: 39.1 / 43.1 / 35.5, mean 39.2 [M, 3]. combo11, eight trial switches: 46.1 / 54.3 / 52.5, mean 51.0 [M, 3] | **stable 40 fps** | final5: 61.5 / 53.9 / 59.6 / 62.9 / 63.2, mean 60.2 [M, 5]. final8: 57.2 [M, 1]. final10: 56.5 / 58.0 / 61.0, mean 58.5 [M, 3]. final11: 58.2 [M, 1]. **Average reached, "stable" just missed** |

- **160 NPCs: the target of 70 fps is reached** in every run of final5, final10 and final11 (lowest 85.6). Slowest 1 % of frames 12 to 16 ms, priority AI never active.
- **200 NPCs: above 40 fps in every run** (lowest 53.9). Slowest 1 % of frames: final10 24 to 25 ms (40 to 42 fps), final11 26 ms (38 fps), final5 22 to 26 ms (38 fps in the two worst runs). So "stable 40" is just missed. Priority AI was needed: 47 of 150 s on final5, 44 of 90 s on final10, 15 of 30 s on final11. The wish that it does not need to act is not met at 200.
- Older series (combo9 to combo13, table above) missed both targets; the numbers stay as they were measured.
- Runs of GAMMA's own engine are few (2 or 3 per size, 78 to 208 frames each) and under Proton; on Windows it may do better. "Times faster" is therefore only a rough figure.

**Not done, and known limits:** no test on Windows, with ReShade, above 1280x720 or for several hours; the share of each of the eight switches; in one scene the ground is 9 to 21 % brighter than with GAMMA's engine (not explained); a restart of the graphics takes 33 to 42 s, GAMMA's engine 33 to 36 s.

**What did not help, failed, or was wrong (details below, in order of time)**
- Sight ahead of thinking (`ai_think_ahead`): its only test ran on a wrongly built engine that did not contain it; never measured. Off.
- Script memory cache (`lua_object_cache`), decision rules (`ai_evaluator_rules`, 3.15 against 3.16 ms), 16 instead of 8 threads for NPC movement, grass on the graphics card, drawing one frame behind, poses as a separate stage (0.03 ms at 160 [C]): no gain. Off or not built.
- Compiled engine calls (`lua_trace_engine_calls`): faster outside the game, no shorter frame in the game (median 16.19 against 16.34 ms). Off.
- Hearing ahead (`mt_hearing_ahead`): did almost nothing as first built (asked too early in 95 to 98 % of frames); changed, not yet measured again.
- Saving beside the game (`mt_save`): one fault found by review, repaired; stays off.
- Start of the frame: the hoped 4.0 ms cannot be reached; it stays near 6 ms.
- Cheap rays: the single ray job fell by 57 %, but the total work of the extra threads did not provably fall (98 / 69 and 71 / 74 ms).
- New code compared at fps of whole fights at 200 NPCs: useless for parts of a few ms (same build 36 to 51 fps).

**Largest corrected claims**
- 16:00: the build tool reused old machine code (only 9.1 % of functions compiled anew in the build examined). Every engine built before that except the first one was mixed in this way. Their speed numbers stay true for those programs; odd crashes or differences between two builds may come from the mix and not from the source. Only builds from final2 (clean) on are free of it.
- 07:02: two test engines (`think1`, probably `act1`) did not contain the code they were named after. Their results were withdrawn.
- "Saving stops the game 30 to 40 ms after the repairs" [E] was wrong: measured 82 -> 70 ms.
- "All sight answers equal" held outside the game only; in the game 15 of 1,269,632 differ (cause explained).
- The first "times GAMMA's engine" figures (gamma-d, gamma-e) were without grass on our side; repeated with grass (gamma-f).
- The first map-fix engine was built on the wrong base and was itself a mixed build; do not use `release/map-fix-DO-NOT-USE`.
- "The start of the frame can be cut to 4 ms" and the frame sums built on it were about 2 ms too good.

---

# History, in order of time

## Test setup
Ryzen 9 5900X (12 cores, 24 threads), RTX 4070 Super, 1280x720 window, Linux with GE-Proton 11-19. Plain Anomaly 1.5.3 in Cordon; `-g` builds add three GAMMA mods (Stealth Overhaul, Stealth Crash Fix, No NPC Friendly Fire). 40 stalkers stand for 15 s (calm), then fight 12 bandits for 30 s; hits are cancelled so nobody dies.

(This describes the first tests of the night, in plain Anomaly. From 02:53 on all fights are in full GAMMA, see below.)

**Limits:** the fight is different every run. The original engine alone gave 97 to 122 fps in the same fight, so one run proves little. Not yet tested: full GAMMA, real Windows, 1080p or higher, long sessions.

## All fight runs so far (measured)
p95 = 95 of 100 frames were at least this fast.

| Time | Engine | Test | Calm fps | Fight fps | Fight p95 ms | p99 | Worst | Note |
|---|---|---|---|---|---|---|---|---|
| 00:26 | base | second-try | 179.7 | 155.7 | 9 | 10 | 14 | indoors, trial |
| 00:30 | base | open-40v12 | 190.9 | 100.8 | 18 | 20 | 31 | downloads running |
| 00:32 | base-g | gamma-scripts | 182.0 | 108.8 | 19 | 23 | 64 | downloads running |
| 00:33 | research-g | gamma-scripts-all-off | 197.2 | 132.5 | 13 | 17 | 24 | downloads running |
| 00:35 | research | open-40v12-all-off | 276.9 | 171.4 | 11 | 16 | 32 | downloads running |
| 00:39 | base-g | round1-original | 182.7 | 97.1 | 19 | 22 | 30 | downloads running |
| 00:40 | research-g | round1-ours-off | 199.8 | 110.9 | 15 | 19 | 41 | downloads running |
| 00:51 | base-g | r2-1-original | 194.4 | 121.6 | 13 | 17 | 25 |  |
| 00:53 | optimize-g | r2-1-optimize-off | 221.8 | 151.7 | 10 | 13 | 16 |  |
| 00:56 | combined-g | r2-1-combined-off (old drawing) | 161.1 | 124.0 | 13 | 17 | 21 | crashed while closing (fixed) |
| 00:56 | combined-g | r2-1-combined-on, all switches | 206.6 | 121.5 | 14 | 19 | 28 |  |

## What these runs show
- The version with the optimizer fixes was 25% faster than the original in the same round (151.7 v 121.6 fps). One round only.
- The combined engine with every multi-core switch on used about 7.3 cores (measured) but was **no faster** in the fight (121.5 fps). More busy cores is not the same as more speed. The part-by-part test decides what stays on.

## Problems found and fixed
| Problem | Found by | State |
|---|---|---|
| Game crashed on every exit with the multi-core renderer (a graphics buffer released twice, upstream PR #976) | Our game test, crash dump | Fixed, `a3bdbf81`; retest pending |
| Original engine did not start under Wine (missing Microsoft thread functions) | First launch | Solved with Microsoft's own runtime files |
| Game crashed in the calm part of a test with multi-core drawing on: texture filter objects were destroyed and remade twice per frame while other cores used them. Also wasted work in the old engine | Our game test, crash dump | Fixed by keeping the objects; rebuild and retest pending |
| Script cores: 2 compile problems (wrong list type; three console commands inside a debug-only block) | MSVC build, reviewer | Fixed: `272192b0`, `e6b58c25`; rebuilding |
| Script cores: 7 bugs with `lua_workers` on (answers never expiring, some NPCs never served under load, possible crash at exit after a stuck script, unprotected clean-up, start-up race, fresh answers thrown away, two settings ignored) and one wrong example note | Independent Opus review | Being fixed, one commit and test each where testable |
| With all script-core switches off | Same review | No behaviour change found (by reading; not measured) |

## Changes and their proof
Each change and its numbers are in the sections below, in order of time; the summary in front lists what did not help.

## Added 2026-12-24, 01:20 to 01:40 (in the engine code; none of it has a speed result yet)

| Change | Branch point | Switch | Proof so far |
|---|---|---|---|
| Texture filter objects kept instead of remade twice per frame | `6d7be363` | none, always on | Before: crash in the calm part (01:25 dump). After: 3 of 3 repeats completed with no crash |
| Grass blades packed every 15 to 30 frames instead of every frame; one shared buffer | `66f1c05a` | `r2_detail_shared` (off) for the buffer | Simulated on 14 real maps, not in the game: 0.05-0.18 ms down to 0.01-0.05 ms per frame, mostly not on the main thread |
| Grass on the graphics card | not built | - | Dropped: at most 0.01-0.05 ms left to save (simulated) |
| Sampling profiler | `182a716e` | `prof_sample` (off) | Quick tests only |
| NPC update: repeated head-turn search and settings lookups removed | `36ed50eb` | none, always on, same results by design | Not measured |
| NPC update: obstacle search shared between cores or skipped, unseen NPCs updated less often | `36ed50eb` | `mt_npc_gather`, `ai_obstacle_clear_time`, `ai_unseen_update_ms` (all off) | Quick tests only |
| "Is a friend in my line of fire" answered by the engine | `36ed50eb` | example add-on | 90,000 questions outside the game: same answer as the script every time. Speed not measured |

Honest finding: most of what each NPC does per frame can not simply run side by side, because of mod scripts, physics, one shared lock and shared random numbers.

### Crash retest, engine `6d7be363`, 40 against 12 with GAMMA's slow scripts (other work was running on the PC: for stability, not speed)

| Run | Calm fps | Fight fps | Fight median ms | p95 ms | p99 ms | Crash |
|---|---|---|---|---|---|---|
| Repeat 1, snapshot and compare on | 91.7 | 81.6 | 11 | 22 | 30 | no |
| Repeat 2, same settings | 208.8 | 113.0 | 8 | 17 | 22 | no |
| Repeat 3, 8 extra script threads on | 197.4 | 95.7 | 10 | 19 | 24 | no |

Measured inside repeat 3, main thread, ms per frame: enemy script 0.67-0.76, visibility script 0.65-0.81, decision scripts 1.02-1.23, **the new NPC snapshot 1.36-1.39**. The snapshot costs about as much as the two scripts it should relieve: not good enough, being reworked. No script add-on was installed in this run, so the extra script threads had nothing to do.

## First profile of a fight, 2026-12-24 01:43 (measured, one run)

Engine `36ed50eb`, 40 against 12, GAMMA's three slow-script mods, multi-core drawing on, all other new switches off, GAMMA installing at the same time. 139.0 fps, median 6 ms, p95 14 ms, p99 19 ms, 4170 frames, about 1000 samples a second. Each sample held a thread for 0.078 ms, so real times are somewhat lower than shown.

| ms per frame | All frames | The 391 frames over 12 ms |
|---|---|---|
| Whole frame | 7.18 | 14.81 |
| Main thread working | 3.38 | 4.70 |
| **Main thread waiting for the game thread** | **2.40** | **8.51** |
| Main thread waiting for drawing helpers | 1.25 | 1.39 |
| **Game thread working (NPC thinking, scripts, sound)** | **4.77** | **10.65** |
| - of which scripts, with their memory cleanup | 2.64 | 5.93 |
| - - of which memory cleanup of scripts | 0.81 | 3.06 |
| - of which sound | 0.84 | 1.72 |

Reading: the game already uses two main threads. The game thread sets the length of slow frames; the main thread stands idle for more than half of such a frame. In a slow frame, script memory cleanup and sound together are 4.8 ms of the game thread's 10.65 ms, and neither is a decision of an NPC.

### Drawing one frame behind (calculated from the profile above, not built)

A separate render thread that draws the last frame while the game computes the next could gain at most 0.28 ms of 7.19 ms (4 %) in that fight, and 0.1 ms in frames of 10 ms and more, because object updates plus game thread are the longer chain. Put aside for now; to be calculated again for 200 NPCs.

### Two CCDs (built in, `7450e6cc`, test queued)

`mt_ccd` 1 = main and game thread on different CCDs, 2 = on the same one, 0 = off (default). `mt_game_thread` 1 = game thread of its own without a fixed place. `mt_frame_log` 1 = time table in the log every 10 s.

### First look at thread count and CCDs (NOT reliable: GAMMA was installing and agents were working; single runs, to be repeated on a quiet PC)

| Threads | Fight fps | median ms | p95 | p99 | NPC hits |
|---|---|---|---|---|---|
| 1 | 19.7 | 48 | 77 | 118 | 167 |
| 2, same CCD | 71.9 | 14 | 22 | 29 | 17 |
| 2, different CCDs | 40.4 | 23 | 41 | 58 | 192 |
| 4, same CCD | 145.4 | 6 | 12 | 17 | 46 |

Stopped here on the user's remark that the install skews such tests. Measured at that moment: the install's virtual machine used about 1.2 threads. From now on every test records what the game, the virtual machine and everything else used.

### GAMMA script add-on (`gamma-addon`, commit `79b1aa3`; not run in the game yet, so no time saved is known)

A separate mod folder; no original file is replaced. Compared with GAMMA's original scripts outside the game, with imitated engine objects: all answers and side effects equal in three runs of 1,500 random frames, repeated by the lead with the same outcome (35 s). Engine calls per question, NOT time:

| Question | Original | Add-on |
|---|---|---|
| Is this my enemy, guard squads posted | 385.9 | 22.2 |
| Is this my enemy, no guard squads | 37.4 | 20.3 |
| Can I see him | 45.9 | 7.2 |
| Is a friend in my line of fire, 40 stalkers | 323.1 | 66.1 |

The guard case depends on the random test setup. 275 enabled mods from ModDB were not available for the inventory; to be repeated on the full install. One known difference: if a listener removes others in the middle of a send, the original can lose its order, the add-on keeps it.

### What the main thread's time consists of (commit `ebd06658`, `docs/main-thread-split.md` in the engine tree)

One 30 s run, 4,171 frames, 52 NPCs, 139 fps, GAMMA installing meanwhile. The longest chain of work is 6.85 of 7.19 ms per frame.

| On the longest chain | ms per frame, average | in frames of 12 ms and more |
|---|---|---|
| Scripts, with their memory cleanup | 3.94 (57 %) | 9.44 (75 %) |
| of it memory cleanup | 1.39 | 4.92 |
| Sound | 0.84 | 1.72 |
| Engine's own NPC thinking | 0.43 | 0.79 |
| Engine's own object updates | 0.88 | not in this column |
| Object states to the server part | 0.22 | 0.26 |

(The right column covers the game thread and what follows it, not the object updates before it.)

Consequences, estimated: engine work that can still leave the chain is at most 1.56 ms, 0.72 without sound. As it is, 70 fps on average holds up to about 80 NPCs. 200 NPCs need the script load per NPC cut to about a third.

New, off, not run in the game: `mt_net_update` (object states on several threads, can gain at most 0.22 ms at 52 NPCs); fixes of the script cores' review findings; NPC snapshot rebuilt (80 to 19 microseconds per frame with stand-in objects outside the game, 1.36 to 1.39 ms measured in the game before; the new one is not measured there yet). All 20 quick tests pass on `8f9bf61b`.

### What could move to the graphics card (`docs/gpu-offload.md`, commits `b79f5b12`, `dc2bf004`)

18 candidates checked against the first profile: none makes frames shorter. The graphics card could take over at most 0.24 of 7.18 ms (0.35 of 14.8 ms in slow frames) from the longest chain, before the cost of sending data there and back. A shader for sight rays was written and checked on an RTX 4070 SUPER; it is not connected to the game.

Built instead, off by default: `sight_rays` 1, the same rays on the processor without collecting surfaces behind walls. Measured outside the game on real levels, on a busy PC:

| Level | Rays | Before, microseconds per ray | After | Different answers |
|---|---|---|---|---|
| Escape | 157,452 | 6.59 | 2.93 | 0 |
| Pripyat | 157,451 | 11.86 | 4.42 | 0 |

Expected on frame time only 0.03 to 0.07 ms (estimate): most of this work already runs beside the main thread.

### Sound off the game thread, and two drawing fixes (commits `2c83da4b`, `14396996`, `0be814dd`, `df0434f3`; merged as `11756c7d`)

| Change | Switch | Tested outside the game | Measured in the game |
|---|---|---|---|
| Sound update as its own task; neither main thread waits for it in a normal frame | `snd_mt_update`, off | 532,263 sound commands and 110,570 answers and events the same with it off and on | not yet; sound was 0.84 ms per frame on the game thread, 1.72 in slow frames |
| Smoke, fire and spark shapes prepared by other cores | `r2_mt_particle_vertices`, off | same shapes; 10,177 sprites: 346 microseconds to work out, 21 to copy | not yet; at most about 0.13 ms per frame |
| Shadows with textures not loaded yet are drawn in the safe place | always on | read only | not yet |
| NPC lighting: two threads could work out the same NPC at once | always on | read only | not yet |

Left out: bullet marks on another core (`6aa6e06a`), because only about 0.04 ms could be won. While copy, build and tests ran together, two timing tests failed once (`prof`, `script_workers`); both passed all three reruns (timing checks; about 21 jobs were competing at the time).

### Calls between the engine and scripts (branch `luabind`, commit `abc56b83`; under review, not merged)

Same results in all tests of its author. Nanoseconds per call on Linux, outside the game, on a busy PC, three runs agreeing closely:

| Call | Before | After |
|---|---|---|
| Read a value of an object | 84 | 36 |
| Method without arguments | 75 | 33 |
| Method, 3 arguments | 94 | 48 |
| Method with several versions, by position | 268 | 111 |
| Returning an object | 120 | 69 |
| Constant such as a class number | 65 | 24 |
| Engine asks an NPC decision script | 106 | 73 |
| Engine calls a script with 2 objects | 105 | 99 |

Also found: LuaJIT's compiler forgot which functions it cannot compile and tried again about once in 73 such calls; with more memory for that, attempts fell from 548,000 to 17,125 in the first round of 40 million calls and 2,727 in the fifth. Expected in the game: 0.3 to 0.5 ms per frame at 52 NPCs (estimate, unproven).

### Script memory cleanup (branch `lua-gc`, last commit `6b3f2caa`; not yet compiled for Windows or run in the game)

The scripts' garbage took 0.8 ms of an average frame and 3.1 ms of a slow one. Results outside the game, Linux, busy PC, ranges of 5 alternating runs; 100,000 or 1,000,000 live script objects:

| Load | Longest frame before | Always-on part | Plus `lua_object_cache` (off) |
|---|---|---|---|
| 52 NPCs, 100,000 objects | 15.4 to 28.3 ms | 1.7 to 3.9 ms | 1.1 to 2.0 ms |
| 52 NPCs, 1,000,000 objects | 58 to 85 ms | 3.6 to 6.2 ms | 2.6 to 5.2 ms |
| 200 NPCs, 1,000,000 objects | 162 to 220 ms | 12.0 to 15.8 ms | 7.0 to 9.9 ms |

Garbage per frame at 52 NPCs: 185 KB before, 174 KB with the always-on part, 86 KB with `lua_object_cache`.

`lua_gc_pace` (off) moves the cleanup behind the frame's last script call. One run per load, always-on part on both sides:

| Load | Cleanup inside scripts, before and after | Slowest 1% of frames, before and after | Peak script memory |
|---|---|---|---|
| 52 NPCs, 100,000 objects | 463 to 0 microseconds | 4.5 to 1.6 ms | 14 to 37 MB |
| 200 NPCs, 100,000 objects | 1829 to 0 | 15.8 to 5.9 ms | 19 to 44 MB |
| 200 NPCs, 1,000,000 objects (overload) | 4326 to 955 | no gain: worst frame 45.6 to 46.4 ms | 143 to 170 MB |

The overload case failed the test's own limit (22% left, 20% allowed). `lua_object_cache` stays off for now because scripts can notice it. How many live objects full GAMMA has is not known yet; `ai_counters 1` will show it.

### First starts of the full GAMMA install (24 December)

Full GAMMA is now set up here: 590 mods, 62,806 files, every file's size compared with the installation (4 files without use in the game are missing).

| Start | What stopped it | Whose fault | State |
|---|---|---|---|
| 1 | Wine's shader compiler never finished one of GAMMA's shaders | Linux test setup | Microsoft's own compiler used |
| 2 | Wine cannot read textures in the newer BC7 format | Linux test setup | Microsoft's own library used |
| 3 | Crash at start in our script threads: the Windows compiler produced a wrong address | our engine | fixed (`8161e324`) |
| 4 | Grass shaders of GAMMA's mods do not fit the engine since the developers' change of 17 December | engine developers' newest version | being fixed, both formats will work |

### GAMMA script add-on, per-NPC scripts (counts outside the game, no time measured; answers equal to the originals)

| Script, per question | Calls into the engine | Engine objects made |
|---|---|---|
| State manager, one NPC update | 305 to 136 | 50.3 to 8.5 |
| Wounded check | 50.8 to 18.3 | 4.1 to 1.9 |
| Danger | 15.8 to 8.9 | 5.4 to 1.7 |
| Meeting | 13.0 to 7.4 | 3.7 to 0.4 |
| Heard sound | 19.4 to 2.6 | 1.1 to 0.4 |

### Review of the faster script calls
Another agent loaded 1,682 real mod scripts in the old and the new version: output identical to the byte. It found and fixed 4 faults, 2 of them older than our work.

### First fight in full GAMMA on our engine (`8161e324`, 24 December 02:53, one run, helpers working in the background: 3.5 threads)

40 stalkers against 12 bandits, GAMMA's own settings at 1280x720, grass not drawn correctly yet, all optional parts off:

| Scene | Average fps | Middle frame | Slowest 5% | Slowest 1% |
|---|---|---|---|---|
| Calm | 143.1 | 6 ms | 12 ms | 18 ms |
| Fight | **31.8** | 27 ms | 79 ms | 103 ms |

Where the time goes in the heaviest stretch of that fight (187 frames, engine counters):

| Work | Calls per frame | ms per frame | Microseconds per call |
|---|---|---|---|
| "Is this my enemy?" script | 186.6 | **18.33** | 98 |
| NPC decision scripts | 528.7 | 3.42 | 6.5 |
| "Can I see him?" script | 169.6 | 2.67 | 15.7 |
| All objects' updates (NPC part 1.01) | 1 | 1.82 | |
| Planning | 7.3 | 0.71 | 97 |

This is the slowdown from the user's own PC (28, 7 and 4 ms there), reproduced here. Plain Anomaly with only three GAMMA mods had 0.7 ms for the enemy script: the cost comes from the full mod list.

### First comparison in full GAMMA (series gamma-a, 24 December, one run each; NOT a fair comparison, see below)

| Engine | Calm fps | Fight fps | Slowest 5% / 1% in the fight | Hits in the fight |
|---|---|---|---|---|
| GAMMA's own engine | 39.4 | 16.7 | 122 / 147 ms | 301 |
| Ours (`8161e324`), optional parts off | 202.5 | 86.4 | 42 / 75 ms | 308 |
| Ours with the script add-on | 284.8 | 147.1 | 15 / 22 ms | 179 |

Why these numbers do not count yet:
- On GAMMA's engine all 40 NPCs already had an enemy in the "calm" part (116 hits); on ours none had. Our own engine had such a run too, earlier: 31.8 fps in the fight. So the same engine gives 32 or 86 fps depending on how the fight goes.
- The add-on had left its most important part, the enemy check, switched off: it did not recognise GAMMA's script, because the engine rewrites some scripts while loading them. Its fight was also lighter: 16 enemy questions per frame against 70.

Done about it: other NPCs within 200 m are now removed during the test, god mode is on for the player, the player's state is in every result, and each engine gets three alternating rounds.

### The player died in the test fights, fixed (24 December, 03:20)

- Cause: the console command `g_god` does not exist in a normal start, and GAMMA's damage mod (`grok_actor_damage_balancer`) lowers the health itself, past the hit protection the test had.
- Fix (in the test only, not in the engine): the engine's question before each hit on the player is answered "no"; health, bleeding, radiation and hunger are reset every frame; a run in which the player dies stops and is marked INVALID.
- Check, one run, engine `7338a668`, 40 against 12: player alive, lowest health 1.00, 23 hits stopped; calm 256.3 fps, fight **37.9 fps** (slowest 1%: 74 ms).
- The same engine had 76.8 fps in the run in which the player died. That run, and every earlier GAMMA fight (the player's state was not recorded), is not used for comparisons.
- The desktop's Xwayland crashed at 03:08:35 when a test game closed, and GNOME froze. Tests now run on their own invisible desktop; the frozen one uses one core all the time.

### Profile of the full GAMMA fight with a living player (24 December 03:23, engine `7338a668`, one run, optional parts off)

40 against 12, 33.4 fps on average, 999 frames. The 669 frames longer than 20 ms, ms per frame:

| Work on the game thread | ms | Share |
|---|---|---|
| Whole game thread | 33.2 | 100 % |
| NPC thinking (scheduler) | 16.7 | 50 % |
| **Sound** | **10.9** | **33 %** |
| of that: opening and unpacking sound files | 8.3 | 25 % |
| NPCs hearing sounds | 4.9 | 15 % |

Inside these, spread over several rows: the enemy question 8.5 ms (asked while looking, while hearing and by the squad's leader), script memory cleanup 6.0 ms. The main thread waits 29.6 ms of 37.5 ms for the game thread. Opening files may cost more under Linux than under Windows; not measured.

### Script add-on, version for the full install (`c00a714`), outside the game

- One enemy question: 33.8 → 5.4 microseconds, 150 → 14 engine calls (Linux, script work real, engine calls cheap stand-ins). In the game the original took 98; not measured there yet.
- 15.7 of the 33.8 microseconds were one deep copy of the companions mod's settings (87 tables) for every question.
- 36,000 enemy questions compared with the original scripts in the full-install set: no difference. The lead repeated a shorter run: all equal.
- Not run by any test: 9 places, mostly exits that hand over to the original script (listed in PLAN.md).

### Sound on other threads: now on by default (series gamma-d, 24 December 03:25 to 03:41)

Full GAMMA, 40 against 12, player alive in all nine runs, 30 s each, order changed every round; helpers in the background used 4 to 8 threads:

| Engine | Fight 1 | Fight 2 | Fight 3 | Average | Slowest 5% (average) | Slowest 1% (average) |
|---|---|---|---|---|---|---|
| GAMMA's own engine | 11.1 | 11.7 | 13.0 | **11.9 fps** | 122 ms | 142 ms |
| Ours (`7338a668`), sound as before | 37.0 | 64.2 | 40.9 | **47.4 fps** | 47 ms | 62 ms |
| Ours, `snd_mt_update 1` | 79.3 | 94.6 | 88.9 | **87.6 fps** | 23 ms | 31 ms |

- Compared with GAMMA's own engine: 7.3 times the frame rate. Threaded sound alone: 1.85 times.
- Measured under Linux. The part saved is mostly opening files, which may cost less under Windows, so the gain there can be smaller for all three rows. Not measured.

### Script add-on in full GAMMA (series gamma-e, 24 December 03:42 to 03:51)

Same engine (`7338a668`) with threaded sound in all six fights, 40 against 12, player alive every time, order changed every round, 6 to 7 threads used by helpers:

| | Fight 1 | Fight 2 | Fight 3 | Average | Slowest 5% (average) | Slowest 1% (average) | Hits |
|---|---|---|---|---|---|---|---|
| Without the add-on | 92.4 | 106.0 | 82.2 | **93.5 fps** | 22 ms | 30 ms | 303 / 233 / 307 |
| With the add-on (`c00a714`) | 181.1 | 169.0 | 197.6 | **182.6 fps** | 9 ms | 11 ms | 221 / 277 / 298 |

All 14 parts of the add-on were active, nothing left alone.

### Save, load, pause, level change with threaded sound and the add-on (24 December 03:53, engine `7338a668`, one run)

Fight, save, load that save, pause menu, `snd_mt_update` off and on again, change from Cordon to Garbage, quit: no crash, player alive. The same 1041 ms sound was timed four times: 1048, 1058, 1055, 1046 ms (after loading, switched off, switched on, after the level change). Not checked: how voices, music and gunfire sound to a person.

### Correction: no grass in our earlier GAMMA fights (24 December 04:00)

The pictures of our engine in full GAMMA before build `60edb5ad` show no grass (workaround for the shader clash). So the series gamma-d and gamma-e compared our engine without grass with GAMMA's own engine, whose grass was not checked. Comparisons between our own versions (sound, add-on) are not affected: neither side drew grass. Build `60edb5ad` draws it: size, colour and position look right in a picture; wind, bending, fade-in and shadows not yet judged. First calm run with grass: 247.8 fps, without grass 237.6 to 252.7. The fight against GAMMA's engine is repeated with grass on both sides.

### How many NPCs: 52, 100, 200 (24 December 04:00 to 04:05, engine `60edb5ad`, add-on, grass drawn, one run each)

Full GAMMA, 30 s, player alive, about 5 threads used by other work:

| NPCs (friends against enemies) | Calm fps | Fight fps | Slowest 5% | Slowest 1% | Hits |
|---|---|---|---|---|---|
| 52 (40 against 12) | 247.8 | **183.1** | 9 ms | 11 ms | 398 |
| 100 (76 against 24) | 161.2 | **69.6** | 24 ms | 30 ms | 830 |
| 200 (150 against 50) | 76.3 | **14.6** | 115 ms | 136 ms | 1014 |

Twice the NPCs cost 2.6 times the frame time from 52 to 100 (5.5 to 14.4 ms) and 4.8 times from 100 to 200 (14.4 to 68.5 ms): something grows with the number of pairs, not of NPCs. A first profile at 200 is not used: the game was paused and no NPCs were present; such runs are now marked INVALID.

### What the time goes to with 200 NPCs (profile 24 December 04:07, engine `60edb5ad`, add-on, 150 against 50, one run, 12.3 fps, frames 81.0 ms)

The game thread works 68.7 ms of each frame, and the main thread waits 57.1 ms.

| Game thread | ms per frame |
|---|---|
| NPCs hearing sounds, in the engine and its scripts (`feel_sound_new`) | 27.3 |
| of it: scripts called for "hits" of 0 damage, one per heard shot, thrown away by the scripts' first line | 11.2 |
| The scripts' own hearing callbacks (`process_sound_callbacks`) | 23.4 |
| All hearing together | **50.7** |
| Script memory cleanup, spread over all of the above | 20.7 |

Changes made for this: `npc:skip_zero_hits` (`4f4f3b7e`) and `npc:set_script_sound_filter` in the engine, not compiled with Microsoft's compiler yet and not measured in the game.

### Fights with grass: GAMMA's engine, ours, multi-core drawing on and off (series gamma-f, 24 December 04:09 to 04:23)

Full GAMMA, 40 against 12, player alive in every fight, engine `60edb5ad` with the add-on. Two agents were writing code meanwhile (4 to 7 threads used by everything but the VM, the game included).

| | Round 1 | Round 2 | Round 3 | Fight average | Calm average | Slowest 1% (average) |
|---|---|---|---|---|---|---|
| GAMMA's own engine | 11.0 (run after round 3; skipped in round 1 by a queue mistake) | 12.3 | 13.8 | **12.4 fps** | 152 (2 runs) | 145 ms |
| Ours, `r2_mt_render 1` (default) | 145.9 | 139.0 | 184.9 | **156.6 fps** | 251 | 12 ms |
| Ours, `r2_mt_render 0` | 138.9 | 137.8 | 114.0 | 130.2 fps | 188 | 12 ms |

Multi-core drawing was ahead in all three rounds in the fight, twice only by 5% and 1%, and in calm scenes by 30%, 15% and 64%. It stays on.

Ours against GAMMA's engine: 156.6 / 12.37 = **12.7 times** in this fight. Pictures of both show the same scene with the same grass (`docs/pictures/grass-ours.png`, `grass-gamma-engine.png`). This replaces the earlier comparison (182.6 / 11.9), in which our engine drew no grass.

### Script memory cleanup switches with 200 NPCs (series gamma-g, 24 December 04:26 to 04:33, one round, then stopped)

Engine `60edb5ad`, add-on, 150 against 50, player alive:

| Switches | Fight fps | Slowest 5% | Slowest 1% |
|---|---|---|---|
| none | 14.9 | 107 ms | 128 ms |
| `lua_gc_pace 1` | 16.0 | 107 ms | 122 ms |
| `lua_object_cache 1` | 14.7 | 107 ms | 127 ms |
| both and `lua_use_functor_cache 1` | 15.8 | 92 ms | 111 ms |

At most 7% and one run each: no proof, all stay off. Stopped early, because the calls that make the garbage are being removed; `lua_gc_pace` is tested again after that.

### Hearing in the engine, 200 NPCs (series gamma-h, 24 December 04:42 to 04:59)

150 against 50, same add-on, player alive in all nine fights. An agent was running tests on 2 to 4 cores in most of them.

| Engine | Round 1 | Round 2 | Round 3 | Average | Slowest 1% (average) |
|---|---|---|---|---|---|
| Before (`60edb5ad`) | 14.6 | 13.4 | 13.1 | 13.7 fps | 148 ms |
| New (`1c9915a8`) | 15.4 | 14.1 | 15.0 | **14.8 fps** | 137 ms |
| New, `mt_hearing 1` | 14.9 | 15.6 | 15.6 | 15.4 fps | 127 ms |

The always-on lookups: ahead in all three rounds, 8% on average (5.5 ms of a 73 ms frame). `mt_hearing`: ahead in two rounds of three, 4% on average: not proven, stays off, repeated after the script filters.

### Sound and hit filters in the scripts, 200 NPCs (series gamma-i, 24 December 05:00 to 05:11)

Engine `1c9915a8`, 150 against 50, player alive in all six fights, all parts of the add-on active:

| Add-on | Round 1 | Round 2 | Round 3 | Average | Slowest 5% | Slowest 1% | Hits per fight |
|---|---|---|---|---|---|---|---|
| Without the filters | 15.5 | 15.3 | 14.8 | 15.2 fps | 110 ms | 132 ms | 1054 / 1056 / 1062 |
| With the filters (`1f44f22`) | 14.6 | 18.4 | 14.6 | 15.9 fps | 94 ms | 112 ms | 1389 / 1462 / 1448 |

NOT proven: ahead in one round of three on average fps. The slowest frames were shorter in every round, and the NPCs landed 35% more hits, so the fights were heavier with the filters. Why is open until the profile.
A first profile with the filters was invalid (game came up paused, no NPCs).

### NPC thinking counted, 200 NPCs (series gamma-j, 24 December 05:16 to 05:30)

Engine `1c9915a8`, 150 against 50, player alive, two rounds. "Thoughts" are scheduler updates per NPC and second. Priority AI was active all the time in every fight.

| Setting | Fight fps | Slowest 1% | Thoughts | Hits |
|---|---|---|---|---|
| Without the sound and hit filters | 14.0 / 14.4 | 131 / 151 ms | 0.62 / 0.74 | 1027 / 1163 |
| With the filters | 15.4 / 15.0 | 109 / 112 ms | **2.58 / 2.63** | 1484 / 1691 |
| Filters, `ai_priority_target_ms 14` | **25.5 / 27.2** | 71 / 63 ms | 1.52 / 1.72 | 1538 / 1312 |
| the same, `mt_hearing 1`, `g_heard_enemy_answer_ms 1000` | invalid (paused, no NPCs) / 27.7 | 65 ms | 1.58 | 1752 |

An agent used the graphics card for up to 12 s somewhere between 05:00 and 05:45, so single runs may be slightly disturbed.
The filters: 3.8 times as many thoughts at slightly higher fps, in both rounds. They are now part of the add-on (`1f44f22`).
With thinking limited for 70 fps: 1.7 times the fps, and still 2.4 times as many thoughts as without the filters. The limit changes how often NPCs think, so it is a choice, not a free gain.

### Raised map limits, first game start (24 December, 05:41)

Built after three rounds of compile fixes (7, then 1, then 0 errors). The first start of a new game stopped at once, twice of two: a player record sent an object id that had never been given a value. With 16 bits that was always a number that fits; the new check for the largest id refused it. Every id now starts with a defined value (`011bcbbb`). Repeat pending.

### Cheaper NPC thinking, first series, 200 NPCs (gamma-k, 24 December 05:52 to 06:08): no verdict

| Engine | Round 1 | Round 2 | Round 3 |
|---|---|---|---|
| Before (`next3`, filters) | invalid (9.6) | 18.1 fps | invalid (9.4) |
| New thinking (`think1`) | 19.1 | 17.2 | **crashed** |
| the same, vision ahead on several cores | 16.5 | 17.0 | 15.5 |

Invalid: the game had been paused at the start. (First explained with the window focus; that was wrong. A GAMMA script used an NPC the test had just removed, and GAMMA answers that with a save, a dialog and a pause.) Vision ahead on several cores was slower in both rounds that can be compared and stays off.
The crash: a drawing thread computed a skeleton for the sun shadows and met an animation without frames. Likely cause: the game thread changes animations without the lock the drawing threads use. That gap is in the original code as well. Being fixed.
The second game check of the raised map limits did not count either: the test copy still held the older engine.

### Moving and shooting on several cores, 200 NPCs (gamma-l, 24 December 06:15 to 06:30): no proven gain

| Switches | Round 1 | Round 2 | Round 3 | Mean |
|---|---|---|---|---|
| off | 16.5 fps | 15.2 | 16.2 | 16.0 |
| rays and obstacles (`mt_fire_rays`, `mt_npc_gather`) | 17.2 | 17.5 | crashed | 17.4 of two |
| all (`mt_npc_act 1`) | 23.6 | 14.0 | 16.2 | 17.9 |

The 23.6 of the first round did not repeat. The crash came from a GAMMA script (Dynamic Anomalies) that used an NPC which was gone already.

### Cheaper NPC thinking, repeated, 200 NPCs (gamma-m, 24 December 06:34 to 06:45): no gain

| Engine | Round 1 | Round 2 | Round 3 | Mean fps | NPC updates per second |
|---|---|---|---|---|---|
| Before (`next3`, filters) | 14.8 | 19.1 | 17.7 | 17.2 | 547 |
| New thinking (`think1`) | 16.6 | 17.2 | 16.0 | 16.6 | 557 |

All six runs valid, player alive. The difference is smaller than the swing between rounds.

### CORRECTION, 24 December 07:02: two test engines were built wrongly

My build script could mix the code of two versions. The engine called `think1` did not contain the new thinking code at all, and `act1` may have been mixed.

- Withdrawn: "cheaper thinking brings no gain" (gamma-k, gamma-m) and the first multi-core moving and shooting fights (gamma-l). Those runs say nothing about the new code.
- The animation crash of `think1` may have come from the mix. The race found in the code is real and stays fixed.
- Still valid: `next3`, `ids1` and `combo1` were complete builds. (Corrected 16:00: complete for the compiler only; see "The build fault of 24 December, 16:00" near the end.)
- Fixed: every build now compiles everything again.

### First profiles of the combined engine (200 NPCs, 30 s, one run each, player alive)

| | Game thread, ms per frame | Average fps | NPC hits |
|---|---|---|---|
| Before (`next3`, filters) | 54.8 | 14.1 | 1671 |
| Combined engine, new switches off | 49.1 | 16.1 | 1531 |
| Moving, shooting and hearing on several cores | 36.9 | 20.7 | 1680 |

One run each: a repeat is queued.

### PROVEN: moving, shooting and hearing on several cores (24 December, 06:54 to 07:18)

200 NPCs (150 against 50), full GAMMA, 30 s each, complete builds, player alive in every run. Both switches together (`mt_npc_act`, `mt_hearing`), now on by default.

| Pair | Game thread, off | Game thread, on | Fps off | Fps on |
|---|---|---|---|---|
| 1 | 49.1 ms | 36.9 ms | 16.1 | 20.7 |
| 2 | 48.0 ms | 36.4 ms | 16.7 | 21.8 |
| 3 | 49.4 ms | 40.2 ms | 15.8 | 19.4 |
| Mean | 48.8 ms | 37.8 ms (-23 %) | 16.2 | 20.6 (+27 %) |

NPC decisions per second stayed the same (2.76 to 2.88 per NPC with it off, 2.86 to 2.88 with it on). The two switches were not measured apart.

### Old engine again, for comparison (24 December, 07:22)

next3 with the same scripts, 200 NPCs, two runs: game thread 54.5 and 51.6 ms, 14.5 and 15.1 fps. With the first run (54.8 ms, 14.1 fps) the mean is 53.6 ms and 14.6 fps. The combined engine with moving, shooting and hearing on several cores: 37.8 ms and 20.6 fps (three runs), 29 % less and 41 % more.

### Large object ids: second game check (24 December, 07:31)

- Normal ids: fight, save, load, level change and exit without a fault.
- Ids beyond 65,535: the fight and the save went through, then a crash. Cause: an NPC lost the weapon in use, and its next action was looked up behind the end of the list. In the same run scripts wrote 0 in place of 529 large ids into the save. Both corrected, tested outside the game only so far.

### Why the two script features did nothing or failed in the game (24 December, 07:45)

- "Is this my enemy?" answered by the engine: never happened in any earlier run. One more GAMMA script (psy damage) listens to that question, and the add-on did not know it, so it always left the question to the scripts. Earlier runs named "zones" say nothing about this feature.
- "Can I see him?" on extra threads: could switch itself off when the renderer compiled a shader with a script at the wrong moment. A test shows the same error message with the old code.
- Both corrected and tested outside the game; three rounds in the game are queued.

### Moving, shooting and hearing on several cores in smaller fights (24 December, 07:45 to 08:07)

Full GAMMA, 30 s each, player alive in every run, other work on the PC at the same time.

| NPCs | Round | Fps off | Fps on | Longest frame off | Longest frame on |
|---|---|---|---|---|---|
| 100 | 1 | 56.4 | 77.0 | 47 ms | 230 ms |
| 100 | 2 | 82.0 | 108.1 | 45 ms | 76 ms |
| 100 | 3 | 85.6 | 97.8 | 36 ms | 34 ms |
| 100 | Mean | 74.7 | 94.3 (+26 %) | | |
| 52 | 1 | 177.5 | 178.4 | 162 ms | 115 ms |
| 52 | 2 | 168.3 | 180.3 | 143 ms | 96 ms |
| 52 | 3 | 169.9 | 167.7 | 26 ms | 27 ms |
| 52 | Mean | 171.9 | 175.5 (+2 %, within the spread) | | |

Long single frames occur with and without the switches (up to 162 ms without).

### Large object ids: passed in the game (24 December, 08:11 to 08:16)

Every new object got an id beyond 65,535. Two runs, both complete: 40 against 12 fight, save, load, menu, sounds, level change, exit. Script writes refused: 0 (529 in the run before the fix). Not tested yet: a map that really has more than 65,535 objects, more than 65,535 travel points in the game, and saves exchanged with other engines (queued).

### "Is this my enemy" answered by the engine (24 December, 08:20 to 08:43, build combo4, 150 v 50)

Full GAMMA, player alive, one run per cell. Measured.

| Round | Off: game thread / fps | Zones | Zones + sight script on its own threads |
|---|---|---|---|
| 1 | 33.3 ms / 22.9 | 30.6 / 23.6 | 22.6 / 31.2 |
| 2 | 36.4 / 21.8 | 24.8 / 30.1 | 30.1 / 22.8 |
| 3 | 42.4 / 17.9 | 29.1 / 24.1 | 24.5 / 27.6 |
| Mean | 37.4 / 20.9 | 28.2 / 25.9 | 25.7 / 27.2 |

- Zones: faster in 3 of 3, game thread -25 %, fps +24 %. In the counting run the engine answered 98.9 % of the questions. The enemy script fell from 7.3 to 1.4 ms. On by default (add-on `enemy_zones`, b9fd5db). Equality test: all equal.
- Sight script on its own threads (`lua_lanes`): its own cost fell in 3 of 3 (2.5 to 1.0 ms), the whole game thread only in 2 of 3. Not proven, stays off; three more rounds and an in-game comparison of its answers are queued.
- `level.scheduler_flush` stayed on while loading and kept priority AI off; the engine ends it after 20 s now.

### Script memory cleanup on another core (24 December, 08:46 to 09:10, build combo5, 150 v 50)

Measured, one run per cell, zones and `lua_lanes 1` on in all of them.

| Round | Old: fps / 99 % / longest / thoughts per NPC and s | `lua_gc_pace 2` | `lua_gc_pace 2` + `lua_object_cache 1` |
|---|---|---|---|
| 1 | 31.0 / 55 / 67 ms / 2.94 | 32.9 / 43 / 56 / 3.32 | 32.9 / 51 / 66 / 3.93 |
| 2 | 32.2 / 47 / 59 / 3.00 | 32.0 / 43 / 51 / 3.36 | 32.1 / 47 / 81 / 3.40 |
| 3 | 31.0 / 53 / 70 / 2.94 | 33.0 / 45 / 60 / 4.01 | 30.7 / 48 / 60 / 3.69 |
| Mean | 31.4 / 51.7 / 65.3 / 2.96 | 32.6 / 43.7 / 55.7 / 3.56 | 31.9 / 48.7 / 69.0 / 3.67 |

- Collector on the game thread (counting runs, last window): 3.35 ms before; now about 0.36 ms (1.00 ms in all, 0.78 of it on another core, 0.13 waited). The agent's estimate was 4 to 5 ms: too high.
- Average fps and game thread ms: better in only 2 of 3, within the spread. Better in 3 of 3: slowest 1 %, longest frame, thoughts per NPC (+20 %), time per thought (0.62 to 0.54 ms). The freed time went into thinking.
- Costs: script memory in use 148 instead of 77 MB; the longest single collector step 7.2 instead of 4.4 ms.
- `lua_object_cache 1`: no gain over `lua_gc_pace 2` alone. Stays off.
- `lua_gc_pace 1`: one run only, 33.1 fps, 4.20 thoughts. Not compared.

### Saves between the engines (24 December, 09:10 to 09:17)

| Save made in | Loaded in | Result |
|---|---|---|
| GAMMA's engine | ours, wide ids (ids3) | load, menu, sounds, level change: passed |
| our older engine (next) | ids3 | passed |
| ours, wide ids, normal numbers (ids2) | GAMMA's engine | passed |
| ours, ids beyond 65,535 | GAMMA's engine | not loaded (save version 1, GAMMA's engine asks for 6 or later). Read from the code: it shows a message and exits; the run ended at that point |

### Sight script on its own threads: rounds 4 to 6 (24 December, 09:24 to 09:36, build combo4)

| Round | Off: game thread ms / fps / the script itself | On |
|---|---|---|
| 1 | 30.6 / 23.6 / 2.84 | 22.6 / 31.2 / 0.94 |
| 2 | 24.8 / 30.1 / 2.16 | 30.1 / 22.8 / 1.07 |
| 3 | 29.1 / 24.1 / 2.42 | 24.5 / 27.6 / 0.97 |
| 4, does not count | 39.1 / 18.4 / 3.07 | 33.6 / 21.9 / 1.50 |
| 5 | 26.9 / 28.0 / 2.62 | 27.5 / 26.3 / 1.11 |
| 6 | 26.6 / 27.6 / 2.27 | 21.8 / 32.2 / 0.86 |
| Mean of the 5 that count | 27.6 / 26.7 / 2.46 | 25.3 / 28.0 / 0.99 |

Round 4: my own quick tests ran beside both runs. The script's own cost fell in 5 of 5 (-1.5 ms, -60 %), the whole game thread in 3 of 5: two fights with the same settings differ by up to 6 ms, more than this saves.

### Crash in the combined build (24 December, 09:45, build combo6)

- First save/load/level change test: the game died without a report about 5 s into the fight. The second one, with large ids and without `lua_object_cache`, passed completely.
- The last lines come from the engine's handler for a fault in an NPC's animation. That fault is caught and logged in many earlier runs (up to 1,247 times), also in our builds from before the multi-core NPC work. Cause unknown so far.

### Why the average fps with 200 NPCs stopped rising

Measured in six runs (y-1, y-2): 30.0 to 31.2 ms a frame whatever was switched on. Priority AI aims at 33.3 ms (30 fps) unless told otherwise and gives time that becomes free to NPC thinking. Thoughts per NPC and second: 2.9 this morning at 08:51, 3.6 to 4.0 now; unhindered it is about 7.2.

### Shorter start of the frame (24 December, 09:49 to 10:05, build combo6, 150 v 50)

| Round | FrameMove before | `ui_script_dialogs_once 1`, `mt_wallmarks 1` | and 16 instead of 8 threads |
|---|---|---|---|
| 1 | 7.39 ms | 6.50 | 7.15 |
| 2 | 7.95 | 7.87 | 7.42 |
| 3 | 8.76 | 8.44 | 8.30 |
| Mean | 8.03 | 7.60 | 7.62 |

Lower in 3 of 3, by 0.43 ms (-5 %); the agent's estimate was 0.9 to 1.5 ms. 16 threads bring nothing: 8 stays.

Sight script on its own threads, rounds 7 and 8 (combo4), game thread off / on: 34.0 / 23.2 and 25.4 / 22.9 ms. In all, of 7 rounds that count: own cost lower in 7, whole game thread in 5.
- The sight script's own test failed because of the test program, not the code; repaired: 32,311 questions, 30,264 answered on other threads, 9,884 compared one by one, all equal.

### Sight script: its answers compared inside the game (24 December, 10:13, combo4, 150 v 50)

1,065,059 answers compared, 48,004 counted as different (4.5 %), 1,794 without an answer. All 2,604 written lines are "infinite" in both versions: the script divides by the time since a sighting, which is 0 in the same moment, and the comparison took two infinite answers for different ones (fixed, 2d93fbef). At least one finite difference is real: up to 0.28. How many is unknown, 95 % of the lines were dropped. **The script stays off until that is explained.** Earlier statement "all equal" holds for the test outside the game only.

### The combo6 "crash" was a freeze; the animation error is GAMMA's own (24 December)

- Correction: the game did not close by itself. The run lasted from 09:38:32 to 09:45:18, my 400 s limit; a normal one takes about 115 s.
- Proven (code, animation file, a test with the engine's own functions): the MTS-255 shotgun loads round by round but uses an animation slot with one reload animation instead of three. The engine reads past the end of the list in every frame of a reload. GAMMA's own engine does it, too: 12 errors in one fight, all 12 with an MTS-255 in the item list.
- Likely, not proven: such a wrong animation left a lock taken that our own animation fix (1fe0db53) had added; the next thread waited for ever. GAMMA's engine has no such lock and only loses a little memory for animations.
- Fixed in 57a0498c, merged into whole2; not yet compiled or run in the game. A second, rarer animation error (4 NPCs, all with a pistol) is still unexplained; the new report will name it.

### GAMMA's own engine with 200 NPCs (one run, 10:15)

2.1 fps, median frame 406 ms, 197 NPCs, player alive. One run, one agent's small test may have overlapped its end. Ours in the runs of this morning: 28 to 33 fps.

### The freeze, seen a second time (24 December, 10:15 to 10:31, build combo6)

Six repeats of fight, save, load, level change: 5 finished, 1 froze (run 1, without lua_object_cache, ended by the 400 s limit; its last lines are the first reload error of an NPC with an MTS-255, as in the first freeze). With lua_object_cache: 3 of 3 finished, so that switch is not the cause. In all combo6: 2 freezes in 8 runs. Every freeze stopped at that same weapon error.

### What a higher target of priority AI costs (24 December, 10:33 to 10:50, combo6, 150 v 50, 3 rounds)

| Target | fps (rounds 1, 2, 3) | mean | thoughts per NPC and second | mean |
|---|---|---|---|---|
| 33 ms (30 fps, until now) | 30.4, 29.4, 33.5 | 31.1 | 3.03, 3.43, 4.05 | 3.50 |
| 20 ms (50 fps) | 37.5, 36.0, 39.5 | 37.7 | 2.77, 2.87, 2.99 | 2.88 |
| 14 ms (70 fps) | 37.8, 36.8, 38.7 | 37.8 | 2.86, 2.96, 2.74 | 2.85 |

50 fps is the new default: +21 % fps in 3 of 3 rounds, 18 % fewer thoughts. 70 fps gives nothing more and would step in earlier in smaller fights.
Where the 25.8 ms of round 3 at 14 ms go: start of the frame 7.9 (scripts of the player 2.1, HUD markers 1.1, all NPCs' movement 2.2, player's camera and physics 0.8), then the game thread 16.3 (NPC updates 7.9, storing sounds 4.9, collecting sounds 1.4, physics 0.9, network messages 0.4, bullets 0.3). 70 fps needs both together below about 13 ms.

### The build with the freeze fix (24 December, 10:52 to 11:06, build combo7)

- Compiled without errors. Six tests of fight, save, load, level change, three of them with every new switch on: 6 of 6 finished, 0 animation errors, 0 invalid animations, 0 wrong evaluator answers, 0 crash reports. combo6 had frozen in 2 of 8. (With a freeze rate of 1 in 4, six clean runs happen by chance in 18 % of cases: more runs follow with every build.)
- On by default from combo8: `lua_gc_pace 2`, `ui_script_dialogs_once 1`, `mt_wallmarks 1`, priority AI's target 50 fps.

### Results of build combo7 (24 December, 11:06 to 11:24)

**Second animation error found** (once in the comparison run, 11 frames): an NPC gets a critical wound, loses the weapon from its hands before the animation starts, and the engine uses the missing weapon. An old mistake of the engine, too. Fixed and tested with the engine's own function.

**Sight script, repeated with the corrected comparison:** 1,269,632 answers compared, 15 different (0.0012 %), each by at most 2.2 %. Most likely cause, read from the code: the brightness of a character is worked out by the drawing threads at the same time, so two questions a moment apart can see different values; the original script reads it in the same way. On by default from now on.

**NPC decision checks (`ai_evaluator_rules`):** 0 wrong answers of about 1,100 a frame, but no time saved: evaluators 3.15 ms without, 3.16 ms with (means of 3 rounds). The rules answer about 85 % of the checks, the cheap ones. Stays off.

**Other small savings of the thinking work** (friend in line of fire by the engine, one enemy question less), 3 rounds old / new: evaluators 3.30, 3.36, 3.36 / 3.06, 3.21, 3.18 ms (-0.19 ms, 3 of 3; estimate was 0.7 to 1.5). Thoughts per NPC and second 3.70, 3.82, 3.54 / 3.58, 3.78, 3.97: no clear difference. Kept, they are always on and give the same answers.

### New hearing in the game (24 December, 11:27 to 11:46, build combo8, 150 v 50)

| Round | storing sounds before | `mt_hearing 2` | game thread before | after | fps before | after |
|---|---|---|---|---|---|---|
| 1 | 4.52 ms | 2.92 | 15.6 | 16.5 | 40.9 | 40.1 |
| 2 | 4.62 | 3.27 | 17.0 | 16.8 | 39.3 | 39.4 |
| 3 | 5.35 | 2.63 | 21.1 | 12.5 | 31.7 | 48.5 |
| Mean | 4.83 | 2.94 (-39 %) | 17.9 | 15.2 | 37.3 | 42.7 |

The part itself is lower in 3 of 3 (-1.9 ms; estimate was 3.5 to 4). The fps means rest on round 3 alone, in rounds 1 and 2 there was no difference: no fps gain is proven. On by default from combo9.
More than half of the answers prepared on other threads (2.8 of 5.1 million) are out of date when they are used and are made again on the game thread; being worked on.
Two more tests of fight, save, load, level change: finished. With combo7 that makes 8 of 8 without a freeze.

**Third animation error found** (smoke test 2): an NPC calms down while still crouched; there are no relaxed animations for a crouched body. Old mistake of the engine. Fixed (86db0a7e), not yet run in the game.

### Map crash "bad node in heap" (24 December)

Looked at the four logs named by the map chat: the same fatal error at the end of a level load in all four, twice with `-dbg` and twice without. The engine there (MT-TEST 2026.12.13) walks the heap without its lock on every load. Our engine already skips that walk in normal play; with `-dbg` it still did it, now under the lock (25069a23). Not yet run in the game.

### Everything proven switched on against GAMMA's own engine (24 December, 11:55 to 12:37, build combo9 + add-on, full GAMMA, player alive)

| NPCs | Engine | fps per run | mean | p99 ms per run |
|---|---|---|---|---|
| 100 (75 v 25) | GAMMA's | 6.8 / 6.9 | 6.9 | 324 / 295 |
| 100 | ours | 133.6 / 114.8 / 133.8 | 127.4 (18.6 times) | 10 / 12 / 11 |
| 120 (90 v 30) | ours | 91.6 / 95.6 / 90.5 | 92.6 | 15 / 14 / 15 |
| 140 (105 v 35) | ours | 85.8 / 80.5 / 79.4 | 81.9 | 16 / 17 / 17 |
| 160 (120 v 40) | ours | 51.4 / 53.8 / 53.8 | 53.0 | 28 / 24 / 26 |
| 200 (150 v 50) | GAMMA's | 3.1 / 2.6 | 2.9 | 792 / 730 |
| 200 | ours | 35.6 / 38.3 | 37.0 (13 times) | 39 / 38 |

- Largest tested size that holds 70 fps on average: 140. Its slowest 1 % of frames are at about 60 fps. Priority AI was not active in the runs up to 140; at 160 in some, at 200 all the time.
- Freeze tests: 4 of 4 finished, no animation fault.
- Limits: under Linux (Proton), not Windows, where GAMMA's engine may do better; the brief measured 16 to 29 fps there with 40 against 12. Two runs of GAMMA's engine per size, with only 78 to 208 frames each. All friendly NPCs are one group, beyond the 64 members the engine can tell apart (both engines); a variant with real squads follows.

### Two audits of the whole engine (24 December)

`docs/audit-full-A.md` (18 findings), `docs/audit-full-B.md` (19), joint plan `docs/audit-plan.md`. At 200 NPCs drawing takes as long as the game thread: one side alone gives 1 to 2 ms.

## Added 24 December, 12:40 to 16:35

Marks: [M] measured here (runs given), [E] estimated, [C] calculated from measured values. Unless noted: full GAMMA, 200 NPCs (150 against 50), 30 s, player alive.

### How results are judged now (changed three times on this day)
- **Profiles, not fps, for parts of a few ms.** At 200 NPCs the same build gave 36.4 to 51.1 fps in three runs [M]. Priority AI also turns freed time into more NPC thinking, so fps stay near its target. Each part is judged by its own ms and by "thoughts per NPC and second" (about 7.2 = unhindered).
- **More than 3 rounds (user, 15:20).** A setup counts with mean and spread; at least 6 runs for the grade; never decide on 3 runs that overlap.
- **Comparison inside one fight (15:25).** A switch is turned off and on in turns (a b b a) within one fight of 122 s; a comparison of a setting with itself shows the remaining noise. Built and ready; the result came later, see the summary (all eight together: -2.29 +-0.28 ms). It decides the trial switches listed at the end.

### Priority AI, target 20 ms (50 fps) (default since 10:50, table above)
Unchanged since. It acts when the average falls below its target. At 200 NPCs it was active 30 of 30 s in every one of the 21 runs between 13:15 and 15:03 [M]; at 160 between 0 and 30 s (table below).

### Size series with build combo9 (12:00 to 12:37, table above)
140 NPCs: 85.8 / 80.5 / 79.4 fps. 160: 51.4 / 53.8 / 53.8 [M, 3 runs each]. Between 140 and 160 the mean falls by 29 fps; the cause of that step was looked for with profiles at 160 (below): there the game thread ends after drawing in 97 % of the frames [M].

### What the extra threads do (13:16, combo10, one run with the profiler on all threads, 44.8 fps)
- Sampled: 77.4 ms of running per frame, of it 22.4 ms an audio thread that in truth waits (misread by the profiler), leaving 55.0 ms [M, 1 run].
- In the 40 largest entries (37.5 ms): rays for NPC sight 19.3 ms, the thread library's own code 3.0 ms.
- Another 30.7 ms per frame are idle extra threads giving way; the system counts that as busy.
- Reading: mostly real work, not overhead. A study's hope of 7.6 ms a frame on 8 cores was out of reach while rays cost that much. This started the "cheap rays" work.

### Thread count (13:31)
One run with the game limited to 24 threads on combo10: 31.6 fps, against 44.8 without the limit [M, single runs, different fights, the second with the profiler on]. **Nothing can be read from this.** The planned series (24 / 6 / 12 / 4 / 8 threads, 2 rounds) was dropped twice for more urgent runs and has NOT been run. No statement about the best thread count exists beyond the early unreliable table (1, 2, 4 threads) further up.

### Engine sight value (`ai_visible_native`), answers compared with the script
- First compare run (combo10): 11 small differences (for example 7.07 against 6.92). Second: 13 of 1,442,402 answers, by up to 0.53 [M].
- Cause found: the target's brightness is renewed by drawing between the two reads; a test shows it. The compare mode now tells these apart. On combo11: 0 unexplained differences [M, 1 run].
- Speed, three captures at 160 NPCs: "memory update" 119 -> 87 us per thought, about -0.5 ms a frame [M, means of 3 rounds, one of them disturbed]. Not yet compared inside one fight. [DEFAULT?]
- In the same compare runs the "best weapon" cache reported 130,137 equal answers, but its compare mode was faulty (it under-reported). Those lines mean nothing; the cache stays off.

### Second look at work written at medium effort (12:55 to 13:20)
A reviewer read the hearing, NPC-update and frame-start changes again. No fault in the player's paths. One compare mode corrected, one test gap closed. Verdicts: `mt_hearing 2` stays the default, 3 stays off, the best-weapon cache stays off.

### Two audits, one plan, cross-review (12:40 to 14:10)
- Two auditors read the whole engine alone (18 and 19 findings), then each repaired one half (drawing: 7 commits; game thread, start, bugs: 14 commits) and reviewed the other's.
- Found by the cross-review: marks stayed in memory on bodies (always on) — repaired before any build for players. In the save code: a level change must stop if its autosave failed; the two files of a save must stay a pair — repaired (see saves).
- Measured afterwards: marks on bodies cost the main thread 1.5 to 2.7 ms at 200 NPCs and are gone with `r2_mt_wallmarks 1` [M, 3 runs of each]. [DEFAULT?]

### Start of the frame (track 1; done 13:35)
- The frame is: start (main thread alone) + the longer of game thread and drawing. Start 6.3 to 7.0 ms at 200 NPCs [M].
- **The aim of 4.0 ms cannot be reached.** What is left cannot run beside NPC work: the player's scripts 1.43 ms, script windows 0.62, the ordered part of NPC movement 1.45 [M]. Expected gain corrected from 2.5 to 0.43 ms [E]. The frame sums of the master plan were about 2 ms too good: 13.7 instead of 11.7 ms at best [C on E].
- Its own gain in the game has not been measured apart [PENDING].

### HUD markers (13:40 to 15:20)
- Two mods that draw markers on the screen cost 0.76 + 0.33 ms of the 2.05 ms that scripts take in the start of every frame [M].
- The add-on replaces their per-frame work in five parts (`hud_markers`, `marker_names`, `marker_prompts`, `marker_rest`, `ended_markers`), with one engine call.
- Measured at 160 NPCs: the window update on the main thread 0.63 -> 0.12 to 0.16 ms [M, one round]; scripts in the start 1.93 -> 1.21 ms [M, means of 3 rounds, about -0.7 ms].
- Known difference: a prompt may switch about one frame earlier or later (4 of 1,500 decisions in a test outside the game).
- A fault of our own: the first version of `hud_markers` was wrong and was corrected before it was switched on in any build. All five parts are on in the add-on branch `final`.

### Cheap rays (merged 14:18, in build combo12; always on)
- What: the rays NPCs use to see, to place their feet, and the rain's rays, with less work per ray. Same answers in the tests outside the game. Per ray about 40 % of the old time for sight and feet, 60 % for rain [M, outside the game].
- Review by an auditor: no wrong hit, no new crash; one small weakness repaired, test gaps closed. Two old faults with scripted solid attachments remain open (no script in GAMMA or the add-on uses them).
- In the game, combo10 against combo12, one all-thread run each: sight rays 21.3 -> 7.7 ms per frame; extra threads running 97.8 -> 68.9 ms; frame 27.2 -> 21.2 ms [M, 1 pair].
- Second pair: sight rays per thought 1.20 -> 0.51 and 1.13 -> 0.50 ms: **-57 % in 2 of 2** [M]. Total of the extra threads 98 -> 69 and 71 -> 74 ms: **no proven drop**. The expected 13 ms less worker time [E] is not confirmed.
- fps of those runs: old 36.8, 48.2; new 47.3, 41.1 [M]: no difference can be read.

### Rain
- Rain's rays use the cheap-ray code (60 % per ray, outside the game), and from 14:55 rain drops are handled in groups (`c349f263`).
- **Not measured in the game: no fight was run in rain or in a storm.** All fights are in clear weather. The gain for rain is unknown.

### Build combo11 (13:37; both audit packages and the frame start)
- Quick tests outside the game 58 of 58 [M]. Walk-throughs (fight, save, load, pause menu, level change): 3 of 3 finished, 2 of them with eight trial switches on; 0 crash reports, 0 script errors [M].
- Compare run: sight value 0 unexplained, planner answers 0 different [M, 1 run].
- A save stops the game 80 to 89 ms: scripts 38 to 44, objects 25, packing 13, file 2 [M].
- Fights, 200 NPCs, three rounds, each line: fps / slowest 1 % in ms / thoughts per NPC and second [M]:

| Round | Old build (combo10) | combo11, default switches | combo11, eight trial switches |
|---|---|---|---|
| 1 | 48.1 / 32 / 2.71 | 39.1 / 35 / 3.81 | 46.1 / 31 / 2.76 |
| 2 | 36.4 / 41 / 3.60 | 43.1 / 44 / 2.79 | 54.3 / 29 / 3.21 |
| 3 | 51.1 / 30 / 3.53 | 35.5 / 40 / 4.01 | 52.5 / 30 / 2.92 |
| Mean fps | 45.2 | 39.2 | 51.0 |

  Priority AI active 30 of 30 s in all nine. The eight switches: `ai_visible_native`, `sight_rays`, `mt_calc_bones 2`, `mt_bones_no_wait`, `r2_mt_wallmarks`, `mt_hearing_ahead`, `r2_mt_calculate_lights`, `r2_mt_particle_vertices`.
- **Reading: nothing proven.** The new build with default switches looks slower than the old one (39.2 against 45.2), but the old build alone spans 36 to 51. With default switches the main thread waited longer for the visibility job (7.3, 3.6, 7.1 ms against 2.8, 2.6, 3.1 [M]); in later runs the old build showed 6.6 and 3.3 as well, so this is not shown to be the build's fault. Cause open.

### Build combo12 (14:22; combo11 + cheap rays + repairs from the cross-review)
- Quick tests 62 of 62 (one had to be repeated alone: it had waited for the test lock). Walk-throughs 2 of 2 finished (default; all switches and five marker parts), 0 crash reports, 0 script errors [M].
- Fights with the profiler on all threads (it costs some fps) [M, single runs]:

| Run | fps | slowest 1 % ms | thoughts |
|---|---|---|---|
| old build (combo10), round 1 / 2 | 36.8 / 48.2 | 41 / 37 | 3.37 / 2.89 |
| combo12 default, round 1 / 2 | 47.3 / 41.1 | 32 / 33 | 3.64 / 3.44 |
| combo12 `mt_calc_bones 2` | 45.1 | 32 | 2.91 |
| combo12 `mt_bones_no_wait 1` | 43.0 | 32 | 3.09 |
| combo12 all trial switches | 48.4 | 30 | 2.72 |

- Game thread with combo12: 13.7 ms a frame = NPC scheduler 7.85 (thinking 3.1, script binders 1.7, memory 1.6, seeing 0.56), sound events 2.29 + 1.34, physics 0.59, object states 0.43, script memory collector 0.25 [M, 1 run].
- The series stopped after round 2 when the user set the passing grade; the rounds for bones alone were not repeated.

### Build combo13 (14:45; combo12 + compiled engine calls) and the first graded runs at 160 NPCs
- First compile failed on one line (our own, fixed). Walk-throughs 3 of 3 finished, 0 crash reports, 0 script errors, 0 different answers [M].
- **160 NPCs (120 against 40), three rounds.** Each cell: fps / slowest 1 % in ms / seconds of 30 with priority AI active / thoughts per NPC and second [M]:

| Round | Default switches | Nine trial switches + marker parts | The same + compiled engine calls |
|---|---|---|---|
| 1 (15:09) | 62.7 / 24 / 0.0 / 6.34 | 57.2 / 27 / 11.3 / 5.99 | 58.0 / 29 / 18.5 / 5.58 |
| 2 (15:18) | 55.7 / 27 / 21.9 / 5.80 | 69.0 / 29 / 4.5 / 6.00 | 65.4 / 23 / 0.0 / 6.60 |
| 3 (15:25) | 44.0 / 35 / 30.0 / 4.37 | 56.1 / 28 / 17.7 / 5.99 | 53.6 / 39 / 29.7 / 4.01 |
| Mean fps | 54.1 | 60.8 | 59.0 |

- **Round 3 is doubtful.** Found afterwards: five left-over test programs of a reviewer (40 to 50 % of a core each, from 15:26), an equality test run without the test lock until about 15:35, and the desktop's file indexer (one core, since about 12:40) ran beside it. Without round 3 the means are 59.2 / 63.1 / 61.7 (2 runs each) [C].
- **The grade of 70 fps at 160 is not reached.** The trial switches look about 4 to 7 fps better, but the same settings swing by 7 to 19 fps: not proven.
- Per-part numbers from the same runs (means of 3 rounds): time per thought 469 us default / 440 with switches / 451 with compiled calls [M]. `ai_planner_answers`: no gain visible. From these parts everything together was expected to give about 64 fps at 160 [C on E], below the grade.
- Rule of thumb found: 1 ms of fixed cost per frame is about 1.7 ms of frame at this size, because thinking is counted per second [C]. At 160, 1 ms less drawing shortens the frame by 0.03 ms, 1 ms less game thread by 0.9, 1 ms less start by 1.0 [C].

### Poses as a separate stage (track 3): stopped by its own rule (15:17)
With `mt_calc_bones 2` and `mt_bones_no_wait 1` poses are 0.9 ms of drawing's path; a separate stage would shorten the frame by 0.03 ms at 160 NPCs and 0.15 at 200 [C]. Not built. Side finding: the profiler undercounted short bursts on many threads.

### Compiled engine calls for scripts (track 5; `lua_trace_engine_calls`)
- What: 42 reading engine functions that the script compiler can call directly, with a guard and a compare mode.
- Outside the game: the sight value 708 -> 266 ns per call, the smallest check 127 -> 81 ns [M]. Expected in the game: 0.25 to 0.35 ms on the main thread, 0.45 to 0.7 on the game thread [E].
- In the game: compare mode, answers equal [M, 1 run]; 3 of 3 walk-throughs finished. **No frame gain shown**: median frame 16.19 ms without, 16.34 with [M]; at 160 NPCs 59.0 fps against 60.8 without it (3 rounds, overlapping). **Stays off in the release.**
- LuaJIT repairs (fixes from its newer versions, always on): 144,000 random programs, 0 crashes, against crashes in 10 of 12 test processes with the old version 2.0.4; speed between -5 % and +3 % [M, outside the game]. To watch on real Windows: script errors. One test failed once without output, cause unknown.

### Hearing
- **Hearing ahead (`mt_hearing_ahead`) did almost nothing as first built:** it asked once, 1.4 ms into the frame, which was too early in 95 to 98 % of the frames with sounds [M]. It now asks three times (`e1034638`). Its expected 1.0 ms [E] was never measured; the combo11 to combo13 fights with "trial switches" used the weak version. [DEFAULT?]
- **`mt_hearing 3`** (leaves out sounds nobody needs): a reviewer found a fault (two extra threads writing one list at once), repaired. In compare runs with 194 to 197 NPCs it drops at most 11 to 18 % of the sounds [M]: not the big saving hoped for. One small difference for scripts (a quiet weapon-hit sound when an NPC loses its enemy within one update). The release keeps 2.

### Saves: repairs, review, a release blocker
- Repairs from the audit: a save is written to a temporary file, checked, then moved over the old one; a level change stops when its autosave failed; the two files of a save stay a pair.
- `mt_save` (packing and writing beside the game, estimated 12 to 15 of 80 to 89 ms [E]): the review found one fault that occurs only with it on (a save started from inside another save), repaired. Not tested in the game. **Stays off in the release.**
- Review of the save code (`docs/review-saves.md`): with `mt_save 0` no order of events found in which the new code loses a good save that the old code kept. An old fault repaired: renaming a save deleted the older file before the rename was known to work. Two low faults stay open (a game ending between the renames of the two files; a third failed move writes straight into the old file). The review did not test Windows, the game or Mod Organizer.
- **Release blocker found by reading (15:45):** if a mod's save script touches a removed object, the scripts' half of the save was not written, the old half stayed beside the new one, and the game said "saved". Repaired (engine `3ccc0f70` + add-on `06c2432`, which must go together): the faulty script alone is ended; if the scripts' half is missing the save counts as failed, visibly, the old pair is kept and no level change happens. **Without the add-on such a script makes every save fail (shown) until an older save is loaded.** In-game check of all this: [PENDING] (25 starts).
- **Time of a save, measured in the game** (mean per save): combo13, 18 saves: scripts 42.1, objects 24.0, packing 12.2, file 4.1 ms. final2, 8 saves: scripts 39.9, objects 12.9, packing 12.5, file 4.4 ms. Together about 82 -> 70 ms, plus 3 ms for spawns [M]. **The estimate of 30 to 40 ms was wrong**: outside the game the scripts' largest part fell from 27 to 29 ms to 0.2 ms, in the game the scripts' share did not fall. Reason being looked for.

### Distant NPCs (A-Life), asked by the user
The update of NPCs far away runs on the game thread and takes 0.11 to 0.15 ms a frame [M]: 3 objects per update, an update every 170 to 470 ms. Splitting it over cores is not worth it.

### Cover search: designed, not started
About -0.25 ms on the game thread [E], 1 to 2 fps. Not built, by the user's "no hours for 5 fps".

### "Make sure nothing got lost" (15:28; repeated for the release candidate 16:10)
- Checked by script: 1,250 console settings, none missing (1,251 in final4). 192 commits of ours with 20,077 code lines: 19,407 still in the same file; the rest replaced by named later commits [M].
- Outside the final branch on purpose: the small map engine, one drawing commit whose content is in (121 of 122 lines).
- Found: the marker add-on used in the tests of combo12 and combo13 was older than the main add-on branch and lacked the failed-save message. The final add-on was made from the right branch.
- Defaults read in the source: `lua_lanes 1`, `lua_gc_pace 2`, `ui_script_dialogs_once 1`, `mt_wallmarks 1`, `mt_hearing 2`, `snd_mt_update 1`, `fast_frustum 1`.

### THE BUILD FAULT OF 24 DECEMBER, 16:00: mixed machine code from the linker
- **What happened:** the first release build (`final1`) crashed at every start. The cause was not in the source. The Microsoft linker was set to reuse the machine code of the previous build for every function it took for unchanged ("30,694 of 335,903 functions (9.1 %) were compiled, the rest were copied"). One commit had made a script-binding structure 8 bytes larger; 101 copied functions still used the old layout, 11 the new one. The game read a wrong address while setting up the player.
- **Which builds:** every engine built in the build folders used so far was such a mix (87 to 99.8 % copied); only the very first build (`base`) was whole. By the lead's note that covers the test engines named next, combo and whole in this report (not checked build by build), and the first map-fix engine (checked: 87 %). A second auditor confirmed the two layouts in the program file independently.
- **What this means for older results:** speed numbers stay what they were for those programs, and their source was almost always compatible with the reused code (the tests ran, the compare runs were equal). But an odd crash, freeze or difference between two builds earlier in this report may come from the mix and not from the source. This cannot be told apart afterwards. In particular the comparisons "old build against new build" (combo10 / combo11 / combo12) are comparisons of two mixes.
- **Repair:** the build now deletes the linker's old files first and fails unless its log says "All N functions were compiled". `final2` is the first clean build: both walk-throughs finished, 0 errors [M, 2 runs: default; all switches on], quick tests 71 of 71.
- **This is the second build fault of the day.** At 07:02 (above) file dates made the compiler keep objects of another branch. The statement made then, "`next3`, `ids1` and `combo1` were complete builds", is true for the compiler but not for the linker fault found now.

### Small engine for the map project (bad node in heap)
- Asked for: only two changes (an upstream fix and a lock around a memory walk) on the engine version the map PC runs.
- First attempt: wrong base, crashed at every start with GAMMA. Second: did not compile. Third (`b67a1a26`): 3 of 3 walk-throughs finished, 0 errors, 0 "bad node" [M] — **but that file was 87 % reused code** and is now in `release/map-fix-DO-NOT-USE`.
- Rebuilt clean (all 315,497 functions compiled): 2 walk-throughs finished so far, 0 "bad node" in both logs [M]; third run and the run with `-dbg` [PENDING]. Not copied to the other PC.
- A second crash from that PC was named (3D PDA open while a save loads; the player object does not exist yet). Fixed in our engine, not in the small one.

### Disturbances found on this day (they limit what the numbers mean)
- Desktop file indexer: one core from about 12:40 until it was shut out at 13:14, and again found at 15:48.
- Five left-over test programs, 40 to 50 % of a core each, 15:26 to 15:48.
- Two test jobs used the same game copy at once (13:00): one compare log lost.
- A chain of jobs did not start as written; the map build stood idle about 2 minutes.
- Earlier (09:24): own quick tests beside a profile; that round was not counted.

### Corrected claims (all in one place)
| Earlier statement | Correction |
|---|---|
| "Cheaper thinking brings no gain" (06:45) | Withdrawn 07:02: that engine did not contain the code |
| Builds next3, ids1, combo1 "complete" (07:02) | True for the compiler; the linker fault of 16:00 covers them too |
| Sight script on its own threads: "all equal" (09:36) | Outside the game only; in the game 15 of 1,269,632 differ, by at most 2.2 %, cause explained (11:20) |
| "The combined build crashed" (09:45) | It froze; cause an animation fault of GAMMA's own weapon data plus our lock (10:20) |
| GAMMA's engine "11 to 13 fps" against ours "79 to 198" (03:41, 03:51) | Without grass on our side; with grass 11.0 to 13.8 against 139.0 to 184.9 (04:23) |
| Script memory collector saves 4 to 5 ms [E] | Measured 3.0 ms (3.35 -> 0.36) |
| Shorter frame start by 0.9 to 1.5 ms [E] | Measured 0.43 ms |
| New hearing saves 3.5 to 4 ms [E] | Measured 1.9 ms; no fps gain proven |
| Start of the frame can reach 4.0 ms [E] | No: about 6 ms; expected gain 0.43 instead of 2.5 ms |
| Cheap rays: about 13 ms less work of the extra threads [E] | Sight rays -57 % per thought measured; total of the extra threads not provably lower |
| Hearing ahead: -1.0 ms on the game thread [E] | First version asked too early in 95 to 98 % of frames; never measured |
| A save takes 30 to 40 ms after the repairs [E] | Measured 70 ms (from 82) on final2; 37 to 67 ms, median 44 ms on final10 and final11 (60 saves) |
| Best-weapon cache: "130,137 answers equal" | Compare mode was faulty; means nothing |
| Second map crash "the level does not exist yet" | It is the player object that does not exist yet |
| Map fix "3 of 3 passed" (13:13) | That program was a mixed build; rebuilt, being tested again |
| 200 NPCs "46, 54, 52 fps" as the state of the engine | Only with eight trial switches on; with default switches 39.1 / 43.1 / 35.5 |

### Trial switches
Decided together, not one by one (see the summary): the eight are on. `mt_hearing 3`, `mt_net_update` and `mt_game_thread` stay off, no gain was shown.

### Final runs
| Test | Result |
|---|---|
| 160 and 200 NPCs | See the table on the first page; every run is listed |
| GAMMA's own engine at 160 NPCs | 1st run crashed, 2nd run 4.4 fps, slowest 1 % 512 ms |
| Small program tests | final10: 76 of 76 (`frustum_search` needs 216 s at full size, its limit is 180 s; it passed with a longer limit). final11: 76 of 76, the same way |
| Play tests | final10: 13 of 16 runs passed; final11: 12 of 12 runs passed, among them 24 changes of the resolution and 122 exits from a car while bodies fall |
| Save checks | final8: 185 good, 1 bad (the test's own mistake, see below); final10: 105 good, 0 bad; final11: 72 checks, all good |
| Our save in GAMMA's own engine and back | Good on final8 and final10 |

## The last evening: final5 to final11
| Build | Why it was not the release |
|---|---|
| final5 `19ef83a1` | Crash: console command `load` at GAME OVER (GAMMA's engine too). Repaired in final6 |
| final6 `4880928e` | Crash after arriving on Yantar: a settings table was built by two threads. Repaired in final7 |
| final7 | The queue of script animations of an NPC was changed by two threads. Repaired in final8 `07a454e5` |
| final8 | Froze once when leaving a car (play test `zone`); the harder test `carstress` crashed it in 2 of 2 runs within 15 s. The shadow pass on a drawing thread built the player's legs and called a script beside the game thread. Repaired in final9 `ad9db30d`. That the freeze had the same cause is likely, not proven |
| final9 | Crash when leaving the lab under Agroprom: a lamp that took over one of eight shadow slots was not removed from it when it was destroyed (same code in GAMMA's engine). Repaired in final10 `4fe9c93c`, test `tests/sss_slots` |
| final10 | A change of the resolution can end all scripts of the player (same code in GAMMA's engine; "Interaction Dot Marks" uses the deleted window). Repaired in final11 `9cf31cf1`, play test `resolution`: fails on final10 at the 2nd change and on GAMMA's engine at the 1st |

Also closed in final9: the guard against first activations of falling bodies now covers every physics step (`tests/steps_guard`: the old code loses updates; never seen as a crash in the game).

**Tests that were wrong, not the engine**
- `saves` and `walk`: the test ended an emission, or moved the clock 7 hours, while the player stood in the open. GAMMA kills everybody without shelter at the end of an emission. Shown by loading the same saves with final7 and final8.
- `deadload`: two saves within one second, so the order in the list was chance.
- Save check `crash`: the console command "crash" does not stop the game, so until 22:38 this check tested nothing. With a fatal error of the engine the crash save is written and loads, on final10 and on GAMMA's engine. A memory fault writes no crash save in either engine.
- NPCs that never report the end of the hide animation: 1 on final8, 7 on final7, 3 on GAMMA's engine in one emission each. Part of the game.
