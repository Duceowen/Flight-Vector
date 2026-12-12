# Changelog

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
