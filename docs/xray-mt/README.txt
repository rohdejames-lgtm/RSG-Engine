RSG ENGINE for S.T.A.L.K.E.R. Anomaly / GAMMA, version V1.8.8 (until 1.0.1: X-Ray MT)
Engine 5daa639b (on GitHub: a076b0c6), script add-on c54a6a6

WHAT THIS IS
An engine that spreads the work of big NPC fights over the cores of your processor, and a mod
that makes GAMMA's busiest scripts cheaper. Made for GAMMA 0.9.5.1 on Anomaly 1.5.3.
No mod of GAMMA is changed. In the Anomaly folder one program and 20 game files are replaced
and 20 files are added (step 2); that is why you make a backup first.
Version 1.0 was tested on Linux (Proton), V1.8.3 on one Windows PC. Numbers: TEST-RESULTS.txt.

NEW IN V1.8.8 (compared with V1.8.7)
- The game no longer stops when a person's body model was changed by a mod and he then uses a smart
  cover (a place where people look out and shoot from behind cover). A motion that the new model does
  not have is written to the log once and left out.
Nothing else was changed. Fps was not measured again. Tested on Linux only, not yet on Windows.

NEW IN V1.8.7 (compared with V1.8.3)
- For very large maps: a level.geom file of more than 2 GB loads. Before, the game crashed.
- A route search over more than 65,536 points can no longer crash the game.
- On levels of 4,194,304 AI points and more, a search for a place that nobody can reach ends after
  about 6 to 8 thousandths of a second, before it took up to about 4 seconds. Ways round an obstacle are
  also found when the goal is far away.
- For makers of animations: calm people can each have their own walk and run. Extra versions are
  named <name>_p1, <name>_p2 and so on; without them nothing changes. See SETTINGS.txt.
GAMMA's own maps are smaller than that. Fps there was not measured again with V1.8.7.

NEW IN V1.8.3 (compared with V1.5.1, the last public version)
Fps without and with the change, inside the same fight with about 150 NPCs on one PC:
- Lamp shadows at night use simpler copies of the bodies: 76.0 to 81.8. Bodies are posed once for
  all lamps: 74.3 to 77.5.
- Bullet and blood marks: 126.0 to 130.0.
- Processors with 16 or more equal cores: the game stays off the two best ones. Six fights with
  1 to 4 cores left free: 131.7 to 134.8; the two with 2 free show no sure gain alone (measured
  on one Ryzen 9 5950X only).
- Many small savings without a clear difference in fps. SETTINGS.txt says why each is in.
- 13 faults of the original engine repaired, most of them met only with an unusual call from a mod
  or an old save. SETTINGS.txt has the list, under NEW IN V1.8.3.
- The console command "rsg_settings best" puts every setting of this engine back to its default,
  "rsg_settings old" sets the way of GAMMA's engine, "rsg_settings list" shows them all.
- With MCM (Mod Configuration Menu) the same is on a page: main menu, "Mod Configuration Menu",
  "RSG Engine", with a switch for each main improvement and what it brought.
The loading screen (top, middle) and the debug screen (console command rs_stats 1, off again:
rs_stats 0) show "RSG Engine V1.8.8" and a funny line, another one at every start. The build number
stands in the log.

WHOEVER HAS AN OLDER VERSION
Do steps 2 to 4 below again, engine and mod are both new. Then type  rsg_settings best  once into the
console of the game (the key left of 1). The game keeps old values in user.ltx, and they hide the
newer defaults. Your graphics options and keys are not touched.

INSTALLER
Instead of the steps below there is one line for PowerShell. It makes a backup, installs engine and
mod, checks every file, and can undo it all. The line and how to read the script before it runs:
github.com/rohdejames-lgtm/RSG-Engine . It asks for administrator rights; that window of Windows
could not be tried in our tests.

WHAT IS IN HERE
1-engine      bin: the game program AnomalyDX11AVX.exe (DirectX 11, processor with AVX) and its
              .pdb file (only needed to read a crash). gamedata: the 214 game files that belong
              to this engine (scripts, shaders, settings texts).
2-mod         the mod "GAMMA Script Performance" for Mod Organizer
3-source      the changes against the public "modded exes" source: one file for the engine
              (folders src and gamedata), one for its tests, notes and examples; the list of
              changes with authors; the licence
SETTINGS.txt      the settings and what they do
TEST-RESULTS.txt  what was tested, with numbers, also what did not work
SHA256.txt        check sums of all files

INSTALL (try it on a copy of your GAMMA first)
1. Close the game and Mod Organizer. Copy your whole Anomaly folder, or at least copy these to
   a safe place: Anomaly\bin, Anomaly\gamedata, Anomaly\appdata\savedgames, Anomaly\appdata\user.ltx
2. Copy the contents of 1-engine into the Anomaly folder, so that bin goes into bin and gamedata
   into gamedata. Say yes to replacing files.
3. Copy the folder "GAMMA Script Performance" from 2-mod into the "mods" folder of Mod Organizer
   (in your GAMMA folder), press F5 in Mod Organizer and tick the mod. Its place in the list
   does not matter: it brings only file names no other mod has.
4. Delete the folder Anomaly\appdata\shaders_cache once. This is a precaution: the engine checks
   every stored shader against its source and builds changed ones again by itself. The game
   makes the folder again; the first start and the first load take longer.
5. Start the game as always from Mod Organizer, with "Anomaly (DX11-AVX)". The other programs in
   Anomaly\bin (DirectX 8, 9, 10, and DirectX 11 without AVX) are still GAMMA's own engine.
