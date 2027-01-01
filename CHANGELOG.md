# Changelog

## 0.2.2-test (2026-12-31)

- While the eye is nearly still (under 15 m/s), a turning-centre offset change larger than 0.75 m is refused. Head-look and a slow creep were replacing the learned offset, and each replacement moved the tracked centre by metres. That jump was published as a speed above the deadzone, with a direction that swung around.
- If the offset does change while the eye is moving faster, the stored centre positions are shifted by the same amount, so the change itself is not read as velocity.

## 0.2.1-test (2026-12-31)

- Re-acquiring the camera keeps up to four candidate runs, so a second copy of the camera interleaved with the ship's no longer restarts the five-sample run. A run is taken once it has five agreeing samples, preferring the run that continues the last good position and velocity, or the view scale used before the gap.
- While the followed camera is still arriving, an interleaved copy is rejected as an outlier and does not reset the lock.
- The periodic native log now counts camera rejections by reason (unreadable, aspect/FOV, narrower cockpit pass, other buffer, eye jump/re-acquire run, origin-shift wait, stationary view, other run preferred, bad time, orientation, less-travelled view) and identical rows dropped.
- Samples a few centimetres apart already fall inside one camera's continuity limit, so they share a run.

## 0.2.0 (2026-12-31)

- Fixes for the indicator dropping out in turns and spins.
- The native part loads through a winmm.dll pass-through beside flightvector.dll, replacing the earlier d3d11.dll,
  so it works alongside edup-next. edup-next files are only read.
- New default arrow "dart": a faceted dart with two chevrons trailing behind it. New default markers "holo": tapered blades
  through a broken ring. The tube, chevron and flat arrows and the Elite HUD and classic markers stay selectable.
- The prograde and retrograde markers turn the slow-down colour again when the ship brakes, with hysteresis and a short blend.
- Opacity no longer makes the arrow and markers look like they flash: the windows are drawn at full window opacity and the
  opacity setting applies to the body only, with opaque outlines and marker cores.
- Fixed the missing is_below_deadzone import that stopped the overlay drawing.

## 0.2.0-next.4 (2026-12-31)

### Elite HUD markers and chevron arrow
- New default look for the prograde / retrograde markers (style "hud"): thin lines with a dark keyline. Prograde is a ring broken into
  three arcs with ticks at the top, left and right that start on the ring, plus a centre dot. Retrograde is a full ring with an X
  reaching the ring, open at the centre, and four short diagonal ticks outside.
- New default arrow shape "chevron": a swept Elite HUD chevron with a notched tail and an inner echo line, lying level with the ship
  like the flat arrow. It keeps the acceleration colour, the cockpit lock and the direction handling.
- Options: "Style" under the markers (Elite HUD / Classic) and "Elite HUD chevron" under the arrow Shape. The old markers and the
  tube and flat arrows are unchanged and can be picked again.
- The HUD markers cap the line thickness: 2 px at marker size 39, scaled with the size, between 1.5 and 3 px, so thickness 6 does
  not make them chunky.
- Saved settings from before this version get the chevron once (prefs version 7); the colour setting is unchanged.
- Modern Overlay route: the HUD markers are approximated with lines and circles, and the chevron adds its echo line.

## 0.2.0-next.3 (2026-12-31)

### Loader (two-file `version.dll` stub + `flightvector.dll`)
- Split the native loader out of `d3d11.dll` into two files:
  - `version.dll`: minimal x64 pass-through stub forwarding all 17 exports of `C:\Windows\System32\version.dll` verbatim by exact name and ordinal (1-17), spawning a guarded one-time background thread to `LoadLibrary` `flightvector.dll` from its own directory (never under loader lock), and acting silently as a pure pass-through if `flightvector.dll` is missing or fails to load.
  - `flightvector.dll`: standalone Flight Vector payload containing all D3D12 hooks, reading `flight_vector.ini` and writing `flight_vector_logs` beside itself, with zero `d3d11.dll` exports.
- Added `native/fv_version_proxy_test.cpp` verifying all 17 exports resolve by exact name and ordinal and that `GetFileVersionInfoSizeW`, `GetFileVersionInfoW`, `VerQueryValueW`, and `VerLanguageNameW` return byte-for-byte identical results through the stub.

