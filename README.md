# Flight Vector for EDUP:Next

> **This is the EDUP:Next (DirectX 12) version, 0.2.0-next.1, a pre-release.** EDUP:Next is alpha software, so expect rough edges.
> **Using ED-UP (DirectX 11)?** You want the normal version: [Flight Vector, latest release](https://github.com/Duceowen/Flight-Vector/releases/latest).

**A flight-path indicator for Elite Dangerous: see which way your ship is actually moving, not just where its nose points.**

In Elite your ship slides. With flight assist on it drifts through turns, and with flight assist off it keeps going whichever
way it was going until you thrust against it. The game's HUD shows where the nose points and how fast you are going, but
not which way you are travelling. Flight Vector draws that over the game:

- **Heading arrow**: a 3D arrow beside your ship's hologram, pointing the way the ship is moving, in the ship's own terms
  (ahead, sliding left, dropping, going backwards). It can also turn green while you speed up and red while you slow down.
- **Prograde / retrograde markers**: a marker on screen where your motion is heading, like an aircraft's flight-path
  marker, and a crossed marker where you came from (useful for braking with flight assist off).

It is an unofficial fan-made tool, in two parts: a small DLL that runs inside the game beside **EDUP:Next**, and a plugin for
**EDMC** that draws the indicator.

![The heading arrow over the ship hologram](docs/cockpit.jpg)

*The round heading arrow over the ship hologram (lower right), here with a green HUD colour scheme.*

> Status: **0.2.0-next.1, pre-release.** Tested in flight on EDUP:Next alpha 10 only: read the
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
| **EDUP:Next**, installed into the game (flat, monitor mode) | This version reads the game's camera from the DirectX 12 picture EDUP:Next draws. | From EDUP:Next's own author |
| **EDMC** (Elite Dangerous Market Connector), 5.0 or newer | The plugin that draws the arrow runs inside EDMC. EDMC must be running while you play. | https://github.com/EDCD/EDMarketConnector |
| **The game in Borderless or Windowed mode** | The arrow is drawn in its own see-through window on top of the game. Exclusive full screen hides it. | In game: Options > Graphics > Display > Fullscreen = Borderless |

Tested with EDUP:Next alpha 10 on game build 337337 (flat mode), on Steam. Other EDUP:Next versions may work but are untested.

Optional: **EDMC Modern Overlay**. Flight Vector draws by itself and does not need it, but it can draw through Modern Overlay
instead if you prefer (outlines only).

**Not supported:** VR. The indicator is drawn on your desktop monitor, not in the headset.

---

## Install with the installer (recommended)

1. **Install EDUP:Next and EDMC first.** Follow EDUP:Next's README, including its step to uninstall ED-UP and other `d3d11.dll`
   mods. Then **close the game**.
2. **Download** `FlightVector-EDUP-Next-0.2.0-next.1.zip` from the [Releases](https://github.com/Duceowen/Flight-Vector/releases) page and **extract it** somewhere.
   Don't run it from inside the zip.
3. **Double-click `Install.cmd`.** It opens a window and:
   - finds your game folder (Steam, Epic or Frontier launcher; if it finds more than one it asks which, and if it finds none
     it asks you to paste the path);
   - checks EDUP:Next is installed there;
   - copies Flight Vector's `d3d11.dll` and `flight_vector.ini` into the game folder. If another mod's `d3d11.dll` is there it
     asks first, then renames the old one so `Uninstall.cmd` can put it back;
   - copies the `Flight Vector` plugin into EDMC's plugins folder (your options are kept).

   It does not change any EDUP:Next file or setting.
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
Status.cmd                                show what is installed
```

---

## Install by hand (step by step)

1. Close the game. EDUP:Next must already be installed.
2. Open your game folder: the one with `EliteDangerous64.exe` in it. On Steam: right-click Elite Dangerous > Manage > Browse local
   files, then `Products\elite-dangerous-odyssey-64`.
3. If there is a `d3d11.dll` there from another mod, rename it (to `d3d11.dll.old`, for example) so you can put it back.
4. Copy `d3d11.dll` and `flight_vector.ini` from the zip's `files\game` folder into the game folder. If Windows marks the DLL as
   downloaded: right-click it > Properties > tick **Unblock** (if there is one) > OK.
5. In EDMC: **File > Settings > Plugins** tab > **Open**. Copy the whole `Flight Vector` folder from the zip's `files\edmc` into
   it, so you have `...\plugins\Flight Vector\load.py`. Restart EDMC: **Flight Vector ⚙** appears in its main window.
6. Start the game and fly in normal space. The game folder now has a `flight_vector_logs` folder; the newest `fv_*.log` in it should
   start with `Flight Vector 0.2.0-next.1 started` and say `edup-next draws this session`.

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
 Elite Dangerous  ->  EDUP:Next draws it in Direct3D 12  ->  Windows' Direct3D 12
                                                                  |  Flight Vector's d3d11.dll watches a few calls here
                                                                  |  and reads the camera's position and direction
                                                                  v
                       shared memory "Local\ED_InertialVector_SHM" (a 192-byte record, updated every frame)
                                                                  |
                                                                  v
                       EDMC plugin "Flight Vector"  --->  a click-through window over the game: the arrow or the markers
```

**The DLL** has to be called `d3d11.dll` because that is a name the game loads by itself. EDUP:Next ignores the file and draws as
usual. When EDUP:Next is going to run, Flight Vector hooks (with MinHook) a handful of functions of **Windows' own Direct3D 12**: the
ones that hand constant data to the graphics card. It reads the camera's position and direction from that data, calls the original
function unchanged, and works out your speed and direction from how the camera moves. It does not touch, modify or read
EDUP:Next's own code, never changes what is drawn, and has no network code.

**The plugin** reads the shared memory, smooths the direction, decides when to show (from EDMC's `Status.json` updates: the
game state), and draws the arrow or markers in a transparent, click-through, always-on-top window placed over the game.

---

## Uninstall

**With the uninstaller:** close the game and EDMC, then double-click `Uninstall.cmd` (from the extracted release zip). It removes
Flight Vector's `d3d11.dll`, `flight_vector.ini` and the install record from the game folder, puts back any `d3d11.dll` it renamed,
and removes the plugin folder (with its saved settings) from EDMC. The `flight_vector_logs` folder is left for you to delete.

**By hand:** close the game, delete `d3d11.dll`, `flight_vector.ini`, `flight_vector_next_install.json` (if there) and
`flight_vector_logs` from the game folder, rename your old `d3d11.dll` back if you had one, and delete the `Flight Vector` folder from
EDMC's plugins folder.

---

## Updating

Download the new release, extract it, close the game, and run its `Install.cmd`. Your options are kept.

**Going back to ED-UP (DirectX 11):** run this version's `Uninstall.cmd` first, then install ED-UP and the
[normal Flight Vector](https://github.com/Duceowen/Flight-Vector/releases/latest).

---

## Troubleshooting

**Nothing shows at all**

1. Is EDMC running, and does its window show **Flight Vector ⚙**? If not, the plugin is not installed in the right folder
   (`...\plugins\Flight Vector\load.py`), or EDMC needs a restart.
2. Is the game in **Borderless** (or Windowed) mode, and in front? Are you flying in normal space faster than the "hide below"
   speed?
3. Open the options and check **Show Flight Vector** is on, then press **Show the arrow for 20 s**. If the arrow shows now, the
   drawing works and the problem is the flight data: go on.
4. Look in the game folder for `flight_vector_logs`. **No folder**: the game is not loading Flight Vector's `d3d11.dll`; run
   `Status.cmd`. **A log is there**: open the newest `fv_*.log`. Near the top it should say `edup-next draws this session`. If it does
   not, EDUP:Next is switched off or fell back to DirectX 11. Every 5 s it reports a `camera-only speed`, which should match your speed.
5. EDMC's own log, `EDMarketConnector-debug.log` (in EDMC 6: `%LOCALAPPDATA%\EDMarketConnector\logs`; in older versions
   `%TEMP%\EDMarketConnector`), has a line from the plugin every 5 s:
   `overlay 5s: ...`. It says why the arrow is hidden (`game-state:supercruise`, `elite-not-in-front`, `below-deadzone`,
   `no-frame` meaning no data from the DLL).

**The game will not start, or crashes at start.** Delete or rename Flight Vector's `d3d11.dll` in the game folder: that takes it out
completely. Please report it here with the newest `fv_*.log`. Please don't report it to EDUP:Next's author unless it also happens
without Flight Vector.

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
| Game folder: `d3d11.dll`, `flight_vector.ini` | The DLL and its settings. |
| Game folder: `flight_vector_next_install.json` | What the installer changed (for Uninstall). |
| Game folder: `flight_vector_logs\fv_*.log` | The DLL's log, one per game session; the newest 10 are kept. |
| EDMC plugins: `Flight Vector\` | The plugin, and `flight_vector.json`, your options. |
| Game folder: `*.pre-flightvector-*.bak` | Files the installer moved aside. |

Everything stays on your PC. Flight Vector sends nothing anywhere and has no network code. The logs record speeds, camera
and ship rotations and file paths on your PC (the game folder), nothing else.

---

## Known limitations

- **Needs EDUP:Next, which is alpha.** An EDUP:Next or game update can stop this version working until it is updated.
- **Not together with another `d3d11.dll` mod.** Flight Vector has to use that file name here.
- **A short dropout** (about a third of a second) can happen while accelerating away from a standstill.
- **No VR.** The indicator is drawn on the desktop monitor.
- **Borderless or windowed only.** Exclusive full screen hides the indicator window.
- **Very fast rolls and pitches, and hard braking after a boost,** can still cause a little jitter or a brief dropout.
  A higher **Smoothing** helps.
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
tools\make_release.cmd       builds, runs the plugin's tests (if Python is on the PATH), and packages dist\FlightVector-EDUP-Next-<version>.zip
python plugin\tests\run_tests.py    the plugin's tests
tools\run_d3d12_mock.ps1    builds, then tests the DLL against a small mock Direct3D 12 game
```

Layout:

```
native\                  the DLL: fv_core.h (the maths, tested by fv_core_test.cpp), fv_dll.cpp (hooks, publishing), fv_d3d12.h (Direct3D 12), MinHook
plugin\Flight Vector\    the EDMC plugin (load.py is EDMC's entry point)
plugin\tests\            the plugin's tests
installer\               Install-FlightVector.ps1 and the Install / Uninstall / Status .cmd files
tools\                   make_release.cmd / .ps1
```

The shared memory record (`Local\ED_InertialVector_SHM`, "EIV1" version 2, 192 bytes, written with a sequence counter so
readers never see half a frame) is described in `native\fv_core.h` (`struct Frame`) and read by `plugin\Flight Vector\telemetry.py`.

---

## Credits and licence

Flight Vector is released under the MIT licence (see `LICENSE`). It uses MinHook (BSD 2-clause); see
`THIRD_PARTY_NOTICES.md`.

Elite Dangerous is a trademark of Frontier Developments plc. Flight Vector is an unofficial fan-made tool, not made by,
endorsed by or affiliated with Frontier Developments or the makers of EDUP:Next. It is used at your own risk.
