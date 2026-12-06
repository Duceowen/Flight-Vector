"""Logging only: can the planet's "up" be found in the game's world frame? (for a possible attitude ball near planets)

Near a planet Elite's Status.json carries Altitude (with the HasLatLong flag). The exporter's frame (192-byte version 2) carries the
ship's rotation into the world frame, and the direction of travel in the ship's frame, so the velocity in the world frame is known.
If the world frame holds still near the planet, the altitude's rate is the velocity along "up":

    d(altitude)/dt = v_world . up

Least squares over the last minute's samples gives `up` without assuming it is a unit vector, so its length is the check: about 1 when
the idea holds. Then the ship's pitch (nose above the horizon) and roll follow from up in the ship's frame. Nothing here is drawn.
"""

from __future__ import annotations

import math
import time
from collections import deque
from typing import Callable, Optional, Sequence

HAS_LAT_LONG = 1 << 21          # Status.json Flags


def rotate(q: Sequence[float], v: Sequence[float]):
    """Rotate v by the unit quaternion q = (x, y, z, w)."""
    x, y, z, w = q
    tx = 2.0 * (y * v[2] - z * v[1])
    ty = 2.0 * (z * v[0] - x * v[2])
    tz = 2.0 * (x * v[1] - y * v[0])
    return (v[0] + w * tx + (y * tz - z * ty),
            v[1] + w * ty + (z * tx - x * tz),
            v[2] + w * tz + (x * ty - y * tx))


def _solve3(a, b):
    """Solve the 3x3 system a x = b (Cramer); None when it is close to singular."""
    def det(m):
        return (m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
                + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]))
    d = det(a)
    scale = max(abs(a[i][j]) for i in range(3) for j in range(3)) or 1.0
    if abs(d) < 1e-9 * scale ** 3:
        return None
    out = []
    for k in range(3):
        m = [list(row) for row in a]
        for i in range(3):
            m[i][k] = b[i]
        out.append(det(m) / d)
    return tuple(out)


class PlanetUpProbe:
    def __init__(self, log: Callable[[str], None], window_seconds: float = 60.0, report_seconds: float = 5.0,
                 clock: Callable[[], float] = time.monotonic):
        self._log = log
        self._clock = clock
        self.window_seconds = window_seconds
        self.report_seconds = report_seconds
        self._samples: deque = deque()            # (time, v_world, altitude rate)
        self._vel_sum = [0.0, 0.0, 0.0]
        self._vel_n = 0
        self._last_alt: Optional[tuple] = None    # (time, altitude)
        self._near = False
        self._last_report = 0.0
        self._q = None
        self._statuses = 0

    def note_frame(self, frame) -> None:
        """Each new telemetry frame: fold its world-frame velocity into the current Status.json interval."""
        q = getattr(frame, "ship_quat", None)
        d = getattr(frame, "ship_direction", None)
        if q is None:
            return
        self._q = q
        if d is None or not self._near:
            return
        v = rotate(q, d)
        for i in range(3):
            self._vel_sum[i] += v[i] * frame.speed
        self._vel_n += 1

    def note_status(self, entry: dict) -> None:
        """Each Status.json from EDMC: an altitude step closes an interval with the mean velocity over it."""
        now = self._clock()
        try:
            flags = int(entry.get("Flags") or 0)
        except (TypeError, ValueError):
            return
        alt = entry.get("Altitude")
        near = bool(flags & HAS_LAT_LONG) and isinstance(alt, (int, float))
        if not near:
            if self._near:
                self._log("planet-up: left the planet's surroundings; %d samples dropped" % len(self._samples))
            self._near = False
            self._samples.clear()
            self._last_alt = None
            self._vel_sum, self._vel_n = [0.0, 0.0, 0.0], 0
            return
        self._near = True
        self._statuses += 1
        if self._last_alt is not None and self._vel_n >= 3 and now - self._last_alt[0] > 0.05:
            dt = now - self._last_alt[0]
            rate = (float(alt) - self._last_alt[1]) / dt
            v = tuple(c / self._vel_n for c in self._vel_sum)
            if dt < 5.0 and math.isfinite(rate):
                self._samples.append((now, v, rate, dt))
        self._last_alt = (now, float(alt))
        self._vel_sum, self._vel_n = [0.0, 0.0, 0.0], 0
        while self._samples and now - self._samples[0][0] > self.window_seconds:
            self._samples.popleft()
        self.report(now, entry)

    def estimate(self):
        """(up vector, rms residual m/s, samples) from the window, or None."""
        n = len(self._samples)
        if n < 6:
            return None
        a = [[0.0] * 3 for _ in range(3)]
        b = [0.0] * 3
        for _, v, r, _dt in self._samples:
            for i in range(3):
                b[i] += v[i] * r
                for j in range(3):
                    a[i][j] += v[i] * v[j]
        up = _solve3(a, b)
        if up is None:
            return None
        res = [sum(v[i] * up[i] for i in range(3)) - r for _, v, r, _dt in self._samples]
        rms = math.sqrt(sum(e * e for e in res) / n)
        return up, rms, n

    def attitude(self, up):
        """(pitch, roll) in degrees from a unit up in the world frame and the ship's latest rotation; None without one."""
        if self._q is None:
            return None
        qc = (-self._q[0], -self._q[1], -self._q[2], self._q[3])
        u = rotate(qc, up)                      # up in the ship's frame: +z forward, +y up (the camera's usual place)
        pitch = math.degrees(math.asin(max(-1.0, min(1.0, u[2]))))    # nose above the horizon: the nose (+z) leans toward up
        roll = math.degrees(math.atan2(u[0], u[1]))                    # sign not yet checked against the game (which way is +x)
        return pitch, roll

    def report(self, now: float, entry: dict) -> None:
        if now - self._last_report < self.report_seconds:
            return
        self._last_report = now
        est = self.estimate()
        base = "planet-up: statuses=%d samples=%d alt=%s" % (self._statuses, len(self._samples), entry.get("Altitude"))
        self._statuses = 0
        if est is None:
            self._log(base + "; not enough varied motion yet (climb, dive and turn to fill it)")
            return
        up, rms, n = est
        length = math.sqrt(sum(c * c for c in up))
        unit = tuple(c / length for c in up) if length > 1e-6 else up
        att = self.attitude(unit)
        speeds = [math.sqrt(sum(c * c for c in v)) for _, v, _r, _dt in self._samples]
        self._log(base + "; up=(%.3f,%.3f,%.3f) length=%.3f (1 when the idea holds) rms=%.1f m/s mean-speed=%.0f m/s; pitch=%s roll=%s; "
                  "heading=%s lat=%s lon=%s" % (unit[0], unit[1], unit[2], length, rms, sum(speeds) / len(speeds),
                                                 "%.1f" % att[0] if att else "-", "%.1f" % att[1] if att else "-",
                                                 entry.get("Heading"), entry.get("Latitude"), entry.get("Longitude")))