### Spin & Dropout Robustness
- **Turning-centre fit (`CenterFit`)**: tightened offset bound from 40 m to 15 m, rejected fits under high linear acceleration (> 60 m/s^2), added 5-sample median + EMA smoothing with convergence locking (`trustworthy()`), and enabled `use_turning_centre = 1` by default under D3D12 (falling back to raw eye until trustworthy).
- **Short-window velocity during fast spins (`readVelocity`)**: uses the 0.13 s regression window whenever camera angular rate exceeds 30 deg/s even below 30 m/s, preventing slow-speed spins from collapsing across a 0.5 s chord.
- **Velocity hold & orientation lock**: lowered `VelocityHold` protection floor to 12 m/s (eye speed >= 15 m/s); raised `OrientLock` continuous-turn limit to 600 deg/s and added smooth angular-velocity continuation to skip the 0.3 s switch lockout across brief hitches; widened `EyeTrack` run hitch tolerance to 0.25 s.
- **D3D12 camera scanner (`drain12`)**: added a hot pass prioritizing recent camera VA ranges on good routes, raised per-submission budgets (`goodBudget=2048`, `otherBudget=512/1024`, `descriptorBudget=512`), added adaptive cockpit `fy` tracking with wide-band fallback when starved (> 1.0 s) plus `oth` rejection-distribution logging, and extended `noteRejected` keepalives through empty/`oth`-filtered submissions.
- **EDMC plugin (`flight_state.py`, `overlay.py`, `load.py`)**: added deadzone hysteresis (stay shown down to `0.6 * deadzone`), stretched slow-hide grace to 0.8 s when previous speed > 15 m/s, and bumped plugin version to `0.2.0-next.3`.

## Unreleased (0.2.0-next.2)

- No more dropouts of up to a second while flying. Elite moves its coordinate origin every 5 km or so; the reader took that for another
  camera and started again. It now carries the velocity across.
- A late frame at speed no longer makes the reader refuse the ship's own camera.
- A view that narrows quickly (looking at a panel) is no longer refused for up to 2 s.
- The log's 5 second summary gives the origin shifts and the longest silence.

## 0.2.0-next.1 (EDUP:Next version, pre-release)

- A separate version for EDUP:Next, which draws the game in Direct3D 12. The DirectX 11 version for ED-UP carries on as 0.1.x.
- Its own installer: it checks EDUP:Next is there, keeps any other mod's `d3d11.dll` as a backup, and changes no EDUP:Next file.

- Reads the camera from Direct3D 12 when edup-next draws the game. Install the DLL as `d3d11.dll` in the game folder (edup-next
  ignores that file, but the game still loads it). Only the system's D3D12 functions are watched; edup-next is not touched.
- Hides at a standstill: cameras left over in recycled memory, and views measured from the cockpit (seen when a side panel
  opens), are no longer taken for the ship's camera.
- The prograde and retrograde markers keep the chosen colour; only the arrow turns green or red with the acceleration.
- Tested against a mock D3D12 program (`native/fv_d3d12_test.cpp`) and flown on edup-next alpha 10 (flat).

## 0.1.6

- Two moving camera views trading for 2–3 frames no longer hide the indicator. Each brief trade used to look like a new
  camera and trigger a reacquire. A new camera is now taken only after five consecutive agreeing samples
  (`EyeTrack::kSwitchAfter` raised from 3 to 5). A real camera change latches two frames later; the keepalive covers
  that short gap.
- Tested in the cockpit on the 0.1.6 candidate: much fewer dropouts.

## 0.1.5

- Brief false stops no longer hide the arrow while you are still moving fast. A still camera near the ship was being
  taken as yours, the speed then read as zero, and the speed threshold hid the indicator for a fraction of a second
  (and once for about a second and a half) at a few hundred metres per second.
- A ship that was clearly above the speed threshold gets 0.4 s before a slow reading hides the indicator. A real stop
  that lasts still hides it. Leaving a standstill still waits until you are over the threshold.
- EDMC now logs one line, `hid while moving`, with the reason, the speed, the threshold, and the speed you had, the
  moment the indicator does hide after it was moving. The 5 second summary includes the threshold.
