<h1 align="center"><picture><source media="(prefers-color-scheme: dark)" srcset="imgs/banner-dark.png"><img src="imgs/banner-light.png" width="600" alt="Portal VR Complete"></picture></h1>

<p align="center"><b>Play Portal 2 in VR. A continuation of the Portal 2 VR mod with room-scale, reworked portals, VR menus and its own launcher.</b></p>

<p align="center">
<a href="https://github.com/EPOS05/PortalVR-Complete/releases/latest/download/PortalVRComplete.zip"><b>Download</b></a> ·
<a href="#quick-start">Quick start</a> ·
<a href="#portal-early-version">Portal (early version)</a> ·
<a href="#controls">Controls</a> ·
<a href="#features">Features</a> ·
<a href="#the-vr-menus">VR menus</a> ·
<a href="#troubleshooting">Troubleshooting</a> ·
<a href="#known-issues-and-plans">Known issues</a> ·
<a href="#credits">Credits</a>
</p>

<p align="center"><img src="imgs/main-menu.png" width="800" alt="The VR main menu"></p>

Portal VR Complete picks up where [Gistix/portal2vr](https://github.com/Gistix/portal2vr) left off. You need Portal 2 on
Steam, SteamVR and an OpenVR headset with motion controllers.

> This game contains flashing lights and fast motion sequences.
>
> Always start the game with the `-insecure` launch option. Portal 2 doesn't appear to use VAC, but the flag is a cheap safety
> measure while a modified DLL is loaded. The mod refuses to start without it.

### The original mod in action
This is the [Portal 2 VR mod by Gistix](https://github.com/Gistix/portal2vr) in action. Portal VR Complete is built on it.

[![Portal 2 VR Mod First 20 Minutes (YouTube)](https://img.youtube.com/vi/nQZ601kEDFI/0.jpg)](https://www.youtube.com/watch?v=nQZ601kEDFI)

## What's new compared with the original
| | What you get here |
|---|---|
| Room-scale | Walk in your room, with wall collision, and duck for real |
| Portals | Peek, shoot and walk through them with your own movement |
| Portal gun | Fitted to your hand, with laser or aim dot and zoom; it stops at walls |
| Objects | Cubes stay at your hand and turn with it, also through portals |
| Menus and text | VR main and pause menus, VR settings, subtitles and hints in front of you |
| Setup | A launcher that installs, updates, switches off and removes the mod |

Several of these build on other community projects, listed in [Credits](#credits).

## Quick start
1. Download **[PortalVRComplete.zip](https://github.com/EPOS05/PortalVR-Complete/releases/latest/download/PortalVRComplete.zip)** and unzip it anywhere.
2. Run `portal_vr_complete.exe` and press **INSTALL VR MOD**. If it can't find Portal 2, press **BROWSE** and pick the folder first.
3. Connect your headset and press **PLAY IN VR**.
4. To recenter, press the left stick in.

**Portal (the first game)** is supported too, as an early version: see [Portal (early version)](#portal-early-version).

<p align="center"><img src="imgs/launcher-ready.png" width="640" alt="The Portal VR Complete launcher"></p>

* **Playing without VR:** set **VR mod** to **Disabled**, then start Portal 2 from Steam as usual.
* **Updating:** when a newer release changes the launcher or a mod, press **UPDATE**. Only what changed is updated, your
  settings and backups are kept, and a changed mod is reinstalled if it was installed. The launcher restarts only when it
  was replaced itself. If nothing changed, there is no **UPDATE** button.

<details>
<summary>Manual install (without the launcher)</summary>

1. Copy the contents of [`modfiles/`](modfiles) (or of `data/modfiles/` inside `PortalVRComplete.zip`) into `steamapps\common\Portal 2`.
2. Connect your headset and launch Portal 2 with these launch options:

   ```
   -insecure -window -novid +mat_motion_blur_percent_of_screen_max 0 +mat_queue_mode 0 +mat_vsync 0 +mat_antialias 0 +mat_grain_scale_override 0 -width 1280 -height 720
   ```
3. Load into a chapter.
</details>

## Portal (early version)
The same mod for the first Portal, built from the same source. You need Portal on Steam. The sections after this one
describe the Portal 2 version unless they say otherwise.

To play, click the **Portal** tab in the launcher, press **INSTALL VR MOD**, then **PLAY IN VR**.

**What works:**

* Stereo view with head tracking
* The portal gun in your hand, with portals fired from your hand
* Picking up and carrying objects, also through portals, and walking past what you carry
* Walking and turning with the sticks
* Room-scale walking with wall collision
* Peeking, shooting and walking through portals in your room
* Seeing your body where you stand while peeking
* The view turning through portals
* Gun collision: walls stop the gun in your hand
* Physical crouching: duck in real life to duck in the game
* Controller bindings and vibration, including landing
* The aim dot or laser
* The GAME page of VR settings: captions, portal funneling and volume
* Subtitles on a panel below where you look, in the game's caption colours. Turn them on under **GAME** →
  **Captions** → **Subtitles**

It is early, so expect rough edges.

If you installed an earlier version, your `config.txt` keeps its old values. Turn **Gun collision**, **Physical crouch**
and **Walk through portals** on in VR settings.

**Not in the Portal version yet.** These are switched off in the mod, so changing them in `config.txt` does nothing:

* The VR main and pause menus (`PauseMenuVR`, `MenuDistance`). Portal's own menus are shown on a panel, with a
  **VR SETTINGS** tab next to them

**Known issues**

* Ceiling portals: going through while looking level or down has a delay of about 0.2 seconds before you see the far side.
* Subtitles are drawn by the mod, because the game's own HUD came out empty when painted to a panel in VR.
  Cyrillic, Greek and Asian text uses the fonts that come with Windows and has had little testing. Right-to-left
  and other scripts that need letter shaping (Arabic, Hebrew) won't display correctly.

<details>
<summary>Manual install and removal (without the launcher)</summary>

1. Copy the *contents* of [`modfiles_portal1/`](modfiles_portal1) into the Portal folder (the one with `hl2.exe`).
2. Set these Steam launch options (without `-insecure` the game closes at once):

   ```
   -insecure -window -novid +mat_motion_blur_percent_of_screen_max 0 +mat_queue_mode 0 +mat_vsync 0 +mat_antialias 0 +mat_grain_scale_override 0 -width 1280 -height 720
   ```
3. Start SteamVR, then Portal.

To remove it, delete `bin\d3d9.dll`, `bin\openvr_api.dll`, the `VR` folder, `portal\custom\hdportalgun` and
`portal\custom\pvr_laser` from the Portal folder.
</details>

**Reporting a problem:** include `pvr_mod.log` from the Portal folder, and say where it stopped: before the menu, while
loading a level, or in the level.

## Controls
The default bindings on Touch-style controllers, with Index where it differs. SteamVR's binding screen can change them.

| To | Do this |
|---|---|
| Walk, turn | Left stick, right stick (or walk and turn in your room) |
| Blue portal, orange portal | Right trigger, right grip (left ones in left-handed mode) |
| Jump | `A` |
| Use, pick up | `B` |
| Crouch | Left grip, or duck in real life |
| Zoom | Hold the right stick in |
| Recenter | Press the left stick in |
| Pause menu | `Y` (left `B` on Index) |
| Wave (co-op) | `X` (left `A` on Index) |

## Features
### Room-scale and portals
Walk around your room to move in the game, with wall collision (the view fades to black if you look into a wall), and duck in
real life to duck in the game. At a portal:

* **Peek:** move your head a little way into the portal to look around on the other side.
* **Shoot through:** reach the portal gun through and fire. Your head can stay behind, and you see the gun come out of
  the other portal, with its laser and lights.
  Walls in front of that portal hide the parts of the gun you couldn't see.
* **Walk through:** keep stepping forward and your body follows. Stepping over a floor portal drops you in.

This works with floor and ceiling portals too, and the view turns with the exit portal. With your head through a portal you
can look back and see your body standing where you really are.

Peeking into a floor portal means getting your head below the game's floor, which your real floor mostly prevents, and a
ceiling portal has to be within reach of your head. Shooting through is the easier option there.

A portal does not stop you from walking into your real walls, so clear enough space first.

<details>
<summary><b>Full feature list</b></summary>

#### Portal gun and objects
* The gun sits in your hand out of the box, with offsets to fine-tune it, and stops at walls
* Replaced portal gun model by SpiritedSpy (with help from Tilly)
* Laser pointer or aim dot that shows where your portal will land
* Use picks up and presses what the gun points at
* Carried objects stay at your hand, without trailing or stuttering (single player and hosting), also when you reach
  through a portal
* They turn with your hand, not your head; redirection cubes and cubes with legs roll with your wrist too
* Zoom: hold the right stick in for a screen above the gun that magnifies where you aim about three times, also through
  portals

#### Menus, text and feel
* VR main menu and pause menu in Portal 2's style, with its menu video, sounds and tile transition
* VR settings inside those menus, including a GAME page for Portal 2's captions, portal funneling, hints and volume
* Subtitles and hints on a panel in front of you, with your controller's buttons in the hints instead of keys
* Controller vibration from the game's own patterns, plus pulses for shots, portal travel, picking up, dropping and landing, and taps in the VR menus
* Snap turning (smooth turning can be chosen), comfort vignettes, left-handed mode

#### Picture and performance
* 6DoF VR view, anti-aliasing and world scale options
* Flickering screens and signs show the same noise in both eyes
* Glows stay lit at the edges of your view
* Shadows from lights are computed once for both eyes, and the strips of each eye that are never shown are not drawn
* `FastSubmit` doesn't make the game wait for the graphics card each frame

Singleplayer and Workshop content work.
</details>

## The VR menus
**The VR menus** take the place of Portal 2's main menu and pause screen. They hang within easy reach in front of you and use
the game's own menu sounds. Behind the main menu plays the same video as on the flat screen, so it fits the music, and while
you pause the level stays around you.

<p align="center"><img src="imgs/pause-menu.png" width="800" alt="The VR pause menu"></p>

**VR SETTINGS** is part of both, so you can change comfort, controls, weapon and visual options without leaving the game.

<p align="center"><img src="imgs/pause-settings-1-comfort.png" width="800" alt="VR settings, with the pause menu on the left and help on the right"></p>

<details>
<summary><b>How the menus work</b></summary>

Point either controller at a row and pull the trigger (`A` also works on the right hand). The menu button (`Y`, or the
left `B` on Index) or `B` goes back one screen, and on the first screen closes the menu. The left stick switches between
the settings tabs. The screen you are on is in the middle and help for the row you point at is on the right; for Load game
and New game that includes the save's or chapter's picture. A screen you
came to from another one, such as from the pause menu, leaves that one waiting dimmed on the left (click it to go back).
Screens opened from the main menu have nothing on the left.

**Main menu** (when the game starts, and after leaving a level):

| Row | What it does |
|---|---|
| Continue | Loads your newest save (shown once you have one) |
| New game | Starts a chapter. Lists the chapters you have reached |
| Load game | Lists your saves with chapter and date, newest first |
| VR settings | The five settings pages |
| Portal 2 menu | Switches to Portal 2's own menu: co-op, community test chambers, options, add-ons |
| Quit game | Asks first |

**Pause menu** (the pause button on your controller):

| Row | What it does |
|---|---|
| Return to game | Resumes |
| Save game | Makes a new save |
| Load game | Lists your saves |
| Recenter | Brings you and the menu to where you are looking |
| VR settings | The five settings pages |
| Portal 2 menu | Switches to Portal 2's own pause screen until you resume |
| Exit to main menu | Asks first, then leaves the map |

**BACK**, or the controller's menu back button while you are not pointing at the menu, goes one screen up. If the menu
ends up out of view (the headset was on your desk when the game started, or you turned round), it moves back in front of
you after a moment.

On Portal 2's own menus a small tab sits next to them: **VR MENU** takes you back to the VR menu. The settings cover
turning, positional tracking, comfort vignettes and menu distance, controls (left-handed, aim indicator and dot size, room-scale walking and
portals, vibration, physical crouch and its depth), portal gun offsets, collision and held object distance, and visuals (world scale,
IPD, anti-aliasing, desktop mirror, tilt through portals, fast frames, VR menus on/off). The GAME page shows Portal 2's own captions, portal funneling, game hints and volume settings as
they are now, and changes them in the game. Changes apply immediately, except menu distance, anti-aliasing and VR menus, and are saved to
`VR/config.txt` (comments and unknown options are kept). You can still edit that file by hand.

The main menu video is the one Portal 2 shows for how far you have come. To have a still picture of your own there
instead, put it in the Portal 2 folder as `VR/menu_background.tga`.

To use Portal 2's own menus, turn **VR menus** off under VISUALS or set `PauseMenuVR=false`; a **VR SETTINGS** tab next to
them then opens the settings. The mod also falls back to this by itself if a game update changes the parts of Portal 2's
menu system it relies on.

Source: [`L4D2VR/menu/`](L4D2VR/menu), [`L4D2VR/vr_settings.cpp`](L4D2VR/vr_settings.cpp) and
[`L4D2VR/vgui_abi.cpp`](L4D2VR/vgui_abi.cpp).
</details>

## Options
<details>
<summary><b>Options in VR/config.txt</b></summary>

All of these are also in VR settings.

| Option | What it does |
|---|---|
| `RoomScale` | Walking in your room moves you (needs 6DOF) |
| `RoomScalePortals` | Walk, peek and shoot through portals. Set to `false` if it misbehaves |
| `AimMode` | `0` = none, `1` = dot where the shot lands, `2` = laser |
| `HapticStrength` | Controller vibration, `0` (off) to `1` |
| `HeldObjectGap` | How far from your hand carried objects sit (`-12` closer to `40` further, default `20`) |
| `PhysicalCrouch` | Duck in real life to duck in the game (on by default; recentre while standing) |
| `CrouchDepth` | How far down counts as ducking, in metres (`0.35` by default) |
| `FastSubmit` | Don't wait for the GPU each frame, for a higher frame rate (on by default) |
| `CrosshairSize` | Size of the aim dot. A `VR/crosshair.png` with a transparent background replaces the dot |
| `GunCollision` | Walls stop the gun in your hand; its laser and shots move with it (on by default) |
| `PauseMenuVR` | The VR main and pause menus instead of Portal 2's (on by default) |
| `MenuDistance` | How far away the VR menu is, in metres (`1.3` by default, `0.8` to `2.5`) |
| `ApplyPitchAndRollPortalRotationOffset` | After going through, tilt the view with the exit portal and then level out |
| `ViewmodelPosCustomOffsetX`, `Y`, `Z` | Nudge the portal gun's position. `0.0` is the built-in position |
</details>

## Troubleshooting
If you have no audio:
* Go to `steamapps\common\Portal 2\portal2_dlc3` and run `UpdateSoundCache.cmd`.

If the game isn't loading in VR:
* Try opening SteamVR before the game.
* Disable SteamVR theater in [Steam settings](https://external-preview.redd.it/1WdLExouo_YKhTGT6C5GGrOjeWO7qNdIdDRvIRBhw-0.png?auto=webp&s=0d4447a9d954e1ec15b2c010cf50eeabd51f4197).

If the game is stuttering, try:
* Steam Settings -> Shader Pre-Caching -> Allow background processing of Vulkan shaders.

If the game is crashing, try:
* Lowering video settings.
* Disabling all add-ons, then verifying integrity of game files.
* Re-installing the game.

## Known issues and plans
**Known issues**
* Portal has its own list under [Portal (early version)](#portal-early-version)
* Built on an older DXVK (1.10.1, the graphics layer); moving to a newer one is a possible upgrade
* The game has to run with multicore rendering off (`+mat_queue_mode 0`), so the CPU is underused. `FastSubmit` wins back
  some frame rate
* Halfway through a portal, looking sideways, the gun and the portal's glow can vanish in one eye for a moment

**Planned**
* Portal 1: the VR main and pause menus
* VR versions of Portal 2's other screens (co-op, community test chambers, options, add-ons), which are still flat

## Log files
| Log | Where | What is in it |
|---|---|---|
| `launcher.log` | the launcher's `data` folder | what the launcher did, warnings and errors |
| `pvr_mod.log` | the game's folder (Portal 2 or Portal) | the VR mod's warnings and errors |
| `portal2_d3d9.log` | the Portal 2 folder | DXVK, the graphics layer (rewritten every game run) |

## Uninstall
1. In the launcher pick the game and press **Remove VR mod** (it removes the mod from the chosen game's folder; do it once for each game).
2. Delete the launcher folder. Its settings, logs and downloaded files are all in there.

## For developers
<details>
<summary><b>Repository layout and how the launcher works</b></summary>

### Repository layout
```
L4D2VR/      the mod (C++, Visual Studio). Building it copies d3d9.dll into modfiles/bin
  menu/      the in-game VR menus and settings panel (renderer, transition, config patcher, save list, tests)
modfiles/    exactly what gets installed into the Portal 2 folder (d3d9.dll, VR/config.txt, DLC vpk, ...)
modfiles_portal1/   the same for the Portal (1) folder
imgs/        icon and logo (launcher and exe) and the README screenshots
tools/       the release script (BUILD RELEASE.bat) and the screenshot maker (screenshots/)
             BUILD PORTAL1.bat (Portal's DLL), portal1/ (Portal checks), CLEAN.bat (removes ignored files or
             resets to the last commit), make_backgrounds.py (the launcher's backgrounds)
launcher/    the Python launcher: installs / updates modfiles, switches the mod on or off, starts VR
dxvk/, thirdparty/   DXVK (our copy, see dxvk/CHANGES.md), MinHook (submodule), OpenVR
```

### How the launcher works
* **Game:** the two tabs on the launcher's panel choose Portal or Portal 2. Each has its own folder, launch options and saved VR settings.
* **Install / update / remove:** copies the files of `modfiles/` (Portal: `modfiles_portal1/`) into the game folder, verified by hash. `VR/config.txt` is
  never overwritten; new options are merged in. An update reinstalls only the games whose mod number changed, or whose installed copy was already behind.
* **VR mod ON / OFF:** renames the mod's files to `*.vr_off` and back, so the game starts normally from Steam while it is off.
* **Updates** (checked on start, or Advanced -> CHECK UPDATES): finds the highest-versioned GitHub release with a tag like `launcher-vX.Y.Z-mod-vX.Y.Z` or `vX.Y.Z` (one number for both). The launcher updates itself only when its own files changed: the build script makes a code from them and puts it, with both mod numbers, in a hidden line in the release description (`<!-- pvr launcher=... portal2=... portal1=... -->`). Without that line it updates on every newer release. UPDATE is not shown when the line matches what is already there, so keep the line, and use the release page from the same build as the zip you attach. Each game's mod files are replaced only when that game's mod number changed (or files are missing);
  an open game blocks the update only if it needs reinstalling, before the download where that is already known. A game left out of the zip keeps its files, with a warning, and that release is not offered again for it.
  Where the launcher can't replace itself (run from source, not Windows), only the mods are updated. UPDATE opens the release page instead if the newest release has no
  `PortalVRComplete.zip` (missing or renamed), or if the zip lacks `portal_vr_complete.exe` (a zip with only mod files is not accepted).
  Older releases are never used as a fallback. When a game's mod files are missing on the PC, its tab shows DOWNLOAD MOD FILES, also when there is a newer release. Settings, logs and mod files live in the `data` folder next to the launcher exe (`launcher/data` when running from
  source, which git ignores).

```
launcher/main.py              entry point
launcher/pvr/__init__.py     version and the GitHub repository (the one place to change if the repo moves)
launcher/pvr/ui/window.py    the window and its screens (plain Tk, drawn on a canvas in the game's menu style)
launcher/pvr/ui/textline.py  typing, cursor and selection in the launch options box
launcher/pvr/ui/tiles.py     the tile turn between those screens (the same as the VR menu's)
launcher/pvr/ui/raster.py    draws a picture of the window for the tiles to turn
launcher/pvr/core.py         UI-independent controller (state, tasks, launching)
launcher/pvr/installer.py    install / repair / uninstall / switch on+off
launcher/pvr/updater.py      GitHub release download, verification, staging
launcher/pvr/modconfig.py    comment-preserving config.txt editor
```
</details>

<details>
<summary><b>Building the mod and the launcher</b></summary>

**Mod** (Windows, Visual Studio 2026 (platform toolset v145) with the "Desktop development with C++" workload)
1. `git clone --recurse-submodules https://github.com/EPOS05/PortalVR-Complete.git`
2. Open `l4d2vr.sln`, set the configuration to **x86** Debug or Release.
3. Build -> Build Solution. The post-build step copies `d3d9.dll` to `modfiles\bin\`. For Portal, run `tools\BUILD PORTAL1.bat`
   (into `modfiles_portal1\bin\`). After a Portal game update, check the addresses in
   `L4D2VR/portal1/offsets_portal1.h` with `tools/portal1/verify.py` (usage at the top of that file).

**Launcher** (Python 3.9+; `pip install -r requirements.txt` for Pillow, which draws the tile turn)
```
cd launcher
pip install -r requirements.txt   # Pillow, plus pytest, pyinstaller and imageio-ffmpeg for tests, building and screenshots
python main.py                    # run it
python -m pytest tests            # installer, switch on/off, launching, updater, Steam detection, menu widget
pyinstaller build.spec            # dist/portal_vr_complete/ (a folder, zip it for the release; UPX is off on purpose: antivirus)
```
**Release:** run `tools\BUILD RELEASE.bat`. It builds, tests, packages and refreshes the README screenshots in `imgs/`. The screenshots take the logo and menu backgrounds from your Portal 2 install.

It asks for the project version and each mod's version. Enter takes the suggested number, **K** keeps the current one, or
you can type your own (such as `1.0.0`). The next patch number is suggested for the project, and for a mod whose files
changed. Changed files are listed for both mods and the launcher. It also asks for an optional note on whatever changed. After upgrading Python or a library, run it with
`--force-launcher` so that everyone gets the new launcher. Attach the zip to the release page the script opens, keep the
hidden line in its description, and commit the files it lists.

**Version files**
| File | The question it answers | Used for |
|---|---|---|
| `launcher/pvr/__init__.py` | Which release built this launcher (`__version__`), and did its files change (`__build__`)? | Updating the launcher |
| `tools/last_release.json` | What was the last finished build made from? Commit it | Suggesting versions, listing changed files |
| `modfiles/info.json` | Which release did these files come from, and what's the mod's own number? | Updating the mod, showing people |
| `data/modfiles/checksums.json` | Is this copy of the mod whole? Made by `build.spec`, only in the built zip | Offering DOWNLOAD & REPAIR |

`modfiles_portal1/` has the same files for Portal.

To install a mod of your own, put its files (laid out as in the game folder) in `data/modfiles` (Portal 2) or `data/modfiles_portal1` (Portal) (Windows' `desktop.ini` and `Thumbs.db`, and hidden files, are ignored) and leave out `info.json` and `checksums.json`. It needs no `d3d9.dll`, and updates leave it alone.

`checksums.json` lists every mod file with its sha256, and only the files it names are installed. The build also notes the list in `info.json`, so deleting it is noticed. A copy with a listed file missing or changed counts as missing, so the
tab shows DOWNLOAD & REPAIR (`VR/config.txt` and the sound cache only have to be there). It does not decide whether a mod
changed: the mod number still does, so raise it whenever the mod changes. Don't commit the file.

`info.json` looks like `{"tag": "v6.1.0", "version": "0.8.2"}`.

When a release has no files for a game, the launcher adds `checked` to that game's `info.json`, for example
`{"tag": "v6.0.0", "version": "0.1.0", "checked": "v6.1.0"}`: the files are still from `tag`, and UPDATE only returns for a release newer than `checked`.

Another game's files go in `data/modfiles_<game>` in the release zip, and the folder's name goes in `EXTRA_MOD_FOLDERS`
(`launcher/pvr/paths.py`). Put it in every release zip (`build.spec` requires it). An update from a zip without it keeps the files already there, shows a warning and does not offer that release again (so publish a new version rather than replacing its zip). A game whose mod number did not change keeps its files too, so raise the number whenever its mod changes. The launcher offers to download the folder when it is missing.

`BUILD RELEASE.bat` writes all of them. Launchers from 6.1.0 copy none of these files into the game.

**Menu tests** (no headset or Windows needed)
```
cd L4D2VR/menu
g++ -std=c++17 -w -c canvas.cpp -o canvas.o
g++ -std=c++17 test_menu.cpp settings_panel.cpp save_list.cpp config_patch.cpp canvas.o -o test_menu && ./test_menu
```

> The `d3d9.dll` checked in under `modfiles/bin/` is a build output. Rebuild the mod before cutting a release so the DLL
> matches the source.
</details>

## License
* The mod (`L4D2VR/`, `modfiles/`) is licensed under the **GNU GPL v3**, see [`COPYING`](COPYING).
* The launcher (`launcher/`) is Copyright (C) 2026 EPOS05 and licensed under the **GNU GPL v3** too, see
  [`launcher/LICENSE`](launcher/LICENSE). If you reuse it, keep that notice and release your version under the GPL v3.
* Third-party code, fonts and SDKs keep their own licenses, see [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

Fan-made. Not affiliated with or endorsed by Valve. Portal and Portal 2 are trademarks of Valve Corporation.

## Credits
* Launcher by EPOS05.
* [Gistix/portal2vr](https://github.com/Gistix/portal2vr): the Portal 2 VR mod this project continues.
* [l4d2vr](https://github.com/sd805/l4d2vr), which that mod is based on.
* Utilizes code from [VirtualFortress2](https://github.com/PinkMilkProductions/VirtualFortress2),
  [gmcl_openvr](https://github.com/Planimeter/gmcl_openvr/),
  [dxvk](https://github.com/TheIronWolfModding/dxvk/tree/vr-dx9-rel) and
  [source-sdk-2013](https://github.com/ValveSoftware/source-sdk-2013/).
* Built with the [dxvk VR fork](https://github.com/fholger/dxvk_l4d2vr) (fholger),
  [MinHook](https://github.com/TsudaKageyu/minhook) and the [OpenVR SDK](https://github.com/ValveSoftware/openvr).
* The in-game panel uses [stb_truetype](https://github.com/nothings/stb) and the
  [Barlow Condensed](https://github.com/jpt/barlow) font.
* The VR menus follow the idea of [Portal 2 VR Enriched](https://github.com/oxenar7/portal2-vr-enriched) (oxenar7,
  GPL v3). The pause screen detection, menu sounds and save listing are adapted from its code.
* Zoom, not drawing what is never shown, matching screen noise in both eyes and drawing shadows once for both eyes were first done by Portal 2
  VR Enriched. Here they are written anew, using what its source showed about the game.
* Room-scale collision movement and portal tilt options adapted from
  [Spencer0187/portal2vr-roomscale](https://github.com/Spencer0187/portal2vr-roomscale).
* Aim dot, comfort vignettes and gun bob/lag fixes adapted from
  [portal_reloaded_vr](https://github.com/stsichler/portal_reloaded_vr) (GPL v3), originally from Portal: Revolution VR.
* Gun effect position fix from
  [BurntToast33/portal2vr_dxvk2.7.1](https://github.com/BurntToast33/portal2vr_dxvk2.7.1).
* Portal gun model: [Portal 2 VR Viewmodel Extended](https://discord.com/channels/747967102895390741/1153205612956635196/1157366188125470740)
  by **SpiritedSpy**, with help from **Tilly** (version 1.1, "No Hands"). The link is a Discord message.
* Portal 1 (in progress): [BowmanFox/portal1vr](https://github.com/BowmanFox/portal1vr) (GPL v3 lineage, from l4d2vr)
  showed what Portal 1 needs: engine interface slot numbers, function locations and the startup fixes for DXVK. Moving
  the view through portals follows the idea of `portalcamera.h` there and in the Steam Frame port derived from it.
* Portal 1's portal gun model: [PortalGun HD Remake](https://gamebanana.com/mods/296888) (gun model and textures only,
  in `modfiles_portal1/portal/custom/hdportalgun`). Credits as given by its authors, who ask for credit:
  * Matsilagi (key author): sound ports, particles, world model and Portal 2 support
  * OskiWolf (key author): model joining and assembling, rigging, animations
  * Oleh Ivanov (original author): parts / PortalGun model
  * Tessa Kitty (contributor): texture painting
  * Special thanks, from the authors: Rhubarb & the Rhubarb Team, whose Alive and Kicking mod inspired the model
  * The original portal gun design is Valve's

## Support me
[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/epos05)
