import math
import unittest

from cockpit_lock import CockpitLock
from telemetry import CockpitPose


def rot_y(deg, v):
    t = math.radians(deg)
    return (v[0] * math.cos(t) + v[2] * math.sin(t), v[1], -v[0] * math.sin(t) + v[2] * math.cos(t))


def settle(lock, p=None, at=0.0):
    """A few calm frames ending at `at`: the lock starts its rest pose only from calm frames."""
    p = p or pose()
    for dt in (-0.032, -0.016, 0.0):
        lock.update(p, at + dt)


def pose(yaw=0.0, eye=(0.0, 1.2, 0.4), fx=1.0, fy=2.4):
    return CockpitPose(rot_y(yaw, (1, 0, 0)), (0.0, 1.0, 0.0), rot_y(yaw, (0, 0, 1)), eye, fx, fy, 0.0, 0.0)


class CockpitLockTests(unittest.TestCase):
    def test_no_shift_at_rest(self):
        lock = CockpitLock()
        settle(lock)
        du, dv = lock.shift(pose(), 0.625, 0.75, 0.9)
        self.assertAlmostEqual(du, 0.0, places=6)
        self.assertAlmostEqual(dv, 0.0, places=6)

    def test_camera_swinging_right_moves_the_hologram_left(self):
        lock = CockpitLock()
        settle(lock)
        du, dv = lock.shift(pose(yaw=3.0), 0.625, 0.75, 0.9)
        self.assertLess(du, -0.01, "the camera turned right, so cockpit things slide left on screen")
        self.assertAlmostEqual(dv, 0.0, delta=0.01)

    def test_eye_movement_alone_does_not_move_the_arrow(self):
        # Rotation only: the flown eye moves about a centimetre, under its noise at speed.
        lock = CockpitLock()
        settle(lock)
        du, dv = lock.shift(pose(eye=(0.0, 1.25, 0.4)), 0.625, 0.75, 0.9)
        self.assertAlmostEqual(du, 0.0, places=6)
        self.assertAlmostEqual(dv, 0.0, places=6)

    def test_a_bad_eye_frame_is_refused_and_does_not_poison_the_rest_pose(self):
        # Flown: at 400 m/s single frames put the eye 100+ m from the root.
        lock = CockpitLock()
        settle(lock)
        bad = pose(eye=(98.0, -80.0, 109.0))
        self.assertFalse(lock.update(bad, 0.016))
        self.assertIsNone(lock.shift(bad, 0.6, 0.75, 0.9))
        self.assertEqual(lock.bad_frames, 1)
        du, dv = lock.shift(pose(), 0.6, 0.75, 0.9)
        self.assertAlmostEqual(du, 0.0, places=6, msg="the rest pose is untouched")

    def test_rest_follows_slowly_and_resets_after_a_gap(self):
        lock = CockpitLock(rest_seconds=8.0, fixed_rest=False)
        settle(lock)
        lock.update(pose(yaw=3.0), 0.016)
        du, _ = lock.shift(pose(yaw=3.0), 0.5, 0.5, 0.9)
        self.assertLess(du, -0.01, "one frame barely moves the rest pose")
        lock.update(pose(yaw=3.0), 5.0)
        lock.reset()
        settle(lock, pose(yaw=3.0), 6.0)
        du, _ = lock.shift(pose(yaw=3.0), 0.5, 0.5, 0.9)
        self.assertAlmostEqual(du, 0.0, places=6)

    def test_a_long_swing_does_not_drag_the_rest_pose(self):
        # A fast roll holds the camera swung 6 degrees for two seconds, swinging there quickly; the rest pose must stay put, so the
        # arrow comes straight back when the swing ends.
        lock = CockpitLock()
        settle(lock)
        t = 0.0
        for i in range(120):
            t += 1 / 60.0
            lock.update(pose(yaw=6.0 * min(1.0, i / 6.0)), t)     # swings out at 60 deg/s, then holds
        du, _ = lock.shift(pose(), 0.5, 0.5, 0.9)
        self.assertAlmostEqual(du, 0.0, delta=0.004, msg="back at rest, the arrow is back on the hologram")

    def test_direction_ignores_the_swing(self):
        lock = CockpitLock()
        settle(lock)
        lock.update(pose(yaw=4.0), 0.016)             # swinging now
        d = lock.direction((0.0, 0.0, 1.0))           # flying along the nose
        self.assertAlmostEqual(d[0], 0.0, delta=0.01)
        self.assertAlmostEqual(d[2], 1.0, delta=0.01)

    def test_big_jumps_are_not_followed(self):
        lock = CockpitLock()
        settle(lock)
        self.assertIsNone(lock.shift(pose(yaw=60.0), 0.6, 0.75, 0.9), "head-look is not a swing")
        self.assertFalse(lock.update(pose(yaw=60.0), 0.016))

    def test_a_restart_mid_roll_waits_for_calm(self):
        # Clicked out during a roll and back in (a gap), still swinging fast: no rest pose is taken until the camera is calm again.
        lock = CockpitLock(fixed_rest=False)
        settle(lock)
        t = 5.0
        for i in range(10):
            lock.update(pose(yaw=6.0 + 3.0 * i), t)       # 180 deg/s of swing right after the gap
            t += 1 / 60.0
        self.assertFalse(lock.ready, "no rest pose from a swinging camera")
        settle(lock, pose(), t + 0.05)
        self.assertTrue(lock.ready)

    def test_fixed_rest_holds_through_a_gap_mid_roll(self):
        # The fixed rest pose (the ship's +z and +y): clicking out mid-roll and back in changes nothing, and a swing far beyond the
        # cockpit's few degrees (a wrong group's rotation) is refused rather than followed.
        lock = CockpitLock()
        lock.update(pose(yaw=5.0), 0.0)                      # first frame mid-swing: the rest pose is still the ship's axes
        du, _ = lock.shift(pose(), 0.625, 0.75, 0.9)
        self.assertAlmostEqual(du, 0.0, places=6)
        lock.reset()
        lock.update(pose(yaw=4.0), 9.0)                      # a long gap, back in during a roll
        du, _ = lock.shift(pose(), 0.625, 0.75, 0.9)
        self.assertAlmostEqual(du, 0.0, places=6)
        self.assertTrue(lock.update(pose(yaw=14.0), 9.1), "a hard roll's 14-degree swing is real and followed")
        self.assertFalse(lock.update(pose(yaw=45.0), 9.2), "45 degrees is no cockpit swing")
        self.assertIsNone(lock.shift(pose(yaw=45.0), 0.625, 0.75, 0.9))

    def test_not_ready_without_a_pose(self):
        lock = CockpitLock()
        self.assertIsNone(lock.shift(pose(), 0.5, 0.5, 0.9))
        self.assertIsNone(lock.direction((0, 0, 1)))


