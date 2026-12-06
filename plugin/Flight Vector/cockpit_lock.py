"""Keeps the arrow on the own-ship hologram while the game swings the camera about inside the cockpit (version 2 telemetry).

The hologram is fixed to the cockpit, so on screen it moves exactly as a cockpit-fixed point does. This module learns where the camera
normally sits in the ship (its rest pose: a slow average of the eye and axes in the ship's frame), places a point in the cockpit where
the arrow's configured screen spot is at rest (at `depth` metres along that line of sight), and each frame projects that point through the
camera as it is now. The difference is how far the hologram has moved, and the arrow moves with it.

It also turns the direction of travel from the ship's frame into the rest camera's axes, so the arrow points the way the ship flies without
wobbling as the camera swings. No axis convention for the ship's frame is assumed: everything is read through the rest camera.

Pure Python; unit-tested in test_cockpit_lock.py.
"""

from __future__ import annotations

import math
from typing import Optional, Sequence, Tuple

Vec = Tuple[float, float, float]


def _dot(a: Sequence[float], b: Sequence[float]) -> float:
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _unit(a: Sequence[float]) -> Vec:
    n = math.sqrt(_dot(a, a))
    return (a[0] / n, a[1] / n, a[2] / n) if n > 1e-9 else (0.0, 0.0, 1.0)


def _cross(a: Sequence[float], b: Sequence[float]) -> Vec:
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def _mix(a: Sequence[float], b: Sequence[float], k: float) -> Vec:
    return (a[0] + k * (b[0] - a[0]), a[1] + k * (b[1] - a[1]), a[2] + k * (b[2] - a[2]))