6. Look at the loading screen: "RSG Engine V1.8.8" must stand at the top. If it is
   missing, another engine runs. More is in the log (Anomaly\appdata\logs, the file
   xray_<your name>.log). Near its top stands
   "Modded Exes MT version" with the date of this build; GAMMA's own engine writes "MT-TEST
   version" there. After a game is loaded it has lines that start with [gamma_perf]. The one
   with "left alone:" must end with "-".
   If it names functions, another mod has changed those scripts; the mod then leaves them as
   they are, which is safe but slower.

ENGINE AND MOD BELONG TOGETHER
Use them only as a pair, and only from the same package.
- This engine stops a script that uses an NPC or item the game has already removed (GAMMA's
  engine paused the game with an error window or crashed). The mod holds the repairs for the
  scripts of GAMMA known to do that, so that timed events and saving go on.
- With an OLDER version of this mod, or with another mod that replaces the file axr_main.script,
  such a faulty script can make every save fail until an older save is loaded. The game says
  "NOT saved" on the screen, keeps the save from before, and does not change the level. If that
  happens: install the mod from this package and load an older save.
- The mod with GAMMA's own engine was not tested. Untick it when you go back.
- Script lanes (setting lua_lanes) need files of the mod; without it they do nothing.

FILES THAT GAMMA'S MODS ALSO HAVE
Mod Organizer gives the game a mod's file before a file of the same name in the Anomaly folder.
Of the 214 files in 1-engine\gamedata, enabled mods of GAMMA 0.9.5.1 have 17 of their own, and
those win, as they already do with GAMMA's own engine:
  scripts:  fakelens.script (Shader Driven Scopes), item_weapon.script (ammo converter),
            scopeRadii.script (GAMMA Scopes radius fixes), sim_squad_scripted.script (ZCP)
  shaders\r3: combine_2_naa.ps, common_functions.h (Atmospherics), common_iostructs.h,
            deffer_detail_s_flat.vs, deffer_tree_branch_bump-hq.vs, deffer_tree_branch_bump_d-hq.vs,
            deffer_tree_branch_flat.vs, models_selflight_det.s (Screen Space Shaders 24),
            effects_sun.s (Anomaly 1.5.3 Shaders Fix), fakescope.ps (Shader Driven Scopes),
            night_vision.h (Beef's NVG)
  and two editor files (scripts\.vscode) the game does not use.
What that means:
- Scripts and scope shaders: nothing new, the mods' versions are what GAMMA plays with.
- Grass: the public engine changed how grass is drawn on 17 December 2026, and the two grass
  shaders of Screen Space Shaders 24 are older than that. This engine was changed to take both
  kinds, so GAMMA's grass is drawn (compared in pictures in our tests).
- The four scripts this engine changed are in no mod of GAMMA: axr_main.script,
  _g_patches.script, aaaa_script_fixes_mp.script, lua_help_ex.script. If a mod YOU added has one
  of them, the game uses the mod's file. With another axr_main.script the mod above still
  protects saving; with another _g_patches.script or aaaa_script_fixes_mp.script games with
  long object numbers (see "Saves" below) do not work right. Ordinary games are not affected.
- GAMMA's launcher puts its own engine and game files into the Anomaly folder. After an update
  or repair of GAMMA do step 2 again (and step 4).

BACK TO THE OLD ENGINE
1. Untick the mod in Mod Organizer.
2. Delete Anomaly\bin and Anomaly\gamedata and put your backup of both in their place. Do not
   just copy the backup over them: 19 added shader files would stay, two of them grass shaders
   that only this engine understands.
3. Delete Anomaly\appdata\shaders_cache again.
4. If GAMMA was updated after you made the backup, run the update or repair of GAMMA's launcher now.
Settings: the new settings stay as lines in user.ltx; put your backup of user.ltx back if the
old engine complains about them.
Saves: in our test, one save of this engine opened in GAMMA's own engine, was saved there and
opened here again. Only that short game was tested, not a long one: keep a backup of your
saves. One known exception: a game with more than about 64,500 objects gives new objects long
numbers; such a save opens only in this engine (GAMMA's engine refuses it with a message), and
a few scripts of GAMMA mishandle objects with long numbers. An ordinary GAMMA game stays far
below that; it concerns very large maps. Keep a copy of an important save all the same.

IF SOMETHING GOES WRONG
First see SETTINGS.txt, part 2: how to switch the new behaviour off step by step.
Send the newest files from Anomaly\appdata\logs: the log, the file ending in _crash.log if there
is one, and the .mdmp file. With the .pdb file from 1-engine\bin the crash can be read exactly.
Black screen in Windows: on our Windows PC the picture stayed black in true fullscreen, with the
game running behind it. Not explained yet. Put this line into Anomaly\appdata\user.ltx:
  rs_screenmode borderless

CHECK SUMS
SHA256.txt lists every file. In Windows: certutil -hashfile <file> SHA256

LICENCE AND THANKS
RSG Engine was created and is led by rohdejames-lgtm (github.com/rohdejames-lgtm).
Based on X-Ray Monolith ("modded exes") by themrdemonized and contributors, on GSC Game World's
X-Ray engine. For non-commercial use only, see 3-source\License.txt. With changes by
TheLostInPlace, vacwave, DissidentEast, Ozicom23, DarkSunRise, Devin Horowitz and others; every
author is named in 3-source\commits.txt. Ideas also came from Quark, NextRay, OGSR, IX-Ray and
OpenXRay.
