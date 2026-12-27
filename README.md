# Flight Vector

**A flight-path indicator for Elite Dangerous: see which way your ship is actually moving, not just where its nose points.**

In Elite your ship slides. With flight assist on it drifts through turns, and with flight assist off it keeps going whichever
way it was going until you thrust against it. The game's HUD shows where the nose points and how fast you are going, but
not which way you are travelling. Flight Vector draws that over the game:

- **Heading arrow**: a 3D arrow beside your ship's hologram, pointing the way the ship is moving, in the ship's own terms
  (ahead, sliding left, dropping, going backwards). It can also turn green while you speed up and red while you slow down.
- **Prograde / retrograde markers**: a marker on screen where your motion is heading, like an aircraft's flight-path
  marker, and a crossed marker where you came from (useful for braking with flight assist off).

It is an unofficial fan-made tool, in two parts: a small DLL that runs inside the game through **ED-UP**, and a plugin for
**EDMC** that draws the indicator.

![The heading arrow over the ship hologram](docs/cockpit.jpg)

*The round heading arrow over the ship hologram (lower right), here with a green HUD colour scheme.*

> Status: **0.1.7.** It works well in testing, but it is new: read the
> [known limitations](#known-limitations) and keep the uninstaller handy.

---

## Contents

- [Requirements](#requirements)
- [Install with the installer](#install-with-the-installer-recommended)
- [Install by hand](#install-by-hand-step-by-step)
- [Using it](#using-it)
- [Options](#options)
- [How it works](#how-it-works)
- [Uninstall](#uninstall)
- [Updating](#updating)
- [Troubleshooting](#troubleshooting)
- [Files, logs and privacy](#files-logs-and-privacy)
- [Known limitations](#known-limitations)
- [Building from source](#building-from-source)
- [Credits and licence](#credits-and-licence)

---

## Requirements

You need all of these:

| What | Why | Where |
|---|---|---|
| **Windows 10 or 11, 64-bit** | The DLL and the drawing are Windows-only. | |
| **Elite Dangerous** (the live 64-bit game, Odyssey or Horizons 4.x, on Steam, Epic or the Frontier launcher) | | |
| **ED-UP** (Elite Dangerous Unofficial Patch), installed into the game and **run once** in flat (monitor) mode | Flight Vector's DLL is loaded by ED-UP, through its `real_dll` setting. Without ED-UP the DLL is never loaded. | https://github.com/characterecho-sean/ed-unofficial-patch |
| **EDMC** (Elite Dangerous Market Connector), 5.0 or newer | The plugin that draws the arrow runs inside EDMC. EDMC must be running while you play. | https://github.com/EDCD/EDMarketConnector |
| **The game in Borderless or Windowed mode** | The arrow is drawn in its own see-through window on top of the game. Exclusive full screen hides it. | In game: Options > Graphics > Display > Fullscreen = Borderless |

Tested with EDMC 6.1.2 and ED-UP 0.24.3 RC1 on game build 337337 (flat mode), on Steam, with EDHM chained through ED-UP.

Optional: **EDMC Modern Overlay**. Flight Vector draws by itself and does not need it, but it can draw through Modern Overlay
instead if you prefer (outlines only).

**Not supported:** VR. The indicator is drawn on your desktop monitor, not in the headset.

---

## Install with the installer (recommended)

1. **Install ED-UP and EDMC first**, and start the game once with ED-UP so it writes its settings. Then **close the game**.
2. **Download** `FlightVector-0.1.7.zip` from the [Releases](../../releases) page and **extract it** somewhere (your Downloads
   folder is fine). Don't run it from inside the zip.
3. **Double-click `Install.cmd`.** It opens a window and:
   - finds your game folder (Steam, Epic or Frontier launcher; if it finds more than one it asks which, and if it finds none
     it asks you to paste the path);
   - checks ED-UP is installed there;
   - copies `d3d11_flightvector.dll` and `flight_vector.ini` into the game folder;
   - tells ED-UP to load Flight Vector, and tells Flight Vector to pass on to whatever ED-UP loaded before (EDHM, for
     example), so your other mods keep working;
   - copies the `Flight Vector` plugin into EDMC's plugins folder.

   It shows what it will do as it goes, **backs up every file it changes**, and records the changes so `Uninstall.cmd` can put
   everything back.
4. **Start EDMC** (restart it if it was running), then **start the game**.
5. Fly. Click **Flight Vector ⚙** in EDMC's main window to open the [options](#options).

Windows may warn about running a downloaded script ("Windows protected your PC" or "Run anyway?"). The scripts are plain text:
you can open `installer\Install-FlightVector.ps1` in Notepad to read exactly what it does before running it.

**Installer options** (for advanced use, from a command prompt in the extracted folder):

```
Install.cmd -DryRun                       show what it would do, change nothing
Install.cmd -GameDir "D:\...\Products\elite-dangerous-odyssey-64"     use this game folder
Install.cmd -PluginsDir "E:\EDMC\plugins" EDMC's plugins folder, if it is not the usual one
Install.cmd -DllOnly                      only the game part
Install.cmd -PluginOnly                   only the EDMC plugin
Status.cmd                                show what is installed and where ED-UP's chain points
```

---

## Install by hand (step by step)

If you prefer to place the files yourself, this is everything the installer does. The zip has two things to place:

```
files\game\d3d11_flightvector.dll     goes in the game folder
files\game\flight_vector.ini          goes in the game folder
files\edmc\Flight Vector\             goes in EDMC's plugins folder (the whole folder)
```

**Before you start:** close Elite Dangerous. ED-UP must already be installed, and the game started once with it.

### Step 1: find your game folder

It's the folder that holds `EliteDangerous64.exe`, inside `Products`:

- **Steam:** in your Library, right-click Elite Dangerous > Manage > Browse local files. Open `Products`, then
  `elite-dangerous-odyssey-64`. For example
  `C:\Program Files (x86)\Steam\steamapps\common\Elite Dangerous\Products\elite-dangerous-odyssey-64`.
- **Epic:** usually `C:\Program Files\Epic Games\EliteDangerous\Products\elite-dangerous-odyssey-64`.
- **Frontier launcher:** usually `C:\Users\<you>\AppData\Local\Frontier_Developments\Products\elite-dangerous-odyssey-64`
  or `C:\Program Files (x86)\Frontier\Products\elite-dangerous-odyssey-64`.

ED-UP is installed there if you see `d3d11.dll` and (usually) `edup.ini` in that folder.

### Step 2: copy the two game files

Copy `d3d11_flightvector.dll` and `flight_vector.ini` from the zip's `files\game` folder into the game folder from step 1.

If Windows marks the DLL as downloaded: right-click it > Properties > tick **Unblock** (if there is one) > OK.

### Step 3: find ED-UP's settings file

ED-UP reads its settings from the first of these that exists:

1. `%LOCALAPPDATA%\EDUP\<game folder name>-<store>\edup.ini`. Paste `%LOCALAPPDATA%\EDUP` into File Explorer's address bar;
   you'll see a folder such as `elite-dangerous-odyssey-64-steam` (or `-epic`, `-frontier-launcher`). `edup.ini` is in it.
2. `edup.ini` in the game folder.

Open that `edup.ini` in Notepad.

### Step 4: point ED-UP at Flight Vector

In `edup.ini`, find the `[advanced]` section and the line starting with `real_dll`. (Notepad: Ctrl+F, search `real_dll =`.)

1. **Write down what is after the `=`.** Often it is empty. If you use EDHM it is usually `d3d11_edhm.dll`.
2. Change the line to:
   ```
   real_dll = d3d11_flightvector.dll
   ```
3. Save the file.

**Also check `edup-flat.ini`** (in the same folder as the `edup.ini` you edited). If its `[advanced]` section has a `real_dll`
line with a name after the `=`, ED-UP uses that one in flat mode instead: change that line too, and write down its old value
instead of the other one. If it says `none`, the chain is switched off for flat mode: change it to `d3d11_flightvector.dll`.

### Step 5: tell Flight Vector what ED-UP loaded before

Open `flight_vector.ini` (the one you copied into the game folder) in Notepad. Under `[chain]`, put the old value you wrote
down in step 4 after `next_dll =`:

```
[chain]
next_dll = d3d11_edhm.dll
```

If the old value was empty (or `none`), leave it as `next_dll =`. Save the file.

This keeps the chain intact: the game loads ED-UP, ED-UP loads Flight Vector, and Flight Vector passes on to EDHM (or
whatever was there) exactly as ED-UP did before.

### Step 6: install the EDMC plugin

1. In EDMC: **File > Settings > Plugins** tab > **Open** (next to the plugins folder). Usually it is
   `%LOCALAPPDATA%\EDMarketConnector\plugins`.
2. Copy the whole `Flight Vector` folder from the zip's `files\edmc` into it, so you have
   `...\plugins\Flight Vector\load.py`.
3. Restart EDMC. You should see a line **Flight Vector ⚙** in its main window.

### Step 7: check it works

Start the game and fly in normal space. The arrow appears beside your ship's hologram (lower right of the cockpit view).
If it doesn't, see [Troubleshooting](#troubleshooting). The game folder now has a `flight_vector_logs` folder; the newest
`fv_*.log` in it should start with `Flight Vector 0.1.7 started`.

---

## Using it

- **Start EDMC before or with the game.** The DLL works in the game whether or not EDMC runs, but nothing is drawn without
  EDMC.
- The indicator shows **in normal-space flight in your ship, a fighter, or a ship-launched vessel such as the Nomad**. It hides in supercruise, during a hyperspace jump,
  docked, landed, in a ground SRV (Scarab, Scorpion, Rhino), on foot, in a taxi, while a full-screen panel is open (galaxy or system map, station services and
  so on), when the game is not the window in front, and below the speed you choose (10 m/s by default).
- **Reading the arrow:** it is drawn as if seen from just behind and above your ship, like the hologram. Straight up the
  screen (into the distance) is straight ahead; tilted left or right means you are sliding that way; pointing at you means you
  are moving backwards. Green: speeding up. Red: slowing down. Your chosen colour (Elite orange by default): steady.
- **Reading the markers:** the circle with three ticks is where you are going. The circle with an X is where you came from;
  turn to put it on your nose and thrust to stop. They mark the ends of your direction-of-travel line: when that direction
  points off screen the marker is hidden rather than stuck at the edge, so a marker you can see is a true position.
- **Flight assist off:** the indicator follows your actual momentum, not your nose. When you rotate without thrusting, the
  marker stays where it is in the world (it slides across the screen as the cockpit turns). When you thrust, it moves
  towards the new direction, which is real Newtonian motion.
- **The cockpit sways** when you manoeuvre (the HUD and hologram move on screen). With placement "On the hologram" the
  arrow follows that sway so it stays on the hologram.

---

## Options

Click **Flight Vector ⚙** in EDMC's main window. Changes apply and are saved immediately; close the window with **Close**,
Esc or the X. Every slider has a box beside it: type an exact value and press Enter. The position sliders also snap to whole
numbers as you drag near them.

![The Flight Vector Options window](docs/options.png)

**Display**

| Option | What it does |
|---|---|
| Show Flight Vector | Turns the indicator on or off. |
| Indicator | **Heading arrow**, **Prograde / retrograde markers**, or **Both**. |
| Retrograde marker | With the markers, also show where you came from. |
| Colour by speed change | The arrow turns green while speeding up, red while slowing down, easing between them (no flashing). |
| Colour | The colour of the arrow and the markers. The markers always keep it. Default: Elite's HUD orange `#FF7100`. |
| Opacity | How see-through the indicator is. |

**Arrow placement**

| Option | What it does |
|---|---|
| Placement | **On the hologram**: follows the cockpit's sway so it stays on the ship hologram. **Fixed where I put it**: stays exactly where you place it. Moving the arrow with the sliders switches to Fixed. |
| Shape | **Round** (a tube with a cone) or **Flat**. |
| Left/right, Up/down | Where the arrow is, as a percentage of the game window. |
| Size | The arrow's length in pixels. |
| View angle, View tilt | The angle the arrow is seen from: 0° from behind; tilt is how far you look down on it. A higher tilt (40-50°) makes "straight ahead" easier to read. |
| Show the arrow for 20 s | Shows the arrow over the game while you move the sliders, even when not flying. |
| Put it back on the hologram | Restores the default position, size and angles, and On the hologram placement. |

**Prograde / retrograde markers**: marker size and line thickness.

**Behaviour**

| Option | What it does |
|---|---|
| Hide below this speed | No indicator below this speed (m/s), where the direction means little. |
| Smoothing | How much the arrow's direction is smoothed. Higher is steadier but slower to follow. |
| Draw through EDMC Modern Overlay | Draws outlines through Modern Overlay instead of Flight Vector's own window. Restart EDMC after changing it. |

The settings are saved in `Flight Vector\flight_vector.json` in EDMC's plugins folder. The defaults put the arrow over the
hologram on a 21:9 screen; on 16:9 you may want to nudge it with the sliders and the 20 s preview.

---

## How it works

```
 Elite Dangerous
      |  Direct3D 11 calls
      v
 ED-UP (d3d11.dll in the game folder)
      |  real_dll = d3d11_flightvector.dll
      v
 Flight Vector DLL  --- passes every call on unchanged --->  EDHM / other mod / Windows' d3d11.dll
      |  reads: camera position and orientation, your ship's rotation
      |  works out: velocity (direction and speed), the cockpit camera's sway
      v
 shared memory "Local\ED_InertialVector_SHM" (a 192-byte record, updated every frame)
      |
      v
 EDMC plugin "Flight Vector"  --->  a click-through window over the game: the arrow or the markers
```

**The DLL** (`d3d11_flightvector.dll`) is loaded by ED-UP when the game starts. It watches a few Direct3D 11 calls (the ones
the game uses to send data to the graphics card) and reads, without changing anything:

- **The camera**: the game sends its camera position and orientation to the GPU every frame. Fitting the camera's position
  over the last fraction of a second gives the ship's velocity: speed and the direction it is really moving. A short filter
  smooths the direction so it doesn't jitter frame to frame.
- **Flight assist off (the turning centre; optional and off by default, `use_turning_centre = 1` in `flight_vector.ini`)**: the camera sits in the cockpit, a few metres from the ship's centre, so when
  the ship turns the camera swings on an arc and its raw motion is not the ship's travel direction. The DLL learns where
  that centre is by watching how the camera and ship rotate together, then subtracts the swing. The offset is learned once
  and held steady, so in FA-off the indicator keeps pointing along your momentum while you rotate. The ship's rotation
  comes from the rotation shared by its rigid parts near the camera; if those parts are briefly unavailable (for example
  at a settlement) the camera's own axes stand in.

To see those calls it hooks five Direct3D 11 functions (with MinHook); each hook reads the data and then calls the original
unchanged. It hands the result to the plugin through a small block of shared memory, once a frame. It never changes what the
game draws, its game logic, or anything sent to or from Frontier's servers, and it has no network code. Its cost in testing
was about 1-2 % of one CPU core.

**The plugin** reads the shared memory, smooths the direction, decides when to show (from EDMC's `Status.json` updates: the
game state), and draws the arrow or markers in a transparent, click-through, always-on-top window placed over the game.

Why through ED-UP? A DLL that the game loads is the only place to see this data, and ED-UP already provides a safe, maintained
way to chain one more `d3d11` DLL in, alongside other mods such as EDHM.

---

## Uninstall

**With the uninstaller:** close the game and EDMC, then double-click `Uninstall.cmd` (from the extracted release zip). It
sets ED-UP's `real_dll` back to what it was before, removes the DLL, `flight_vector.ini` and the install record from the game
folder, and removes the plugin folder (with its saved settings) from EDMC. The `flight_vector_logs` folder in the game folder is
left for you to delete.

**By hand:**

1. Close the game.
2. In ED-UP's `edup.ini` (and `edup-flat.ini` if you changed it), set `real_dll` back to the old value you wrote down: the
   value of `next_dll` in the game folder's `flight_vector.ini`. If that is empty, make the line `real_dll =`.
3. Delete `d3d11_flightvector.dll`, `flight_vector.ini`, `flight_vector_install.json` (if there) and the `flight_vector_logs`
   folder from the game folder.
4. Delete the `Flight Vector` folder from EDMC's plugins folder and restart EDMC.

The installer's backups are next to the files it changed, named `*.pre-flightvector-*.bak`; you can delete them once
everything works.

---

## Updating

Download the new release, extract it, close the game, and run its `Install.cmd`. It sees Flight Vector already installed,
refreshes the DLL and the plugin, and keeps your plugin settings and ED-UP's chain.

**After an ED-UP update or repair**, run `Status.cmd`: if ED-UP's `real_dll` no longer says `d3d11_flightvector.dll`, run
`Install.cmd` again.

---

## Troubleshooting

**Nothing shows at all**

1. Is EDMC running, and does its window show **Flight Vector ⚙**? If not, the plugin is not installed in the right folder
   (`...\plugins\Flight Vector\load.py`), or EDMC needs a restart.
2. Is the game in **Borderless** (or Windowed) mode, and in front? Are you flying in normal space faster than the "hide below"
   speed?
3. Open the options and check **Show Flight Vector** is on, then press **Show the arrow for 20 s**. If the arrow shows now, the
   drawing works and the problem is the flight data: go on.
4. Look in the game folder for `flight_vector_logs`. **No folder**: ED-UP is not loading the DLL; run `Status.cmd`, check
   `real_dll` (step 4 of the manual install) and that `d3d11_flightvector.dll` is in the game folder. **A log is there**: open
   the newest `fv_*.log`. Every 5 s it reports what it sees; `ship rotation: found` and a `camera-only speed` that matches
   your speed mean it works.
5. EDMC's own log, `EDMarketConnector-debug.log` (in EDMC 6: `%LOCALAPPDATA%\EDMarketConnector\logs`; in older versions
   `%TEMP%\EDMarketConnector`), has a line from the plugin every 5 s:
   `overlay 5s: ...`. It says why the arrow is hidden (`game-state:supercruise`, `elite-not-in-front`, `below-deadzone`,
   `no-frame` meaning no data from the DLL).

**EDHM (or another mod) stopped working after installing.** `flight_vector.ini`'s `next_dll` must name the DLL ED-UP loaded
before (for EDHM usually `d3d11_edhm.dll`). Fix it there and restart the game.

**The game will not start, or crashes at start.** Set ED-UP's `real_dll` back (see [Uninstall](#uninstall), by hand, step 2):
that takes Flight Vector out completely. Please report it with the newest `fv_*.log` and ED-UP's log.

**The arrow jitters or vanishes briefly in very fast rolls or when slowing down from a boost.** Some of this remains in
extreme manoeuvres. A higher **Smoothing** helps, as does **Fixed** placement (no sway following). If it disappears while
you are genuinely moving slowly, lower or clear **Hide below this speed** in the options.

**The arrow sits in the wrong place.** Use the sliders with **Show the arrow for 20 s**, or **Put it back on the hologram**.

**Antivirus warning.** The DLL watches Direct3D calls using hooks (MinHook), which some antivirus tools treat as suspicious,
and it is not code-signed. The full source is in this repository; you can [build it yourself](#building-from-source).

---

## Files, logs and privacy

| Where | What |
|---|---|
| Game folder: `d3d11_flightvector.dll`, `flight_vector.ini` | The DLL and its settings. |
| Game folder: `flight_vector_install.json` | What the installer changed (for Uninstall). |
| Game folder: `flight_vector_logs\fv_*.log` | The DLL's log, one per game session; the newest 10 are kept. |
| EDMC plugins: `Flight Vector\` | The plugin, and `flight_vector.json`, your options. |
| Next to each changed file: `*.pre-flightvector-*.bak` | The installer's backups. |

Everything stays on your PC. Flight Vector sends nothing anywhere and has no network code. The logs record speeds, camera
and ship rotations and file paths on your PC (the game folder), nothing else.

---

## Known limitations

- **Needs ED-UP.** The DLL is loaded through ED-UP's `real_dll` chain: that is the only supported and tested setup. (0.1.2's
  note about loading the DLL as the game's own `d3d11.dll` without ED-UP is withdrawn: that route did not work reliably.)
- **No VR.** The indicator is drawn on the desktop monitor.
- **Borderless or windowed only.** Exclusive full screen hides the indicator window.
- **Very fast rolls and pitches, and hard braking after a boost,** can still cause a little jitter or a brief dropout.
  A higher **Smoothing** helps.
- **The turning-centre correction is experimental and off by default.** When on, it is learned from motion and can settle on
  a wrong offset, tilting the direction while turning. Without it, the direction includes the cockpit's small swing around
  the ship's centre during fast rotations.
- **Markers are hidden when off screen** by design — they are only drawn where the direction actually falls in view.
- **One monitor:** the indicator follows the game window wherever it is, but it has only been tested on a single monitor.
- **The defaults** are set for the hologram's place in a 21:9 cockpit view; other aspect ratios may need a nudge.
- **Not yet:** a direction relative to a target or station, and an attitude indicator (horizon ball) for planets. Both are
  being looked into.

---

## Building from source

The DLL needs **Visual Studio 2022** with the "Desktop development with C++" tools.

```
native\build.cmd             runs the core tests, then builds native\build\d3d11_flightvector.dll
tools\make_release.cmd       builds, runs the plugin's tests (if Python is on the PATH), and packages dist\FlightVector-<version>.zip
python plugin\tests\run_tests.py    the plugin's tests
```

Layout:

```
native\                  the DLL: fv_core.h (the maths, tested by fv_core_test.cpp), fv_dll.cpp (hooks, publishing), MinHook
plugin\Flight Vector\    the EDMC plugin (load.py is EDMC's entry point)
plugin\tests\            the plugin's tests
installer\               Install-FlightVector.ps1 and the Install / Uninstall / Status .cmd files
tools\                   make_release.cmd / .ps1
```

The shared memory record (`Local\ED_InertialVector_SHM`, "EIV1" version 2, 192 bytes, written with a sequence counter so
readers never see half a frame) is described in `native\fv_core.h` (`struct Frame`) and read by `plugin\Flight Vector\telemetry.py`.

---

## Credits and licence

Flight Vector is released under the MIT licence (see `LICENSE`). It uses MinHook (BSD 2-clause) and relies on ED-UP; see
`THIRD_PARTY_NOTICES.md`.

Elite Dangerous is a trademark of Frontier Developments plc. Flight Vector is an unofficial fan-made tool, not made by,
endorsed by or affiliated with Frontier Developments. It is used at your own risk.