class CockpitLock:
    def __init__(self, rest_seconds: float = 30.0, reset_after: float = 1.0, max_shift: float = 0.4,
                 max_eye_jump: float = 0.5, max_swing_deg: float = 30.0, calm_deg_per_s: float = 4.0, fixed_rest: bool = True):
        # The rest pose is fixed by default: flown 2026-12-05 the camera at rest looks exactly along the ship's +z with +y up (to three
        # decimals, docked and in flight), while the learned rest pose drifted 3-4 degrees off it in hard flying and put the arrow off
        # the hologram, and had to start again after every gap (clicking out of the game mid-roll). Nothing to learn, nothing to lose.
        self.fixed_rest = fixed_rest
        # The rest pose's time constant, and it learns only while the camera is calm in the cockpit (turning under calm_deg_per_s):
        # with 8 s and no calm rule, fast rolls and full pitches dragged the rest pose along with the swing, the arrow drifted off the
        # hologram and took seconds to come back (flown 2026-12-05). The seat's camera position does not change in flight.
        self.rest_seconds = rest_seconds
        self.calm_deg_per_s = calm_deg_per_s
        self._last_forward = None
        self._seen_at = None
        self.reset_after = reset_after        # a gap this long (a jump, a menu) starts the rest pose again
        self.max_shift = max_shift            # a shift beyond this (screen fractions) is head-look or a bad frame: not followed
        self._at: Optional[float] = None
        self._eye: Optional[Vec] = None
        self._right: Optional[Vec] = None
        self._up: Optional[Vec] = None
        self._forward: Optional[Vec] = None
        self.last_reject = ""                 # why the last shift() gave None, for the log
        # A frame whose eye is this far (m) from the rest eye, or whose forward is this far (degrees) from rest, is a bad frame (the
        # eye solved from a camera of another frame at speed, a coordinate re-anchor) or head-look: it neither moves the rest pose nor
        # the arrow. Flown 2026-12-05: the eye sits about 1 cm from the cockpit root, swings reach about 7 degrees, and single frames
        # put the eye 100+ m away at 400 m/s.
        self.max_eye_jump = max_eye_jump
        self.max_swing_deg = max_swing_deg
        self.bad_frames = 0

    @property
    def ready(self) -> bool:
        return self._forward is not None

    def reset(self) -> None:
        if self.fixed_rest:
            return                            # the fixed rest pose holds through gaps
        self._at = self._eye = self._right = self._up = self._forward = None
        self._last_forward = None
        self._seen_at = None

    def plausible(self, pose) -> bool:
        """False for a frame too far from the rest pose to be a cockpit swing (see max_eye_jump, max_swing_deg)."""
        if not self.ready:
            return True
        d = [pose.eye[i] - self._eye[i] for i in range(3)]
        if math.sqrt(_dot(d, d)) > self.max_eye_jump:
            return False
        c = max(-1.0, min(1.0, _dot(_unit(pose.forward), self._forward)))
        return math.degrees(math.acos(c)) <= self.max_swing_deg

    def update(self, pose, now: float) -> bool:
        """Fold one frame's camera pose (telemetry.CockpitPose) into the rest pose. False (and nothing folded) for an implausible one."""
        f_now = _unit(pose.forward)
        calm = False
        if self._last_forward is not None and self._seen_at is not None and now > self._seen_at:
            turn = math.degrees(math.acos(max(-1.0, min(1.0, _dot(f_now, self._last_forward)))))
            calm = turn / (now - self._seen_at) <= self.calm_deg_per_s
        gap = self._seen_at is None or now - self._seen_at > self.reset_after
        self._last_forward = f_now
        self._seen_at = now
        if self.fixed_rest:
            if self._forward is None:
                f, u = (0.0, 0.0, 1.0), (0.0, 1.0, 0.0)
                # The right axis's sign (the frame's handedness) is the camera's own: whichever of u x f and f x u it points along.
                r = _unit(_cross(u, f)) if _dot(_cross(u, f), pose.right) > 0 else _unit(_cross(f, u))
                self._eye, self._right, self._up, self._forward = tuple(pose.eye), r, u, f
            self._at = now
            if not self.plausible(pose):
                self.bad_frames += 1
                return False
            return True
        if self._at is None or gap and now - self._at > self.reset_after:
            # Start (or start again after a gap) only from a calm frame: a rest pose taken mid-roll, as after clicking out of the game
            # during a roll and back in, put the arrow far off the hologram until it slowly relearned (flown 2026-12-05).
            if gap or not calm:
                self._eye = self._right = self._up = self._forward = None
                self._at = None
                return True
            self._eye, self._right, self._up, self._forward = tuple(pose.eye), _unit(pose.right), _unit(pose.up), f_now
            self._at = now
            return True
        if not self.plausible(pose):
            self.bad_frames += 1
            return False
        if calm:
            k = 1.0 - math.exp(-max(0.0, now - self._at) / self.rest_seconds)
            self._eye = _mix(self._eye, pose.eye, k)
            f = _unit(_mix(self._forward, pose.forward, k))
            u = _unit(_mix(self._up, pose.up, k))
            r = _unit(_cross(u, f)) if _dot(_cross(u, f), pose.right) > 0 else _unit(_cross(f, u))
            u = _unit(_cross(f, r)) if _dot(_cross(f, r), pose.up) > 0 else _unit(_cross(r, f))
            self._forward, self._right, self._up = f, r, u
        self._at = now
        return True

    def direction(self, ship_direction: Sequence[float]) -> Optional[Vec]:
        """The direction of travel (ship frame) in the rest camera's (right, up, forward)."""
        if not self.ready:
            return None
        return _unit((_dot(ship_direction, self._right), _dot(ship_direction, self._up), _dot(ship_direction, self._forward)))

    @staticmethod
    def _project(point: Sequence[float], eye, right, up, forward, pose) -> Optional[Tuple[float, float]]:
        rel = (point[0] - eye[0], point[1] - eye[1], point[2] - eye[2])
        z = _dot(rel, forward)
        if z <= 1e-3:
            return None
        nx = pose.fx * _dot(rel, right) / z + pose.cx
        ny = pose.fy * _dot(rel, up) / z + pose.cy
        return 0.5 + 0.5 * nx, 0.5 - 0.5 * ny

    def shift(self, pose, u: float, v: float, depth: float) -> Optional[Tuple[float, float]]:
        """How far (screen fractions) a cockpit point seen at (u, v) at rest has moved with the camera now. None when unknown."""
        if not self.ready:
            return None
        nx, ny = 2.0 * u - 1.0, 1.0 - 2.0 * v
        a, b = (nx - pose.cx) / pose.fx, (ny - pose.cy) / pose.fy
        e, r, up, f = self._eye, self._right, self._up, self._forward
        point = tuple(e[i] + depth * (a * r[i] + b * up[i] + f[i]) for i in range(3))
        if not self.plausible(pose):
            self.last_reject = "implausible frame"
            return None
        rest = self._project(point, e, r, up, f, pose)
        # Rotation only: the eye stays at rest. The flown eye moves about a centimetre with the swing, less than its own noise at speed.
        now = self._project(point, e, _unit(pose.right), _unit(pose.up), _unit(pose.forward), pose)
        if rest is None or now is None:
            self.last_reject = "behind-camera rest=%s now=%s" % (rest is not None, now is not None)
            return None
        du, dv = now[0] - rest[0], now[1] - rest[1]
        if not (math.isfinite(du) and math.isfinite(dv)) or abs(du) > self.max_shift or abs(dv) > self.max_shift:
            self.last_reject = "too-far du=%.3f dv=%.3f" % (du, dv)
            return None
        self.last_reject = ""
        return du, dv

    def describe(self, pose) -> str:
        """The rest pose against this frame's, for the log: eyes (m) and the angle between the forward axes (degrees)."""
        if not self.ready or pose is None:
            return "rest=none"
        f = _unit(pose.forward)
        ang = math.degrees(math.acos(max(-1.0, min(1.0, _dot(f, self._forward)))))
        return ("eye=(%.3f,%.3f,%.3f) rest-eye=(%.3f,%.3f,%.3f) fwd=(%.3f,%.3f,%.3f) rest-fwd=(%.3f,%.3f,%.3f) fwd-off=%.2fdeg "
                "proj=(%.3f,%.3f,%.4f,%.4f) reject=%s bad-frames=%d" % (
                    *pose.eye, *self._eye, *f, *self._forward, ang, pose.fx, pose.fy, pose.cx, pose.cy, self.last_reject or "-",
                    self.bad_frames))
