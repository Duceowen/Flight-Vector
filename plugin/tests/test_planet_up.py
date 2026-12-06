import math
import random
import struct
import unittest

import planet_up as pu
from telemetry import FLAG_SHIP_QUAT_VALID, parse_ship_quat


class Frame:
    def __init__(self, q, d, speed):
        self.ship_quat, self.ship_direction, self.speed = q, d, speed


def axis_angle(ax, deg):
    n = math.sqrt(sum(c * c for c in ax))
    s = math.sin(math.radians(deg) / 2) / n
    return (ax[0] * s, ax[1] * s, ax[2] * s, math.cos(math.radians(deg) / 2))


class PlanetUpTests(unittest.TestCase):
    def fly(self, up, q):
        t = [0.0]
        logs = []
        probe = pu.PlanetUpProbe(logs.append, clock=lambda: t[0])
        rng = random.Random(4)
        alt = 4000.0
        qc = (-q[0], -q[1], -q[2], q[3])
        for _ in range(200):
            d = [rng.gauss(0, 1) for _ in range(3)]
            n = math.sqrt(sum(c * c for c in d))
            d = [c / n for c in d]                          # world direction of travel
            ds = pu.rotate(qc, d)                           # in the ship's frame, as published
            for _ in range(10):
                probe.note_frame(Frame(q, ds, 150.0))
                t[0] += 0.05
                alt += sum(d[i] * up[i] for i in range(3)) * 150.0 * 0.05
            probe.note_status({"Flags": pu.HAS_LAT_LONG, "Altitude": round(alt)})
        return probe, logs

    def test_up_is_found_from_the_altitude_rate(self):
        up = (0.0, 0.6, 0.8)
        probe, logs = self.fly(up, axis_angle((1, 2, 0), 35))
        est, rms, n = probe.estimate()
        self.assertGreater(n, 50)
        for a, b in zip(est, up):
            self.assertAlmostEqual(a, b, delta=0.01)
        self.assertIn("length=1.0", logs[-1])

    def test_level_flight_reads_zero_pitch_and_roll(self):
        q = axis_angle((0, 1, 0), 70)                       # yawed only: level
        up = pu.rotate(q, (0.0, 1.0, 0.0))
        probe, _ = self.fly(up, q)
        pitch, roll = probe.attitude(up)
        self.assertAlmostEqual(pitch, 0.0, delta=0.5)
        self.assertAlmostEqual(roll, 0.0, delta=0.5)
        nose_up = axis_angle((1, 0, 0), -20)                # +z toward +y
        probe._q = nose_up
        self.assertAlmostEqual(probe.attitude((0.0, 1.0, 0.0))[0], 20.0, delta=0.5)

    def test_leaving_the_planet_drops_the_samples(self):
        probe, logs = self.fly((0, 1, 0), (0, 0, 0, 1))
        probe.note_status({"Flags": 0})
        self.assertIsNone(probe.estimate())

    def test_ship_quat_parses_from_a_192_byte_frame(self):
        raw = bytearray(192)
        struct.pack_into("<4f", raw, 176, 0.0, 0.0, 0.6, 0.8)
        q = parse_ship_quat(bytes(raw), FLAG_SHIP_QUAT_VALID)
        for a, b in zip(q, (0.0, 0.0, 0.6, 0.8)):
            self.assertAlmostEqual(a, b, places=6)
        self.assertIsNone(parse_ship_quat(bytes(raw), 0))
        self.assertIsNone(parse_ship_quat(bytes(raw[:176]), FLAG_SHIP_QUAT_VALID))


if __name__ == "__main__":
    unittest.main()
