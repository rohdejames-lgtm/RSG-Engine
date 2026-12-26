# RSG Engine

**An engine for S.T.A.L.K.E.R. Anomaly / GAMMA that spreads the work of big NPC fights over the cores of your processor.**

Created and led by **[@rohdejames-lgtm](https://github.com/rohdejames-lgtm)** · [all credits](#credits)

**[What is new](#what-is-new-in-v151) · [Install](#install) · [How to use it](#how-to-use-it) · [Known faults](#known-faults) · [Settings](docs/xray-mt/SETTINGS.txt)**

## The proof: 22 to 32 times the fps in big fights

Same PC, same full GAMMA, same kind of fight. Average of [the runs listed below](#results); runs of older builds are in the logs:

| NPCs in the fight | GAMMA's own engine | RSG Engine + mod | Times faster |
|---|---|---|---|
| 52 | 12.4 fps | **307 fps** | 25x |
| 100 | 6.9 fps | **218 fps** | 32x |
| 160 | 4.4 fps | **109 fps** | 25x |
| 200 | 2.6 fps | **58 fps** | 22x |

Measured on the Linux PC with X-Ray MT 1.0 and the test builds shortly before it, against the engine that GAMMA 0.9.5.1 brings (not the newest modded exes). GAMMA's engine had one finished run at 160 NPCs; a second one crashed. In quiet scenes the difference is smaller: with about 40 calm NPCs, 283 to 328 fps against 121 to 161 (one run of 39), roughly twice as fast. This engine is made for big fights.

**On a Windows PC too:** 22, 4.9 and 4.5 fps with GAMMA's engine against **303, 137 and 86 fps** with about 50, 155 and 197 NPCs, one fight each ([details](#results)).

**Do not take our word for it:** [every run of the builds shown](#results) is listed, [all raw logs](docs/xray-mt/testing) are here, also the failed ones, and the source is open. Keep your backup of the old engine, stand in the same big fight with both and compare the fps (`rs_stats 1`).

![Loading screen on Windows](docs/xray-mt/pictures/windows-loading-screen.jpg)

Until version 1.0.1 it was called **X-Ray MT**. This is a fork of [xray-monolith ("modded exes")](https://github.com/themrdemonized/xray-monolith) by themrdemonized and many contributors. The original README is kept in [README-modded-exes.md](README-modded-exes.md).

| | |
|---|---|
| Version | **V1.5.1** |
| Made for | GAMMA 0.9.5.1 on Anomaly 1.5.3, DirectX 11, processor with AVX |
| State | No crash and no failure in the tests before the release on Windows: V1.5.0 passed a full round of 24 tests, V1.5.1 is V1.5.0 with one repair and passed a short round, see [how it was tested](#how-it-was-tested). Rare single long frames are left, see [Known faults](#known-faults) |

## What is new in V1.5.1

**About a third less memory.** The level change test (8 level changes), most memory reserved at one time, one run each:

| Engine | Memory |
|---|---|
| GAMMA's own engine | 14.9 GB |
| RSG Engine before this version | 14.8 GB |
| **RSG Engine V1.5.0 / V1.5.1** | **9.3 GB** |

This number counts RAM and video memory together. What changed:
- **Skies** are loaded when the weather needs them, not all 650 pictures at the start (`r4_skies_when_needed`)
- **Models and their textures** that no level has used for a while are given back (`r__models_idle_levels`)
- **Textures** go straight into video memory where there is room, without a copy waiting in RAM (`r4_textures_direct`)
- **Sounds, settings and collision data** take less room

**Repaired: a freeze of 0.8 to 0.9 seconds when the first mercenary appeared.** The game opened 210 to 523 voice files in one frame. They are now read beforehand, on another thread. In a test with 16 new NPCs in a row, two runs each, creating an NPC with a new voice took 20 to 41 ms before and at most 6 ms now, with the files already in the memory of Windows.

**Scripts:** the functions that mods call most often are a little faster: 130.8 against 132.2 fps in 8 fights.

**Speed against V1.3.6:** 124.1 fps with V1.3.6, 128.1 fps with V1.5.0, three fights each with about 155 NPCs. The single fights differ by more than that, so this is not a gain, but it shows no loss.

Answering script questions on several threads (planned as V1.4.0) brought no gain and was taken out. V1.4.0 and V1.5.0 were test builds and never released.

## What was new in V1.3.6

Compared with X-Ray MT 1.0.1, the last public version. The versions in between were test builds and never released.

**Faster.** Measured on the Windows PC by switching the new parts off and on every few seconds inside the same running fight:

| Scene | Off | On |
|---|---|---|
| **Fight at night, about 150 NPCs with lamps** | 38.9 fps | **67.9 fps** |
| ... and lamp shadows on several threads, measured before that | 39.3 fps | **48.2 fps** |
| **Bullet and blood marks**, about 150 NPCs by day | 106.8 fps | **130.8 fps** |
| **Crowd battle with hundreds of bodies on the ground** (2 battles) | 33.7 and 37.1 fps | **48.6 and 49.3 fps** |
| Moving characters drawn on more threads | 143.2 fps | 148.2 fps |
| Scripts: shorter ways between scripts and engine | 129.9 fps | 133.5 fps |
| Particles written straight to the graphics card | 116.5 fps | 120.0 fps |
| Only the bones a body part has | 134.6 fps | 137.9 fps |
| Sky drawn while the engine waits | 132.9 fps | 136.3 fps |
| Shadows of lamps outside your view left out, at night | 45.8 fps | 47.2 fps |

Each line is a test of its own, so the gains do not simply add up. 15 more switches that showed no gain were taken out again; the numbers are in [windows-tests.txt](docs/xray-mt/testing/windows-tests.txt).

**Repaired**

| | Before (1.0.1) | V1.3.6 |
|---|---|---|
| **Crash at a level change** | 1 of 4 test runs on Windows crashed: left-over particles looked for collisions before the new level was there | Particles wait until the level is ready. No crash in any level test since |
| **Freezes when bodies pile up** | Car test with hundreds of bodies in one spot: 39 to 62 fps in six runs, 334 to 727 frames over 100 ms per run, the longest 1.2 to 2.6 seconds (game on a slow hard disk) | 90 to 121 fps in three runs, 0 to 2 frames over 100 ms, the longest 0.16 seconds (game on an SSD) |
| **New NPCs and things** | Their textures and sounds were read from the disk in the middle of a frame | They appear when their files are read, normally within a moment |
| **Half a second of standstill in a fight** | A screen effect (after a hit, for example) and every camera movement of a weapon opened a small file on the disk in the middle of the frame. Once, recorded in V1.3.5, Windows took 445 ms for one of them | These files, 8 MB, are read once at the start and stay in memory (`anims_in_memory`). The longest frames in four recorded fights since: 140 to 218 ms |
| **Crows** | Could use a body that was already gone | Repaired |

**Bigger levels.** Up to 67 million AI nodes per level (16.7 million before), level files over 2 and 4 GB, geometry in several files, and a much shorter search for the nearest walkable spot. The parts were tested alone; a complete level of that size was not played yet.

**Also new**
- Quick saves are packed and written beside the game (`mt_save`).
- Collision data of a level is built on several threads, only the travel table of the current level is loaded, and the log shows how long every loading step took.
- A frame of more than 250 ms leaves a line in the log that says what was loaded in it, and names files that were slow to open (`mt_log_long_frames`).
- New name, and a funny line on the loading and debug screen, another one at every start.


## Results

Average fps in a 30-second fight, full GAMMA with all its mods. Every run of the builds shown here is listed, because every fight goes differently; runs of older builds are in [TEST-RESULTS.txt](docs/xray-mt/TEST-RESULTS.txt).

| NPCs in the fight | Engine that comes with GAMMA | RSG Engine + mod | Goal |
|---|---|---|---|
| 52 | 11.0, 12.3, 13.8 | 310.2, 309.4, 302.0 | |
| 100 | 6.8, 6.9 | 252.1, 185.5, 216.9 | |
| 140 | not run | 124.9, 138.4, 142.9 | |
| **160** | 4.4 (a second run crashed) | 105.7, 118.2, 99.0, **111.3** | 70 fps: **reached** |
| **200** | 3.1, 2.6, 2.1 | 56.5, 58.0, 61.0, **58.2** | stable 40 fps: average reached, "stable" just missed |

Bold = version 1.0. The other runs are from the builds shortly before it (final8 for 52 to 140 NPCs, final10 for 160 and 200). Windows: see the next table.

Read this with care:
- Measured on the Linux PC (Proton), window of 1280x720.
- "Engine that comes with GAMMA" is the build "Modded Exes MT-TEST 2026.12.13" that GAMMA 0.9.5.1 brings, **not** the newest release of the original project. It was run only 1 to 3 times per size, and it may do better on Windows.
- At 200 NPCs the slowest 1 % of frames fell to 38 fps in one run, and the engine's emergency brake ("priority AI") was active for about half of the time.
- The Windows numbers below come from another PC, so do not compare them with the Linux ones.

**The same fights on the Windows PC**, 26 December 2026, one fight per size and engine, both engines in turns:

| NPCs in the fight | Engine that comes with GAMMA | RSG Engine V1.3.5 + mod | Times faster |
|---|---|---|---|
| 48 and 49 | 22.1 fps, longest frame 103 ms | **302.7 fps**, 14 ms | 14x |
| 151 and 155 | 4.9 fps, 433 ms | **136.9 fps**, 15 ms | 28x |
| 196 and 198 | 4.5 fps, 615 ms | **85.5 fps**, 21 ms | 19x |

These are single fights, so take them as a rough picture. V1.3.6 differs from V1.3.5 only in the repair of the small effect files.

## Test PCs

| | Linux PC | Windows PC |
|---|---|---|
| Processor | AMD Ryzen 9 5900X, 12 cores / 24 threads | AMD Ryzen 9 5950X, 16 cores / 32 threads |
| Graphics card | NVIDIA RTX 4070 Super 12 GB (all speed runs), RTX 2060 Super 8 GB (second test lane) | NVIDIA RTX 3080 Ti 12 GB |
| Memory | 64 GB | 96 GB |
| Mainboard | MSI MPG B550 Gaming Plus | MSI MEG X570 Godlike |
| System | Ubuntu 26.04.1, GE-Proton 11-19 | Windows 11 Pro |
| NVIDIA driver | 580.196.07 | 582.78 |

## What the engine does

Compared with the modded exes it is built on:

**More work beside the main thread**
- Moving, aiming and shooting of NPCs on 2 to 8 threads
- Hearing on 2 to 8 threads, and it starts earlier in the frame
- Starting and updating of sounds on extra threads
- Script lanes: copies of a costly script question run on other cores
- Tidying up of script memory beside the game
- Body poses, lights, lamp shadows, moving characters, particles, and bullet and blood marks prepared on extra threads
- Physics: groups of bodies that do not touch each other are solved side by side
- Quick saves packed and written beside the game

**Less work**
- Lines of sight and fire stop at the first solid surface
- "How well can this NPC see that one" is worked out by the engine, not by scripts
- Planner answers are used again instead of asking the scripts twice
- A faster search for what is in view
- Repairs in LuaJIT and luabind
- A mod, [GAMMA Script Performance](mod), that makes GAMMA's busiest scripts cheaper

**Safer**
- Saves are written to a new file first, so a crash while saving leaves the old save whole
- A script that uses a removed NPC or item no longer stops the game
- "Priority AI": in fights that are too big, less important NPCs think a little later
- Repaired: scripts stopping after a change of the resolution, a crash with more than eight lamps near the player, a crash with the console command `load` at GAME OVER

All settings and their defaults: [SETTINGS.txt](docs/xray-mt/SETTINGS.txt). What did not help or went wrong is in the [report](docs/xray-mt/testing/REPORT.md) too.

## How it was tested

A program plays the game with real key presses and mouse movements and checks the result.

| Version 1.0 on Linux | Result |
|---|---|
| Play tests: walking, fights, 160-NPC crowd, 8 level changes, saving and loading, anomalies, cars, graphics, sound, resolution | 12 of 12 passed |
| Save tests, also killing the game while it saves | 72 checks good, 0 bad |
| Small program tests | 76 of 76 passed |

| Windows, V1.5.0 and V1.5.1, 26 December 2026 | Result |
|---|---|
| **V1.5.0, full round:** 13 different play tests and 8 save tests, 24 runs in all | all passed, no crash; 142 save checks good, 0 bad |
| **V1.5.1, short round:** walking, 8 level changes, fight, crowd battle, new NPCs with new voices (twice), saving and loading, 2 save tests | all passed, no crash; 54 save checks good, 0 bad |

V1.5.1 is V1.5.0 with one repair, so it was only tested where the repair matters, and in the basics.

| Average fps, longest frame | V1.5.0 | V1.5.1 |
|---|---|---|
| Walking | 330 fps, under 100 ms | 300 fps, under 100 ms |
| Fight | 272, 301, 313 and 316 fps, 103, 135, 177 and 116 ms | 283 fps, 84 ms |
| Anomalies | 359 fps, under 100 ms | not repeated |
| Emission | 316 fps, 53 ms | not repeated |
| Saving and loading | 352 fps, under 100 ms | 331 fps |
| Crowd battle, new NPCs for 5 minutes | 64 fps, 278 ms (366 ms while the crowd was made) | 56 fps, 235 ms (364 ms while the crowd was made) |
| Car test with hundreds of bodies | 83 fps, 89 ms | not repeated |

In the crowd battle V1.5.1 had 12 frames over 100 ms, V1.5.0 had 1. The battles differ this much with one and the same engine: V1.3.5 had 1 in one round and 13 in the other.

Outside of the round, one long test of V1.5.0 for the sky did not end in time because its clock did not run fast, a mistake of the test. The second one showed the freeze of 789 ms that V1.5.1 repairs.

| Windows, three full rounds before that: two with V1.3.5, one with V1.3.6 | Result |
|---|---|
| 13 different play tests: walking, fights, crowd battle, 8 level changes, saving and loading, anomalies, emission, car with hundreds of bodies, resolution, sound, windows | all passed, no crash |
| Save tests, also killing the game while it saves | 142 checks good, 0 bad in each round |

V1.3.6 is V1.3.5 with one repair, so the rounds of V1.3.5 still say something about it.

| Average fps, longest frame | V1.3.5, round 1 | V1.3.5, round 2 | V1.3.6 |
|---|---|---|---|
| Walking | 326 fps, 112 ms (again: 311 fps, 210 ms) | 311 fps, 71 ms | 326 fps, 145 ms |
| Fight | 287 fps, 135 ms | 322 fps, **535 ms** | 281, 282, 322 and 273 fps, 170, 218, 140 and 162 ms |
| Anomalies | 356 fps, under 100 ms | 361 fps, under 100 ms | 360 fps, under 100 ms |
| Emission | 318 fps, 50 ms | 320 fps, 45 ms | 314 fps, 190 ms |
| Crowd battle, new NPCs for 5 minutes | 68 fps, 278 ms (394 ms while the crowd was made) | 49 fps, 273 ms (381 ms while the crowd was made) | 67 fps, 232 ms (369 ms while the crowd was made) |
| Car test with hundreds of bodies | 121 fps, 88 ms | 90 fps, 160 ms | 92 fps, 97 ms |

Older versions and failed runs are listed in the same file. Some runs did not count because of mistakes in the test tools; they are listed as well.

**All logs**

| File | Content |
|---|---|
| [speed-runs-linux.txt](docs/xray-mt/testing/speed-runs-linux.txt) | the log of numbers: all 358 entries, from the first build on |
| [play-tests-linux.txt](docs/xray-mt/testing/play-tests-linux.txt) | every play test of version 1.0 and of the build before it |
| [play-tests-linux-older.txt](docs/xray-mt/testing/play-tests-linux-older.txt) | the play tests of the builds before that, also the failed ones, and of GAMMA's own engine |
| [save-tests-linux.txt](docs/xray-mt/testing/save-tests-linux.txt) | every check of the save tests |
| [small-tests.txt](docs/xray-mt/testing/small-tests.txt) | the small program tests |
| [windows-tests.txt](docs/xray-mt/testing/windows-tests.txt) | every test on Windows, also the failed ones |
| [REPORT.md](docs/xray-mt/testing/REPORT.md) | the full report with all numbers, mistakes and corrected claims |

## Pictures from the tests

| | |
|---|---|
| ![](docs/xray-mt/pictures/linux-crowd-160.jpg) Fight in the crowd test with 160 NPCs (1.0, Linux) | ![](docs/xray-mt/pictures/linux-debug-screen.jpg) Debug screen with the engine's name (1.0.1, Linux) |
| ![](docs/xray-mt/pictures/linux-emission.jpg) Game loaded during an emission (1.0, Linux) | ![](docs/xray-mt/pictures/linux-anomalies.jpg) Anomalies (1.0, Linux) |
| ![](docs/xray-mt/pictures/linux-car.jpg) Car test (1.0, Linux) | ![](docs/xray-mt/pictures/linux-dark-valley.jpg) Dark Valley, level change test (1.0, Linux) |
| ![](docs/xray-mt/pictures/linux-camp-night.jpg) Camp at night (1.0, Linux) | ![](docs/xray-mt/pictures/windows-debug-screen.jpg) Debug screen in the starting room (V1.3.6, Windows) |

## Known faults

- **Rare long frames.** Single frames of about 0.25 to 0.4 seconds happen when hundreds of NPCs and things appear at once. The frame of 535 ms in a fight of V1.3.5 happened without the recorder. A second one of 450 ms was recorded, and its cause is repaired in V1.3.6 (see above); that both had the same cause is likely but not proven. If your game stands still for a moment, please send us the `* long frame` line of your log.
- **A dead body sometimes does not open with F.** Seen in some fight tests, a second try or another body works. The same happens with GAMMA's own engine: 3, 2 and 0 times in three fights.
- **Many bodies in one spot are still work.** At the end of a crowd battle with several hundred bodies the frame rate fell to about 35 to 42 fps.
- **A car that is hit too often explodes** and is removed after about 50 seconds. That is how the original game works too; the extreme car test wears its car out.
- **True fullscreen stayed black** on our Windows PC. Borderless works: put `rs_screenmode borderless` into `appdata\user.ltx`. Not explained yet.
- In one scene the ground is 9 to 21 % brighter than with GAMMA's engine. Not explained.
- Not tested: sessions of several hours and modpacks other than GAMMA. The tests listed here ran at 1280x720 (the resolution test also at 1024x768), so higher resolutions are open.

## Install

You need S.T.A.L.K.E.R. **GAMMA 0.9.5.1** (Anomaly 1.5.3), DirectX 11 and a processor with AVX. Try it on a copy of your GAMMA first.

1. **Close** the game and Mod Organizer.
2. **Make a backup** of `Anomaly\bin`, `Anomaly\gamedata` and `Anomaly\appdata`. You need it to go back.
3. **Download** `rsg-engine-1.5.1.zip` from the [releases](../../releases) and unpack it.
4. **Copy the engine:** put the contents of `1-engine` into your `Anomaly` folder, so that `bin` goes into `bin` and `gamedata` into `gamedata`. Say yes to replacing files.
5. **Copy the mod:** put the folder `GAMMA Script Performance` from `2-mod` into the `mods` folder of Mod Organizer. Press F5 there and tick the mod.
6. **Delete** the folder `Anomaly\appdata\shaders_cache` once. The game makes it again; the first start takes longer.
7. **Start** "Anomaly (DX11-AVX)" from Mod Organizer. The loading screen must show **`RSG Engine V1.5.1`** and a funny line at the top. If it does not, another engine is running.

**You already have X-Ray MT 1.0 or 1.0.1?** Do steps 4 to 6 again: the mod is new too, and engine and mod belong together. In `Anomaly\appdata\user.ltx`, delete the lines that start with `mt_save` and `r2_mt_render_dynamic` if they are there, because the game keeps old values and these two are on by default now.

**After an update or repair with GAMMA's launcher** do steps 4 and 6 again: the launcher puts its own engine back.

**Back to the old engine:** untick the mod, delete `Anomaly\bin` and `Anomaly\gamedata`, put your backup of both in their place and delete `shaders_cache` again. If GAMMA was updated after you made the backup, run the update or repair of GAMMA's launcher afterwards.

The long version, with every file it touches: [README.txt](docs/xray-mt/README.txt).

## How to use it

Just play: the engine starts with settings that need no change. Engine and mod belong together, so always use both from the same package.

| You want to | Do this |
|---|---|
| See which engine runs | Look at the top of the loading screen |
| See fps and engine times | Open the console (the key left of 1) and type `rs_stats 1`; `rs_stats 0` switches it off |
| Change a setting | Type its name and the value in the console, for example `ai_priority_target_ms 25`. It is kept for the next start |
| Know what a setting does | [SETTINGS.txt](docs/xray-mt/SETTINGS.txt), with every default |
| Get rid of a black picture | Put `rs_screenmode borderless` into `Anomaly\appdata\user.ltx` |
| Find the cause of a fault | [SETTINGS.txt](docs/xray-mt/SETTINGS.txt), part 2: switch the new things off step by step |
| Find out why the game froze for a moment | Look for `* long frame` in the newest log in `Anomaly\appdata\logs` |
| Report a crash | Open an issue and add the newest files from `Anomaly\appdata\logs`. They can hold your Windows user name, so look through them first |

**For makers of mods and maps:** avoid places where dozens of bodies end up on top of each other. Bodies spread over an area cost far less, because they come to rest. Scripts that look for "Modded Exes MT" still find it.

## Build

Visual Studio 2026 with C++ and ATL/MFC, solution `src/engine-vs2026.sln`, configuration `DX11-AVX`. Get the submodule and the Git LFS files first. The build number on the screen is filled in by `git archive`; a build straight from a working folder shows "not from a commit".

## Credits

- **[@rohdejames-lgtm](https://github.com/rohdejames-lgtm)**: creator and lead of RSG Engine. The idea of a multi-core engine for GAMMA, the goals (70 fps with 160 NPCs, 40 fps with 200), the direction of the work, the decisions on what goes in, the test PCs, and testing
- **Claude (Anthropic)**: coding of the RSG Engine (X-Ray MT) changes, tests and report
- **[themrdemonized](https://github.com/themrdemonized/xray-monolith) and the contributors of the modded exes**: the engine this is built on. This branch also holds newer work of TheLostInPlace, vacwave, DissidentEast, Ozicom23, DarkSunRise, Devin Horowitz and others; every author is named in the commit history
- Ideas also came from Quark, NextRay, OGSR, IX-Ray and OpenXRay
- **GSC Game World**: the X-Ray engine and S.T.A.L.K.E.R.

## Licence

For non-commercial use only, see [License.txt](License.txt). This is a fan project and is not connected with GSC Game World.