- Tested in the cockpit on the 0.1.5 candidate: no remaining dropouts.

## 0.1.4

- The indicator no longer blanks during a boost or a hard brake. The speed was the median of the camera's frame-to-frame
  steps, and while the speed is changing most of those steps are near-zero repeats of a jittering eye, so the median read
  as stopped and the overlay hid. The speed is now the slope of the camera position.
- No more short dropouts or freezes when the camera feed stutters. A rejected eye or a reversed view used to publish
  nothing for half a second to a second (the plugin then treated the feed as dead), and holding a collapsed speed froze
  the arrow. A consistent camera is taken after a few frames, and a short gap repeats the last frame instead of going silent.
- The plugin keeps the last frame for 1.25 seconds instead of 0.5.
- Tested in the cockpit on the 0.1.4 candidate: boosts, hard braking, and turns no longer drop or freeze the indicator.

## 0.1.3

- **Fixed for game build 337337:** the arrow and markers now follow the ship through turns and in flight assist off. The
  game update moved the camera data down one row; Flight Vector now reads the camera's full projection (rows 269..274), so
  its orientation turns with the ship and the markers use the game's real field of view. Before, the direction was only
  right when flying straight, and the markers sat the wrong distance from the screen centre.
- Ignores the other views the game draws from your eye (reflection views around the ship, a narrower cockpit pass), which
  made the indicator jump or freeze.
- The turning-centre correction is now **off by default** (`use_turning_centre = 0` in `flight_vector.ini`): it could
  learn a wrong offset and tilt the direction. Set it to 1 to try it.
- `camera_rows = axes` in `flight_vector.ini` brings back the 0.1.2 camera reader if a game update moves the rows again.
- Removed debugging code (RenderDoc capture trigger, constant-buffer dumps): the source now builds without RenderDoc.
- **Needs ED-UP again:** 0.1.2's note about running without ED-UP is withdrawn (that route did not work reliably). Install
  through ED-UP's `real_dll` chain as the installer does.
- Tested with ED-UP 0.24.3 RC1 on game build 337337 (flat, Steam, with EDHM).

## 0.1.2

- **Flight assist off:** the direction of travel is now corrected for the cockpit's swing around the ship's centre. The
  DLL learns the eye's offset from the turning centre and holds it steady, so prograde/retrograde and the arrow keep
  pointing along your real momentum instead of following the cockpit as you rotate. It locks on the first turn instead of
  needing a long wait for the ship's pose data.
- **Velocity** is now a least-squares fit over the recent camera positions (with a median for the speed) and a short
  direction filter: much less jitter, especially while turning.
- **Markers** are no longer pinned to the screen edge: when the direction is off screen the marker is hidden, so it always
  marks the real end of the velocity line.
- Holds the last good velocity briefly through a camera stall or a hard deceleration, so the indicator no longer vanishes
  for seconds when boosting, slowing down, or after alt-tab.
- A few small dropouts and a little jitter can remain in extreme manoeuvres; the plugin's **Smoothing** setting helps.

## 0.1.1

- Fixed: the indicator was hidden in ship-launched vessels such as the Nomad (the game flags them as SRVs). It now hides
  only in the ground SRVs (Scarab, Scorpion, Rhino) and shows in fighters and ship-launched vessels, telling them apart from
  the journal's launch events.

## 0.1.0 (first public release)

- The heading arrow: a 3D arrow showing which way your ship is actually moving, drawn over the game. Round (tube and cone)
  or flat.
- Prograde / retrograde markers: where your motion points on screen, and where you came from.
- The arrow's colour eases to green while speeding up and to red while slowing down (optional).
- Placement on the cockpit's ship hologram, following the cockpit's sway, or fixed where you put it.
- Hidden in supercruise, hyperspace, docked, landed, in an SRV or on foot, and below a speed you choose.
- An Options window, opened by clicking Flight Vector in EDMC's main window; every change applies at once. Each slider has a
  box to type an exact value into, and the position sliders snap to whole numbers.
- An installer (Install.cmd / Uninstall.cmd / Status.cmd) that backs up everything it changes, and a manual install guide.
