# X-Ray MT

**An engine for S.T.A.L.K.E.R. Anomaly / GAMMA that spreads the work of big NPC fights over the cores of your processor.**

This is a fork of [xray-monolith ("modded exes")](https://github.com/themrdemonized/xray-monolith) by themrdemonized and many contributors. The original README is kept in [README-modded-exes.md](README-modded-exes.md).

![Loading screen on Windows](docs/xray-mt/pictures/windows-loading-screen.jpg)

| | |
|---|---|
| Version | 1.0.1, build `6e689514` |
| Made for | GAMMA 0.9.5.1 on Anomaly 1.5.3, DirectX 11, processor with AVX |
| State | **Test version.** Version 1.0 passed all its tests on Linux. The tests on Windows are not finished, and one crash is open, see [Known faults](#known-faults) |

## Results

Average fps in a 30-second fight, full GAMMA with all its mods. Every single run is listed, because every fight goes differently.

| NPCs in the fight | Engine that comes with GAMMA | X-Ray MT + mod | Goal |
|---|---|---|---|
| 52 | 11.0, 12.3, 13.8 | 310.2, 309.4, 302.0 | |
| 100 | 6.8, 6.9 | 252.1, 185.5, 216.9 | |
| 140 | not run | 124.9, 138.4, 142.9 | |
| **160** | 4.4 (a second run crashed) | 105.7, 118.2, 99.0, **111.3** | 70 fps: **reached** |
| **200** | 3.1, 2.6, 2.1 | 56.5, 58.0, 61.0, **58.2** | stable 40 fps: average reached, "stable" just missed |

Bold = version 1.0. The other runs are from the builds shortly before it (final8 for 52 to 140 NPCs, final10 for 160 and 200). There are no fights of this size with 1.0.1 yet; it differs from 1.0 only in the name it shows.

Read this with care:
- Measured on the Linux PC (Proton), window of 1280x720.
- "Engine that comes with GAMMA" is the build "Modded Exes MT-TEST 2026.12.13" that GAMMA 0.9.5.1 brings, **not** the newest release of the original project. It was run only 1 to 3 times per size, and it may do better on Windows.
- At 200 NPCs the slowest 1 % of frames fell to 38 fps in one run, and the engine's emergency brake ("priority AI") was active for about half of the time.
- On Windows only short fights with about 50 NPCs were measured so far: 277 fps (1.0) and 248 fps (1.0.1), and 106 fps in a run while other programs were busy.

## Test PCs

| | Linux PC | Windows PC |
|---|---|---|
| Processor | AMD Ryzen 9 5900X, 12 cores / 24 threads | AMD Ryzen 9 5950X, 16 cores / 32 threads |
| Graphics card | NVIDIA RTX 4070 Super 12 GB (all speed runs), RTX 2060 Super 8 GB (second test lane) | NVIDIA RTX 3080 Ti 12 GB |
| Memory | 64 GB | 96 GB |
| Mainboard | MSI MPG B550 Gaming Plus | MSI MEG X570 Godlike |
| System | Ubuntu 26.04.1, GE-Proton 11-19 | Windows 11 Pro |
| NVIDIA driver | 580.196.07 | 582.78 |

## What was changed

**More work beside the main thread**
- Moving, aiming and shooting of NPCs on 2 to 8 threads
- Hearing on 2 to 8 threads, and it starts earlier in the frame
- Starting and updating of sounds on extra threads
- Script lanes: copies of a costly script question run on other cores
- Tidying up of script memory beside the game
- Body poses, lights, particles, and bullet and blood marks prepared on extra threads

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

**Name on the screen (1.0.1)**
- The loading screen and the first line of the debug screen (`rs_stats 1`) show name, version and build

All settings and their defaults: [SETTINGS.txt](docs/xray-mt/SETTINGS.txt). What did not help or went wrong is in the [report](docs/xray-mt/testing/REPORT.md) too.

## How it was tested

A program plays the game with real key presses and mouse movements and checks the result.

| Version 1.0 on Linux | Result |
|---|---|
| Play tests: walking, fights, 160-NPC crowd, 8 level changes, saving and loading, anomalies, cars, graphics, sound, resolution | 12 of 12 passed |
| Save tests, also killing the game while it saves | 72 checks good, 0 bad |
| Small program tests | 76 of 76 passed |

On Windows, version 1.0 passed saving, loading, windows, cars, level changes and resolution changes without a crash. Some runs did not count because of mistakes in the test tools; they are listed as well.

**All logs**

| File | Content |
|---|---|
| [speed-runs-linux.txt](docs/xray-mt/testing/speed-runs-linux.txt) | the log of numbers: all 358 entries, from the first build on |
| [play-tests-linux.txt](docs/xray-mt/testing/play-tests-linux.txt) | every play test of version 1.0 and of the build before it |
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
| ![](docs/xray-mt/pictures/linux-camp-night.jpg) Camp at night (1.0, Linux) | ![](docs/xray-mt/pictures/windows-debug-screen.jpg) Debug screen in the starting room (1.0.1, Windows) |

## Known faults

- **Crash at a level change** (1.0.1, Windows, once): a particle still asked for a collision while the old level was being removed. Not repaired yet. Save before you change the level.
- **Freezes in the car test** (1.0.1, Windows): 706 frames over 100 ms in about 4.5 minutes, the longest 1.8 seconds, 53 fps on average. The test itself passed: 114 exits from a car, no crash. The cause is not known yet.
- **True fullscreen stayed black** on our Windows PC. Borderless works: put `rs_screenmode borderless` into `appdata\user.ltx`. Not explained yet.
- In one scene the ground is 9 to 21 % brighter than with GAMMA's engine. Not explained.
- Not tested: sessions of several hours and modpacks other than GAMMA. The tests listed here ran at 1280x720 (the resolution test also at 1024x768), so higher resolutions are open.

## Install

1. Make a backup of `Anomaly\bin`, `Anomaly\gamedata` and `Anomaly\appdata`.
2. Download the package from the [releases](../../releases) and follow its `README.txt` ([read it here](docs/xray-mt/README.txt)).
3. Start **Anomaly (DX11-AVX)**. The loading screen must show `X-RAY MT 1.0.1  build 6e689514`.

Engine and mod belong together. Always use both from the same package.

## Build

Visual Studio 2026 with C++ and ATL/MFC, solution `src/engine-vs2026.sln`, configuration `DX11-AVX`. Get the submodule and the Git LFS files first. The build number on the screen is filled in by `git archive`; a build straight from a working folder shows "not from a commit".

## Credits

- **[@rohdejames-lgtm](https://github.com/rohdejames-lgtm)**: ideas, goals and build paths
- **Claude (Anthropic)**: coding of the X-Ray MT changes, tests and report
- **[themrdemonized](https://github.com/themrdemonized/xray-monolith) and the contributors of the modded exes**: the engine this is built on. This branch also holds newer work of TheLostInPlace, vacwave, DissidentEast, Ozicom23, DarkSunRise, Devin Horowitz and others; every author is named in the commit history
- Ideas also came from Quark, NextRay, OGSR, IX-Ray and OpenXRay
- **GSC Game World**: the X-Ray engine and S.T.A.L.K.E.R.

## Licence

For non-commercial use only, see [License.txt](License.txt). This is a fan project and is not connected with GSC Game World.