class ParseTests(unittest.TestCase):
    def test_version_2_bytes_parse(self):
        import struct
        from telemetry import FLAG_SHIP_DIRECTION_VALID, FLAG_SHIP_POSE_VALID, parse_cockpit
        raw = bytearray(176)
        struct.pack_into("<4f", raw, 80, 0.0, 0.0, 1.0, 0.0)
        struct.pack_into("<4f", raw, 96, 1.0, 0.0, 0.0, 0.0)
        struct.pack_into("<4f", raw, 112, 0.0, 1.0, 0.0, 0.0)
        struct.pack_into("<4f", raw, 128, 0.0, 0.0, 1.0, 0.0)
        struct.pack_into("<4f", raw, 144, 0.0, 1.2, 0.4, 1.0)
        struct.pack_into("<4f", raw, 160, 1.0, 2.4, 0.0, 0.0)
        d, p = parse_cockpit(bytes(raw), FLAG_SHIP_DIRECTION_VALID | FLAG_SHIP_POSE_VALID)
        self.assertEqual(d, (0.0, 0.0, 1.0))
        for got, want in zip(p.eye, (0.0, 1.2, 0.4)):
            self.assertAlmostEqual(got, want, places=5)
        self.assertAlmostEqual(p.fy, 2.4, places=5)
        self.assertEqual(parse_cockpit(bytes(raw), 0), (None, None), "no flags, nothing taken")
        self.assertEqual(parse_cockpit(bytes(raw[:80]), FLAG_SHIP_POSE_VALID), (None, None), "a version 1 frame has none")


if __name__ == "__main__":
    unittest.main()
