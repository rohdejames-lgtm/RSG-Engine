# RSG Engine

**An engine for S.T.A.L.K.E.R. Anomaly / GAMMA, built for big battles: about 200 NPCs fighting at once, at 84 fps on our test PC, where GAMMA's engine reached 4.3.** It spreads the work of the game over the cores of your processor and needs less memory.

**79 improvements are switched on, each with its own switch and a note on what it brought · 13 faults of the original engine are repaired · it arranges its work on your processor's cores by itself.**

Created and led by **[@rohdejames-lgtm](https://github.com/rohdejames-lgtm)** · Version **V1.8.7** · test version **V1.8.8** ([what is new](#test-version-v188)) · [all credits](#credits)

**[Install](#install) · [Many NPCs](#built-for-many-npcs) · [Processor cores](#how-it-uses-the-cores-of-your-processor) · [Settings](#settings-in-the-game) · [Repaired faults](#faults-of-the-original-engine-that-are-repaired) · [Test PC and load](#test-pc-and-load) · [Tests and limits](#how-it-was-tested) · [Older versions](docs/xray-mt/HISTORY.md)**

## GAMMA's engine and RSG Engine side by side

![All 25 scenes with both engines](docs/xray-mt/pictures/versus/overview.jpg)

| | Scene | GAMMA's engine, fps | RSG Engine, fps | Times |
|---|---|---|---|---|
| 1 | Rookie Village, morning | 175 | **186** | 1.06x |
| 2 | Open fields, noon | 110 | **173** | 1.6x |
| 3 | Rain | 179 | **196** | 1.09x |
| 4 | Thunderstorm | 171 | **184** | 1.08x |
| 5 | Sunset | 185 | **210** | 1.14x |
| 6 | Night with a torch | 101 | **157** | 1.5x |
| 7 | Fog at dawn | 158 | **227** | 1.4x |
| 8 | Scoped view | 188 | **239** | 1.27x |
| 9 | Anomaly field | 103 | **175** | 1.7x |
| 10 | 80 bodies on the ground | 102 | **206** | 2.0x |
| 11 | Battle, 50 people | 14.7 | **203** | 13.8x |
| 12 | Battle, 100 people | 5.9 | **156** | 26.4x |
| 13 | Battle, 200 people | 4.3 | **84** | 19.7x |
| 14 | Night battle, 80 people | 7.9 | **101** | 12.9x |
| 15 | Emission | 157 | **210** | 1.3x |
| 16 | Crowd of 100, no fight | 60 | **187** | 3.1x |
| 17 | Psi storm | 197 | **219** | 1.11x |
| 18 | Garbage: battle, 25 people | 93 | **194** | 2.1x |
| 19 | Garbage: mutant attack | 72 | **182** | 2.5x |
| 20 | Night battle, 150 people | 4.7 | **74** | 15.9x |
| 21 | Underground | 208 | **216** | 1.04x |
| 22 | Rostok, by the Bar | 158 | **219** | 1.4x |
| 23 | Great Swamp | 101 | **177** | 1.8x |
| 24 | Dark Valley: 150 people | 4.5 | **113** | 25.1x |
| 25 | Dark Valley: night, 40 | 43 | **128** | 3.0x |

How these were made: GAMMA as delivered with its own engine against RSG Engine with its script mod, at the same place, time and weather and with the same number of people placed the same way, one short run each (at least 5.5 seconds measured per scene) on one PC. The people act on their own, so no two fights are identical. In three large fights fewer people were still alive on RSG Engine's side when they were counted: scene 13: 157 against 193, scene 20: 90 against 150, scene 24: 110 against 145. That makes the work lighter there, so the factors of these scenes are somewhat too high; by how much was not measured. Wandering mutants differ too: in scenes 2, 6, 7 and 9 GAMMA's picture shows mutants close by that are missing in RSG Engine's, so a part of the gain there may come from that. All 25 scenes are shown, none was left out.

**In short:** RSG Engine was faster in 25 of 25 scenes. The gain is huge in fights and small in calm scenes, where the graphics card is the limit. The price: in calm scenes RSG Engine uses about twice the processor time per frame, spread over more cores ([load of every scene](#test-pc-and-load)). GAMMA's engine crashed twice during these runs, both times at scene 25; RSG Engine did not crash. Scenes 13, 24 and 25 were run again on both engines, because the counter was missing in two pictures and because of the crash. The last complete run counts.

Fights never go exactly the same way twice, so small differences mean nothing. "GAMMA's engine" is the one that GAMMA 0.9.5.1 brings, not the newest release of the original project.

<details>
<summary><b>All 25 pictures, side by side</b></summary>

**1. Rookie Village, morning**

![Rookie Village, morning: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/01.jpg)

**2. Open fields, noon**

![Open fields, noon: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/02.jpg)

**3. Rain**

![Rain: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/03.jpg)

**4. Thunderstorm**

![Thunderstorm: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/04.jpg)

**5. Sunset**

![Sunset: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/05.jpg)

**6. Night with a torch**

![Night with a torch: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/06.jpg)

**7. Fog at dawn**

![Fog at dawn: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/07.jpg)

**8. Scoped view**

![Scoped view: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/08.jpg)

**9. Anomaly field**

![Anomaly field: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/09.jpg)

**10. 80 bodies on the ground**

![80 bodies on the ground: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/10.jpg)

**11. Battle, 50 people**

![Battle, 50 people: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/11.jpg)

**12. Battle, 100 people**

![Battle, 100 people: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/12.jpg)

**13. Battle, 200 people**

![Battle, 200 people: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/13.jpg)

**14. Night battle, 80 people**

![Night battle, 80 people: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/14.jpg)

**15. Emission**

![Emission: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/15.jpg)

**16. Crowd of 100, no fight**

![Crowd of 100, no fight: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/16.jpg)

**17. Psi storm**

![Psi storm: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/17.jpg)

**18. Garbage: battle, 25 people**

![Garbage: battle, 25 people: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/18.jpg)

**19. Garbage: mutant attack**

![Garbage: mutant attack: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/19.jpg)

**20. Night battle, 150 people**

![Night battle, 150 people: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/20.jpg)

**21. Underground**

![Underground: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/21.jpg)

**22. Rostok, by the Bar**

![Rostok, by the Bar: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/22.jpg)

**23. Great Swamp**

![Great Swamp: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/23.jpg)

**24. Dark Valley: 150 people**

![Dark Valley: 150 people: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/24.jpg)

**25. Dark Valley: night, 40**

![Dark Valley: night, 40: GAMMA's engine on the left, RSG Engine on the right](docs/xray-mt/pictures/versus/25.jpg)

</details>

## What it does and why it is better

The original engine does much of the work of NPCs, scripts and drawing one after the other. In a big fight this work queues up and the fps drop. RSG Engine gives much of this work to the other cores and leaves out work whose result nobody uses.

| Part | What it brings |
|---|---|
| **Processor** | Moving, aiming, shooting and hearing of NPCs, sounds, body poses, physics of bodies, lights and lamp shadows run on several cores. Functions that scripts call often are shorter, and the mod makes GAMMA's busiest scripts cheaper |
| **Graphics card** | Bullet and blood marks take 0.16 ms of the card per frame instead of 0.6 ms (one fight with about 150 NPCs). Lamp shadows use simpler copies of the bodies. Screen copies that nothing reads are left out. One part costs the card a little more to save more on the processor: bodies posed once for all lamps |
| **Memory** | At most 9.3 GB reserved in a round of 8 level changes, 14.9 GB with GAMMA's engine (RAM and video memory together, one run each, measured with V1.5.0). Skies are loaded when the weather needs them, unused models are given back, textures go straight to the card where there is room |
| **Safety** | A crash while saving leaves the old save whole. A script that uses a removed NPC or item no longer stops the game. [Old faults](#faults-of-the-original-engine-that-are-repaired) are repaired |

It is made for big fights, nights with many lamps, and places with many bodies. Where your graphics card is already full, less work for the processor brings few fps.

### Built for many NPCs

Large fights are what this engine was made for. The same battles on both engines, on the [test PC](#test-pc-and-load):

| People placed | GAMMA's engine, fps | RSG Engine, fps |
|---|---|---|
| 50 | 14.7 | **203** |
| 100 | 5.9 | **156** |
| 150, at night | 4.7 | **74** |
| 200 | 4.3 | **84** |

RSG Engine did not crash in any of these scenes. 200 people is the most we compared; larger battles are not measured. In the battle of 200, 157 people were still alive on RSG Engine while the fps were measured and 193 on GAMMA's engine; at night it was 90 and 150. The engine makes room for many NPCs, it does not add any: how many you meet is up to the game and your mods.

### How it uses the cores of your processor

- **The work is shared out.** NPCs, sight, hearing, body poses, physics, lights, shadows and drawing run on many cores at once instead of waiting for one.
- **It keeps off the cores that Windows likes best.** Windows ranks the cores of a processor from best to worst. On processors with 16 or more equal cores, RSG Engine asks Windows to keep the game's work off the best two, so they stay free for everything else.
- **It sets itself up.** The engine asks Windows for the ranking at every start. You enter no core numbers. Processors with fewer cores, or with fast and slow cores, are left to Windows.
- **What it brings:** 131.7 to 134.8 fps with about 150 NPCs, about 2 %, in six fights with one to four cores left free, taken together. It was measured on one processor only, a Ryzen 9 5950X, and why it helps is not known for sure.
- **You can change it:** `mt_best_cores 0` leaves everything to Windows, `mt_best_cores 2` turns it on for other processors with enough cores, and `mt_best_cores_free` sets how many cores stay free. Two other ways are built in as well, but both were slower on our PC. If you try it on another processor, please tell us your numbers.

## Install

You need S.T.A.L.K.E.R. **GAMMA 0.9.5.1** (Anomaly 1.5.3) with Mod Organizer, DirectX 11 and a processor with AVX. A plain Anomaly without Mod Organizer is not supported. First copy your saves (`Anomaly\appdata\savedgames`) to a safe place.

### With one line

1. Close the game, its launcher and Mod Organizer.
2. Press the Windows key, type `powershell`, press Enter. A window with text opens.
3. Copy this line, right-click into the window to paste it, press Enter:

   ```powershell
   irm https://raw.githubusercontent.com/rohdejames-lgtm/RSG-Engine/xray-mt/installer/install.ps1 | iex
   ```

   ![The line in PowerShell](docs/xray-mt/pictures/install-1.png)

4. Windows asks for administrator rights; say Yes. They are needed because the game can lie in a protected folder. A new window opens.
5. The installer looks for your game on your drives. If it finds several, type the number of the right one. Before you type `Y`, check the line "Game"; if it is the wrong folder, type `O`.
6. It shows what it will change and asks once. Nothing in your game is changed before you type `Y`.

   ![What will be changed, and the question](docs/xray-mt/pictures/install-2.png)

7. It makes a backup in the folder `RSG-Engine-Backup` beside your Anomaly folder, copies engine and mod, switches the mod on and checks every file. If something goes wrong, it puts everything back. At the end it says "Done".

   ![Done](docs/xray-mt/pictures/install-3.png)

8. Start "Anomaly (DX11-AVX)" from Mod Organizer. The first start takes longer. The top of the loading screen must show **`RSG Engine V1.8.7`**.

**You would rather read it first?** The line runs a text from the internet, so it is fair to look before. The script is [installer/install.ps1](installer/install.ps1). These three lines load it, show it and then run it:

```powershell
irm https://raw.githubusercontent.com/rohdejames-lgtm/RSG-Engine/xray-mt/installer/install.ps1 -OutFile "$HOME\Downloads\rsg-install.ps1"
notepad "$HOME\Downloads\rsg-install.ps1"
powershell -NoProfile -ExecutionPolicy Bypass -File "$HOME\Downloads\rsg-install.ps1"
```

"Bypass" counts only for this one start. The installer takes the release only from this page, compares its check sum, sends no data about you or your PC, and changes no Windows or antivirus setting. If the game was not found, add `-GamePath "D:\Games\Anomaly"` (with your folder) to the last line.

**Not tested:** Windows' own window that asks for administrator rights could not be tried in our tests. Instead, the same script ran in a normal PowerShell window on a folder with real GAMMA files: installing, checking every file and going back all worked. If the line does not work for you, install by hand.

### Test version V1.8.8

**Not yet tested on Windows.** The line above installs V1.8.7; V1.8.8 is only put in by hand: take `rsg-engine-1.8.8.zip` from the [releases](../../releases) and follow the steps below. The loading screen then shows `RSG Engine V1.8.8`.

- **New:** the game no longer stops when a mod has changed a person's body model and he then uses a smart cover (a place where people look out and shoot from behind cover). Nothing else was changed.
- **Tested:** three short runs on Linux (Wine) with smart covers: 15, 15 and 14 of 15 checks passed, no crash. In one run the person with the unchanged body did not fire; in the two others he did. Fps was not measured again.
- If V1.8.7 runs well for you, there is no hurry to update.

### By hand

1. **Close** the game and Mod Organizer.
2. **Make a backup** of `Anomaly\bin`, `Anomaly\gamedata` and `Anomaly\appdata`. You need it to go back.
3. **Download** `rsg-engine-1.8.7.zip` from the [releases](../../releases) and unpack it.

   ![The unpacked package](docs/xray-mt/pictures/install-4.png)

4. **Copy the engine:** put the contents of `1-engine` into your `Anomaly` folder, so that `bin` goes into `bin` and `gamedata` into `gamedata`. Say yes to replacing files.
5. **Copy the mod:** put the folder `GAMMA Script Performance` from `2-mod` into the `mods` folder in your GAMMA folder (the folder Mod Organizer is in). Press F5 in Mod Organizer and tick the mod.

6. **Delete** the folder `Anomaly\appdata\shaders_cache` once. The game makes it again.
7. **Start** "Anomaly (DX11-AVX)" from Mod Organizer and look at the top of the loading screen. If **`RSG Engine V1.8.7`** is missing, another engine is running.

   ![The loading screen with the version](docs/xray-mt/pictures/install-6.png)

Engine and mod belong together: always use both from the same package. After an update or repair with GAMMA's launcher install again, because the launcher puts its own engine back.

### Going back

**Installed with the line:** close the game and Mod Organizer and paste this. Say Yes to Windows, then type `Y`. It brings back what was there before: if you had put in an older RSG Engine by hand, you get that one. If it says files were changed after the installation (usually by a GAMMA update), type `K` and then run the update or repair of GAMMA's launcher.

```powershell
& ([scriptblock]::Create((irm https://raw.githubusercontent.com/rohdejames-lgtm/RSG-Engine/xray-mt/installer/install.ps1))) -Uninstall
```

![The files from before are back](docs/xray-mt/pictures/install-7.png)

**Installed by hand:** untick the mod, delete `Anomaly\bin` and `Anomaly\gamedata`, put your backup of both in their place and delete `shaders_cache` again. If GAMMA was updated after the backup, run the update or repair of its launcher afterwards.

**Your saves:** saves of an ordinary GAMMA game opened in the old engine in a short test. Keep a copy of them anyway; details are in [README.txt](docs/xray-mt/README.txt).

### Updating from an older version

1. Install as above, with the line or by hand. Engine and mod are both new.
2. In the game, open the console (the key left of 1) and type `rsg_settings best`, or press "Best settings" on the page described below.

Step 2 matters: the game keeps old values in `user.ltx`, and they hide newer defaults. Your graphics options, keys and other settings of the original game are not touched.

## Settings in the game

You need none of them to play. If you use MCM (Mod Configuration Menu), there is a page: main menu, "Mod Configuration Menu", "RSG Engine". It has two buttons, "Best settings" and "Old way" (as GAMMA's engine does it), and a switch for each main improvement.

![The page RSG Engine in MCM](docs/xray-mt/pictures/mcm.jpg)

These 79 improvements are on; open a group to see them. The numbers are fps **without, then with** the switch, turned off and on inside the same running fight with about 150 NPCs on the test PC below, unless the line says otherwise.

- "Older test" means our first test PC (12 cores, Linux).
- "The next one" and "the one above" mean the line beside it: they were measured together.
- "No clear difference" means the gain was smaller than such a fight can show.
- The gains do not add up. Your PC will give other numbers.

<details>
<summary><b>Drawing</b> (25)</summary>

| Improvement | What it brought, or why it is in | Name in the console |
|---|---|---|
| Drawing on many cores | Older test, 3 fights each: 114 to 139 fps off, 139 to 185 fps on. | `r2_mt_render` |
| Moving things on many cores | 143.2 to 148.2 fps (5 fights). | `r2_mt_render_dynamic` |
| Body poses without waiting | With 7 others, older test: 78.1 to 95.1 fps at 160 NPCs. | `mt_bones_no_wait` |
| Lights prepared on other cores | With 7 others, older test: 78.1 to 95.1 fps at 160 NPCs. | `r2_mt_calculate_lights` |
| Smoke and fire shapes on other cores | With 7 others, older test: 78.1 to 95.1 fps at 160 NPCs. | `r2_mt_particle_vertices` |
| Smoke and fire written directly | 116.5 to 120.0 fps (2 fights). | `r2_particles_direct` |
| Only the bones a body part has | 134.6 to 137.9 fps (5 fights). | `r2_bones_used_only` |
| Sky drawn before the wait | 132.9 to 136.3 fps (2 fights). | `r2_sky_before_wait` |
| Marks on bodies on another core | Older test, 200 NPCs: took 1.5 to 2.7 ms a frame off the core that draws. | `r2_mt_wallmarks` |
| Marks on up to four cores | With the next one: 106.8 to 130.8 fps (2 fights). | `r2_mt_wallmarks_parts` |
| Marks written directly | With the one above: 106.8 to 130.8 fps (2 fights). | `r2_wallmarks_direct` |
| Marks: shared corners sent once | With the next one: 126.0 to 130.0 fps. | `r2_wallmarks_indexed` |
| Marks only on bodies in view | With the one above: 126.0 to 130.0 fps. | `r2_wallmarks_seen_bodies` |
| Hits on bodies worked out together | With one script switch, older test: 0.43 ms less at the start of a frame. | `mt_wallmarks` |
| Old marks looked for only when due | With 7 other small ones: 126.0 to 129.4 fps, no clear difference. Kept: it skips a search that finds nothing in most frames. | `r2_wallmarks_when_due` |
| Body marks checked twice a second | With 5 others: 133.9 to 135.9 fps, no clear difference. Kept: it skips a search that finds nothing in most frames. | `r2_body_marks_wait` |
| Shadow lists keep their memory | With 5 others: 133.9 to 135.9 fps, no clear difference. Kept: it saves freeing and growing the lists for every shadow map. | `r2_keep_draw_lists` |
| Scope copies only when used | With 5 others: 133.9 to 135.9 fps, no clear difference. Kept: it saves two full-screen passes, 0.11 ms of card time in an older log. | `r2_ssfx_pos_when_read` |
| No lamp shadow pass without lamps | With 5 others: 133.9 to 135.9 fps, no clear difference. Kept: it saves up to three full-screen draws when no lamp is near. | `r2_ssfx_sss_ext_skip` |
| Screen copies only when read | With 5 others: 133.9 to 135.9 fps, no clear difference. Kept: it saves up to two full-screen copies a frame. | `r2_copies_when_read` |
| Faster sorting of draw lists | With 5 others: 133.9 to 135.9 fps, no clear difference. Outside the game the sort took 6 to 38 % less time, same order. | `r2_sort_keys` |
| Last frame's place only when needed | With 7 other small ones: 126.0 to 129.4 fps, no clear difference. Kept: it skips sums whose result nothing reads. | `r2_prev_matrix_when_read` |
| Motion keys unpacked only when used | With 7 other small ones: 126.0 to 129.4 fps, no clear difference. Kept: it skips unpacking that nothing uses. | `r2_first_key_when_added` |
| Faster test of what is in view | Not measured alone. Same answers; may help a little everywhere. | `fast_frustum` |
| Reflex waits before the mouse | Not measured. No more fps expected: may shorten the delay between hand and picture. | `reflex_sleep_first` |

</details>

<details>
<summary><b>Night and lamps</b> (7)</summary>

| Improvement | What it brought, or why it is in | Name in the console |
|---|---|---|
| Lamp shadows on many cores | Night: 48.6 to 74.2 fps. | `r2_mt_lamps_ahead` |
| Lamp shadows off the drawing core | Night: 39.3 to 48.2 fps (3 fights). | `r2_mt_lamp_casters` |
| No shadows for lamps out of view | Night: 45.8 to 47.2 fps (6 fights). | `r2_lamp_skip_offscreen` |
| Only shadows that fall into view | Night: 68.2 to 73.1 fps (2 fights). | `r2_lamp_casters_in_view` |
| Simpler meshes for lamp shadows | Night: 76.0 to 81.8 fps. | `r2_lamp_caster_lists` |
| Bodies posed once for all lamps | Night, 150 people: 74.3 to 77.5 fps. With 40: no clear difference. | `r2_lamp_skin_once` |
| Lamp shadow maps in groups of three | Night: 79.0 to 79.5 fps, no clear difference. Kept: the card changes less often between writing and reading. | `r2_lamp_atlas_group` |

</details>

<details>
<summary><b>NPCs</b> (21)</summary>

| Improvement | What it brought, or why it is in | Name in the console |
|---|---|---|
| Important NPCs think first | No fps number: it acts only when frames get too long. | `ai_priority` |
| NPC actions on many cores | Older test with the next one, 200 NPCs: 16 to 17 fps off, 19 to 22 fps on. | `mt_npc_act` |
| Hearing on many cores | With the one above, 100 NPCs, older test: 56 to 86 fps off, 77 to 108 fps on. | `mt_hearing` |
| Hearing starts earlier | With 7 others, older test: 78.1 to 95.1 fps at 160 NPCs. | `mt_hearing_ahead` |
| Sight lines stop at the first wall | With 7 others, older test: 78.1 to 95.1 fps at 160 NPCs. | `sight_rays` |
| How well NPCs see, by the engine | Older test: that part of an NPC's thought took 87 microseconds, not 119. | `ai_visible_native` |
| Scripts not asked twice for a plan | With 7 others, older test: 78.1 to 95.1 fps at 160 NPCs. | `ai_planner_answers` |
| The dead left out of enemy checks | With the next one: 38.3 to 42.4 fps among hundreds of bodies. | `ai_answers_leave_dead` |
| Crowds: records on many cores | With the one above: 38.3 to 42.4 fps among hundreds of bodies. | `mt_net_update_crowd` |
| Enemy rules looked at in turns | With 5 others: 127.6 to 129.2 fps, no clear difference. Kept: it skips looks that find nothing new. | `ai_answers_look_spread` |
| NPC records only when changed | With 5 others: 127.6 to 129.2 fps, no clear difference. Kept: it skips writing the same values again. | `net_update_when_changed` |
| Pick-up search only near you | With 5 others: 127.6 to 129.2 fps, no clear difference. Kept: it asks for a few things near you, not the whole view. | `actor_pickup_near_search` |
| NPCs with a free way look less often | With 5 others: 127.6 to 129.2 fps, no clear difference. Kept: it skips a search whose answer cannot have changed. | `ai_obstacle_clear_time` |
| Faster look-up of what an NPC saw | With 7 other small ones: 126.0 to 129.4 fps, no clear difference. Kept: it finds the same entry with less reading. | `ai_sight_find_by_pointer` |
| Forget only what can have been seen | With 7 other small ones: 126.0 to 129.4 fps, no clear difference. Kept: it skips a round through all NPCs that finds nothing. | `vision_forget_known_only` |
| Body physics on many cores | With the next one: 37.2 to 44.8 fps among hundreds of bodies. | `ph_islands_parallel` |
| Heaps of bodies stay asleep | With the one above: 37.2 to 44.8 fps among hundreds of bodies. | `ph_heap_wake_speed` |
| Ragdoll sums eight at a time | Crowd battle: no clear difference. Outside the game up to 4.9 times as fast. Kept: same results bit for bit. | `ph_solver_rows8` |
| Smaller random generator for physics | With 7 other small ones: 126.0 to 129.4 fps, no clear difference. Kept: the order is as random as before, for less work. | `ph_quick_shuffle` |
| Limit for physics catching up | No fps number: at most 15 ms of physics per frame after a slow frame. | `ph_step_budget` |
| Limit for placing new bodies | No fps number: at most 15 ms per frame for finding room for new bodies. | `ph_activate_budget` |

</details>

<details>
<summary><b>Scripts</b> (8)</summary>

| Improvement | What it brought, or why it is in | Name in the console |
|---|---|---|
| Sight question answered on any core | Older test, 200 NPCs: 1.5 ms a frame less in its part, in 7 of 7 fights. | `lua_lanes` |
| Script memory tidied between frames | Older test, 200 NPCs: longest frame better in 3 of 3 fights. | `lua_gc_pace` |
| Shorter ways for scripts | With the next one: 129.9 to 133.5 fps (4 fights). | `lua_near_tables` |
| Settings file answers remembered | With the one above: 129.9 to 133.5 fps (4 fights). | `ini_text_cache` |
| Faster functions for scripts | With the next one: 130.8 to 132.2 fps (8 fights). | `script_quick_calls` |
| Names looked up faster | With the one above: 130.8 to 132.2 fps (8 fights). | `shared_str_near` |
| Script windows updated once a frame | With one drawing switch, older test: 0.43 ms less at the start of a frame. | `ui_script_dialogs_once` |
| Script errors do not stop the game | Not a speed switch: a repair. Leave it on, this add-on needs it. | `lua_dead_object_error` |

</details>

<details>
<summary><b>Loading and saving</b> (10)</summary>

| Improvement | What it brought, or why it is in | Name in the console |
|---|---|---|
| Saving beside the game | Not measured in the game; may shorten the halt when you save. | `mt_save` |
| Files of new NPCs read ahead | Longest frames in walks with a cold disk: 117 and 235 ms on; 174, 208 and 278 ms off. No sure gain. Kept: files are read before an NPC appears, nothing extra is loaded. | `spawn_files_ahead` |
| Camera effects kept in memory | One opening of such a file took 445 ms in a recorded fight; now none is opened in play. Switching off counts from the next start. | `anims_in_memory` |
| Known files opened ahead | Not measured; may help against halts at the first use of a file. Counts from the next start of the game. | `files_warm_list` |
| Weapon hand models when needed | With 7 other small ones: 126.0 to 129.4 fps, no clear difference. Kept: it skips loading a model nobody sees. | `weapon_hud_when_needed` |
| Trade lists worked out once | With 7 other small ones: 126.0 to 129.4 fps, no clear difference. Kept: it saves work when NPCs appear. | `trade_lists_once` |
| Window layout files read once | Not measured; may help when windows with many items open. | `ui_xml_once` |
| Unused models given back | Most memory in a round of level changes: 10.3 GB without, 9.3 GB with. | `r__models_idle_levels` |
| Skies loaded when needed | Most memory in a round of level changes: 14.8 GB without, 10.6 GB with. | `r4_skies_when_needed` |
| Textures straight to the video card | About 3 GB of textures waited in RAM without, 24 MB with. | `r4_textures_direct` |

</details>

<details>
<summary><b>Sound</b> (4)</summary>

| Improvement | What it brought, or why it is in | Name in the console |
|---|---|---|
| Sound update beside the game | Older test, 3 fights each: 37 to 64 fps off, 79 to 95 fps on. | `snd_mt_update` |
| Sound changes handed over together | With 5 others: 127.6 to 129.2 fps, no clear difference. Kept: it saves work of the sound cores; no fps were expected. | `snd_batch_updates` |
| Limit for behind-a-wall checks | With 5 others: 127.6 to 129.2 fps, no clear difference. Kept: it did no harm. | `snd_occlusion_budget` |
| Sound memory taken when needed | About 105 MB in use in a round of level changes, where the old way takes 512 MB at the start. Counts from the next start of the game. | `snd_cache_on_demand` |

</details>

<details>
<summary><b>Large maps</b> (3)</summary>

| Improvement | What it brought, or why it is in | Name in the console |
|---|---|---|
| Nearest walkable spot found nearby | Not measured: GAMMA's levels are small. May help on very large maps, where the old way goes through all spots of the level. | `ai_vertex_search` |
| Collision tree built directly | Not measured as fps: about 112 bytes less memory per triangle while a level loads. Counts from the next level load. | `cdb_direct_build` |
| Travel table stays in its file | Saves 8 bytes for each AI node: 403 MB on a map with 50 million nodes. Nothing on GAMMA's levels. Counts from the next level load. | `ai_pack_table_in_file` |

</details>

<details>
<summary><b>Processor cores</b> (1)</summary>

| Improvement | What it brought, or why it is in | Name in the console |
|---|---|---|
| Engine places its work on the cores | 16-core Ryzen: 131.7 to 134.8 fps (6 fights with 1 to 4 cores left free; the 2 with the default of 2 alone show no sure gain). By itself only on processors with 16 or more equal cores; others were not measured. | `mt_best_cores` |

</details>

<details>
<summary><b>Tried and left off</b> (11)</summary>

| Switch | Why it is off | Name in the console |
|---|---|---|
| Routes of several NPCs at once | Off: no gain shown. Alone 132.0 to 134.1 fps, with the effects switch 117.0 to 114.5. May help on very large maps. | `mt_paths` |
| Effects updated on many cores | Off: no gain shown. Alone 125.3 to 127.1 fps, with the routes switch 117.0 to 114.5. May help where many effects burn. | `mt_particles_split` |
| Bullet lines on other cores | 135.4 to 129.5 fps: slower, so it is off. Kept as a switch for trying on other PCs. | `mt_bullets_rays` |
| Bullet script looked up once | 123.1 to 121.9 fps, no clear difference; it leaned slower twice, so it is off. | `bullet_update_lookup_once` |
| NPC sight before their updates | 126.4 to 121.9 fps: slower, so it is off. Kept as a switch for trying on other PCs. | `ai_think_ahead` |
| Best weapon worked out once a frame | 146.0 to 146.4 fps: no gain, and scripts of mods can notice it. So it is off. | `ai_best_weapon_frame_cache` |
| Object records always on many cores | No gain in fights. Its form for crowds is on (see NPCs). | `mt_net_update` |
| Game work on a thread of its own | No gain measured. | `mt_game_thread` |
| Scripts call the engine directly | Older test: no gain shown, a middle frame took 16.19 against 16.34 ms. | `lua_trace_engine_calls` |
| NPC checks answered by rules | Older test: no time saved, 3.15 ms without and 3.16 ms with. | `ai_evaluator_rules` |
| Frame limit sleeps | Off, because not measured. May save power when you use a frame limit. | `r__framelimit_sleep` |

</details>

Every setting with its default: [SETTINGS.txt](docs/xray-mt/SETTINGS.txt). Useful in the console: `rs_stats 1` shows fps and engine times, `rsg_settings list` shows all settings of this engine.

## Faults of the original engine that are repaired

While testing, we searched the original engine for faults of one kind: safety checks that do nothing in the version players get, so a wrong value goes on and causes trouble later. These 13 are in the original engine's source (themrdemonized's X-Ray Monolith, as of 21 December 2026) and are repaired in RSG Engine V1.8.3. Most need an unusual call from a mod or an old save, so many players never meet them.

| Fault in the original engine | What it could do | In the game |
|---|---|---|
| A script gives the weapon back once too often (`restore_weapon`) | The weapon keys stop working: no other weapon can be drawn, and the present one goes away | Tested: GAMMA's engine fails, RSG Engine passes |
| A sound file that is not 44100 Hz. GAMMA has at least 17 music files like that | A half-built sound; can crash when it is played | RSG Engine passes; not tried on GAMMA's engine |
| A save names an ammunition or grenade type the weapon no longer has, for example after a mod update | Can crash each time that save is loaded | Read, not tested |
| A save names a scope the weapon no longer has | Can crash when the weapon is drawn | Read, not tested |
| A script removes objects while it walks through all objects (`iterate_objects`). One GAMMA script does it with some old saves | Can crash or skip objects | RSG Engine passes; not tried on GAMMA's engine |
| Removing one story note (`alife():disable_info`) | Every later note is removed as well | Tested: GAMMA's engine fails, RSG Engine passes |
| Removing a box or body with about 650 items or more | The game stops with an error | RSG Engine passes; not tried on GAMMA's engine |
| An NPC's list of dangers changes while one is chosen | He can use a danger that is no longer there | Read, not tested |
| `get_scope_ui` on a weapon without a scope picture | Crash | RSG Engine passes; not tried on GAMMA's engine |
| `set_ammo_type` with a type the weapon does not have | The game stops with an error | Tested: GAMMA's engine stops, RSG Engine passes |
| `play_hud_motion` on something that is not an item | Crash | RSG Engine passes; not tried on GAMMA's engine |
| `unregister_member` with an NPC who is not in that squad | Can crash or damage memory | Read, not tested |
| `get_element_by_bone_id` with a bone that does not exist | Can crash | Read, not tested |

"Read, not tested" means the fault and its repair were checked in the source code only. Two rarer ones are known and not repaired yet: a script moving an item in the same moment it gives the item away, and a car being destroyed while the player is stuck in it.

This is no criticism: the original engine is what RSG Engine is built on, and the repairs are free for anyone to take over.

## Test PC and load

| | |
|---|---|
| Processor | AMD Ryzen 9 5950X, 16 cores / 32 threads |
| Graphics card | NVIDIA RTX 3080 Ti 12 GB, driver 582.78 |
| Memory | 96 GB DDR4-3400 |
| Mainboard | MSI MEG X570 GODLIKE |
| System | Windows 11 Pro, game on a SATA SSD |
| Picture | tests at 1920x1080 borderless, monitor 2560x1440 |

What the game used in each scene, always **GAMMA's engine / RSG Engine**:

| | Scene | Processor, % | Processor time per frame, ms | RAM, GB | Graphics card, % |
|---|---|---|---|---|---|
| 1 | Rookie Village, morning | 7 / 15 | 12 / 25 | 10.5 / 1.9 | 97 / 97 |
| 2 | Open fields, noon | 7 / 17 | 19 / 31 | 10.0 / 1.9 | 70 / 100 |
| 3 | Rain | 7 / 13 | 12 / 22 | 10.2 / 2.0 | 92 / 99 |
| 4 | Thunderstorm | 7 / 14 | 14 / 24 | 10.4 / 2.0 | 98 / 100 |
| 5 | Sunset | 7 / 17 | 12 / 26 | 10.4 / 2.0 | 90 / 100 |
| 6 | Night with a torch | 7 / 16 | 21 / 33 | 10.4 / 2.0 | 68 / 99 |
| 7 | Fog at dawn | 6 / 18 | 13 / 26 | 10.4 / 2.1 | 77 / 99 |
| 8 | Scoped view | 6 / 17 | 11 / 23 | 10.4 / 2.1 | 84 / 100 |
| 9 | Anomaly field | 7 / 21 | 21 / 38 | 10.4 / 2.1 | 62 / 99 |
| 10 | 80 bodies on the ground | 6 / 20 | 20 / 31 | 11.0 / 2.3 | 50 / 100 |
| 11 | Battle, 50 people | 4 / 26 | 94 / 41 | 10.5 / 2.4 | 38 / 99 |
| 12 | Battle, 100 people | 4 / 26 | 201 / 54 | 10.3 / 2.6 | 19 / 87 |
| 13 | Battle, 200 people | 4 / 29 | 274 / 108 | 10.5 / 2.8 | 27 / 56 |
| 14 | Night battle, 80 people | 4 / 25 | 170 / 78 | 10.2 / 2.9 | 29 / 98 |
| 15 | Emission | 7 / 17 | 14 / 26 | 10.1 / 2.9 | 80 / 98 |
| 16 | Crowd of 100, no fight | 7 / 26 | 37 / 45 | 10.4 / 2.5 | 30 / 98 |
| 17 | Psi storm | 7 / 17 | 12 / 25 | 10.3 / 2.3 | 93 / 100 |
| 18 | Garbage: battle, 25 people | 7 / 24 | 23 / 39 | 10.2 / 2.6 | 47 / 100 |
| 19 | Garbage: mutant attack | 6 / 21 | 27 / 37 | 10.1 / 2.6 | 46 / 98 |
| 20 | Night battle, 150 people | 5 / 27 | 341 / 119 | 10.1 / 3.0 | 31 / 96 |
| 21 | Underground | 6 / 13 | 9 / 20 | 10.1 / 2.6 | 98 / 98 |
| 22 | Rostok, by the Bar | 7 / 19 | 14 / 27 | 10.1 / 2.7 | 80 / 97 |
| 23 | Great Swamp | 7 / 15 | 21 / 28 | 10.1 / 2.5 | 51 / 87 |
| 24 | Dark Valley: 150 people | 4 / 26 | 272 / 74 | 10.6 / 3.1 | 3 / 73 |
| 25 | Dark Valley: night, 40 | 7 / 26 | 52 / 65 | 10.6 / 3.4 | 31 / 99 |

A faster engine can show **more** processor %, because it makes more frames in the same second and uses more cores at once; the fair number is the processor time per frame, all cores added up.

Processor % is the game's share of all 32 threads, so one busy thread is about 3 %. RAM is what the game holds in memory. Graphics card % is for the whole card. Part of the RAM saving is textures that now lie only on the graphics card, so more video memory is in use: 6.2 to 8.7 GB of the whole card with RSG Engine, 2.8 to 6.1 GB with GAMMA's engine. RAM and video memory reserved by the game together are still lower: 8.5 to 12.2 GB against 13.4 to 16.7 GB.

## How it was tested

A program plays the game with real key presses and mouse movements and checks the result. The round of V1.8.3 on the PC above:

| 26 December 2026, 1920x1080 | Result |
|---|---|
| 18 play tests: fights, crowd battle, walking, 8 level changes, saving and loading, anomalies, emission, marks, menus and windows, dead bodies, changes of the resolution, weapons, repaired faults, settings page, car | all passed, no crash |
| 8 save tests: the game is closed by force, crashes or loses its folder while it saves | 142 checks good, 0 bad |

**The crowd battle, about 160 people and new ones all the time for 5 minutes,** varies a lot from run to run: 35 fps in the full round, while other programs were working on the PC, then 65 and 77 fps on a quiet PC. V1.8.0 reached 50 and 65 fps in the same way. The longest frame was about 230 ms during the fight and 310 ms while the crowd was made.

**The long session.** On 27 December 2026 a program played V1.8.3 for 3 hours and 11 minutes in one go: walking, 46 fights, 112 kills, 16 loads, 15 level changes on 11 levels, trading, sleeping, 2 emissions. No crash, no freeze, no script error. The average stayed between 179 and 227 fps in every half hour, the longest frame was 76 ms. RAM in use was 3.0 GB at most. **Memory reserved in total rose slowly,** from about 9 GB in the first minutes to 12.9 GB at the end (13.1 GB at most); part of that is textures of the levels in between. A tour of 16 level changes on both engines showed the same slow rise in both: in the second half, between two visits to the same level, RSG Engine went from 9.68 to 9.72 GB and GAMMA's engine from 15.35 to 15.46 GB. Not all of the rise in the long session is explained, and where it stops in longer ones is not known. The player died once, and about a dozen bodies did not open with F.

**What did not work:** eleven switches are off because they were slower, showed no gain or were not measured, see "Tried and left off" above. For example, bullet lines on other cores: 135.4 fps without, 129.5 with. Others were taken out again. Failed runs are in the [logs](docs/xray-mt/testing) too.

**Known limits**

- **Single long frames** can happen when hundreds of NPCs and things appear at once. A frame of more than 250 ms leaves a line `* long frame` in the log; please send it to us.
- **Many bodies in one spot** still cost fps.
- **A dead body sometimes does not open with F** in fights; a second try or another body works. The same happens with GAMMA's own engine.
- **A car that is hit too often explodes** and is removed after about 50 seconds, as in the original game.
- **True fullscreen stayed black** on the test PC. Borderless works: put `rs_screenmode borderless` into `Anomaly\appdata\user.ltx`. Not explained.
- In one scene the ground was 9 to 21 % brighter than with GAMMA's engine (version 1.0, Linux). Not explained.

**Not tested**

- Other PCs: V1.8.3 ran on this one only. Version 1.0 was also tested on a Linux PC
- Graphics cards with less memory or from other makers
- Sessions of more than about 3 hours
- Very large maps (5x5 km): only parts were tested, not a complete map
- Modpacks other than GAMMA

Crash or freeze? Open an issue with the newest files from `Anomaly\appdata\logs`. They can hold your Windows user name, so look through them first.

More: [test results](docs/xray-mt/TEST-RESULTS.txt), [full report](docs/xray-mt/testing/REPORT.md), [raw logs](docs/xray-mt/testing), [older versions](docs/xray-mt/HISTORY.md).

## Credits

- **[@rohdejames-lgtm](https://github.com/rohdejames-lgtm)**: creator and lead of RSG Engine. The idea of a multi-core engine for GAMMA, the goals, the direction of the work, the decisions on what goes in, the test PCs, and testing
- **[themrdemonized](https://github.com/themrdemonized/xray-monolith) and the contributors of the modded exes**: the engine this is built on. This branch also holds newer work of TheLostInPlace, vacwave, DissidentEast, Ozicom23, DarkSunRise, Devin Horowitz and others; every author is named in the commit history. The original README is kept in [README-modded-exes.md](README-modded-exes.md)
- **The GAMMA team and the authors of its mods**: the game this engine is made for
- **GSC Game World**: the X-Ray engine and S.T.A.L.K.E.R.
- **Claude (Anthropic)**: coding of the RSG Engine (X-Ray MT) changes, tests and report
- Ideas also came from Quark, NextRay, OGSR, IX-Ray and OpenXRay

## Licence

For non-commercial use only, see [License.txt](License.txt). This is a fan project and is not connected with GSC Game World.

<details>
<summary><b>For makers of mods and maps, and for building it yourself</b></summary>

Avoid places where dozens of bodies end up on top of each other: bodies spread over an area cost far less, because they come to rest. Scripts that look for "Modded Exes MT" still find it.

To build: Visual Studio 2026 with C++ and ATL/MFC, solution `src/engine-vs2026.sln`, configuration `DX11-AVX`. Get the submodule and the Git LFS files first. The build number on the screen is filled in by `git archive`; a build straight from a working folder shows "not from a commit".

</details>
