"""The arrow's colour from the ship's acceleration: green speeding up, red slowing down, the base colour (Elite orange) holding speed.

Nothing flashes: the speed is smoothed before it is differentiated, the acceleration is smoothed again, a dead band around zero keeps
small wobbles on the base colour, the strength grows gradually between the dead band and `full`, and the colour itself eases toward
its target with its own time constant. Pure Python; unit-tested in test_accel_color.py.
"""

from __future__ import annotations

import math
from typing import Optional, Tuple

RGB = Tuple[float, float, float]


def parse_hex(color: str, fallback: RGB = (255.0, 113.0, 0.0)) -> RGB:
    s = (color or "").strip().lstrip("#")
    try:
        return float(int(s[0:2], 16)), float(int(s[2:4], 16)), float(int(s[4:6], 16))
    except (ValueError, IndexError):
        return fallback


def to_hex(rgb: RGB) -> str:
    return "#%02X%02X%02X" % tuple(max(0, min(255, int(round(c)))) for c in rgb)


def _ease(tau: float, dt: float) -> float:
    return 1.0 if tau <= 0 else 1.0 - math.exp(-max(0.0, dt) / tau)


class AccelColor:
    def __init__(self, speed_tau: float = 0.25, accel_tau: float = 0.4, color_tau: float = 0.6,
                 dead_band: float = 4.0, full: float = 40.0):
        self.speed_tau = speed_tau      # s: smoothing of the speed before it is differentiated
        self.accel_tau = accel_tau      # s: smoothing of the acceleration
        self.color_tau = color_tau      # s: how quickly the colour eases toward its target
        self.dead_band = dead_band      # m/s^2: below this either way, the base colour
        self.full = full                # m/s^2: at and beyond this, the full green or red
        self.reset()

    def reset(self) -> None:
        self._at: Optional[float] = None
        self._speed = 0.0
        self.accel = 0.0
        self._rgb: Optional[RGB] = None

    def target(self, base: RGB, up: RGB, down: RGB) -> RGB:
        a = self.accel
        span = max(1e-6, self.full - self.dead_band)
        k = max(0.0, min(1.0, (abs(a) - self.dead_band) / span))
        k = k * k * (3.0 - 2.0 * k)                     # smoothstep: no sudden start or stop to the blend
        end = up if a > 0 else down
        return tuple(base[i] + k * (end[i] - base[i]) for i in range(3))  # type: ignore[return-value]

    def update(self, speed: float, now: float, base: str, up: str, down: str) -> str:
        """Fold one reading in and return the colour to draw (hex)."""
        b, u, d = parse_hex(base), parse_hex(up, (48.0, 224.0, 64.0)), parse_hex(down, (255.0, 48.0, 48.0))
        if not math.isfinite(speed):
            return to_hex(self._rgb or b)
        if self._at is None or now - self._at > 1.0:          # first reading, or after a gap: start calm
            self._at, self._speed, self.accel, self._rgb = now, speed, 0.0, b
            return to_hex(b)
        dt = now - self._at
        if dt <= 0:
            return to_hex(self._rgb)
        smoothed = self._speed + _ease(self.speed_tau, dt) * (speed - self._speed)
        raw = (smoothed - self._speed) / dt
        self.accel += _ease(self.accel_tau, dt) * (raw - self.accel)
        self._speed, self._at = smoothed, now
        want = self.target(b, u, d)
        k = _ease(self.color_tau, dt)
        self._rgb = tuple(self._rgb[i] + k * (want[i] - self._rgb[i]) for i in range(3))  # type: ignore[assignment]
        return to_hex(self._rgb)
