import unittest

from accel_color import AccelColor, parse_hex

BASE, UP, DOWN = "#FF7100", "#30E040", "#FF3030"


def run(ac, speeds, dt=1 / 60.0, start=0.0):
    t, out = start, None
    for s in speeds:
        out = ac.update(s, t, BASE, UP, DOWN)
        t += dt
    return out, t


class AccelColorTests(unittest.TestCase):
    def test_steady_speed_stays_orange(self):
        ac = AccelColor()
        out, _ = run(ac, [300.0] * 240)
        self.assertEqual(out, "#FF7100")

    def test_small_wobble_stays_orange(self):
        ac = AccelColor()
        out, _ = run(ac, [300.0 + (1.0 if i % 2 else -1.0) for i in range(240)])
        r, g, b = parse_hex(out)
        self.assertAlmostEqual(g, 113, delta=6)

    def test_speeding_up_turns_green(self):
        ac = AccelColor()
        out, _ = run(ac, [100.0 + 80.0 * i / 60.0 for i in range(180)])   # +80 m/s^2 for 3 s (a boost)
        r, g, b = parse_hex(out)
        self.assertGreater(g, 200)
        self.assertLess(r, 90)

    def test_slowing_down_turns_red(self):
        ac = AccelColor()
        out, _ = run(ac, [400.0 - 80.0 * i / 60.0 for i in range(180)])
        r, g, b = parse_hex(out)
        self.assertGreater(r, 240)
        self.assertLess(g, 70)

    def test_no_flash_on_a_single_spike(self):
        # One reading 60 m/s off for one frame: the colour barely moves.
        ac = AccelColor()
        run(ac, [300.0] * 60)
        speeds = [300.0] * 10
        speeds[5] = 360.0
        worst = 0.0
        t = 1.0
        for s in speeds:
            r, g, b = parse_hex(ac.update(s, t, BASE, UP, DOWN))
            worst = max(worst, abs(g - 113))
            t += 1 / 60.0
        self.assertLess(worst, 25)

    def test_change_is_gradual(self):
        # Frame to frame the colour moves only a little, even when the acceleration jumps from 0 to a boost.
        ac = AccelColor()
        run(ac, [100.0] * 60)
        prev = parse_hex("#FF7100")
        t = 1.0
        biggest = 0.0
        for i in range(120):
            cur = parse_hex(ac.update(100.0 + 120.0 * i / 60.0, t, BASE, UP, DOWN))
            biggest = max(biggest, max(abs(cur[k] - prev[k]) for k in range(3)))
            prev = cur
            t += 1 / 60.0
        self.assertLess(biggest, 12)

    def test_back_to_orange_after_settling(self):
        ac = AccelColor()
        run(ac, [100.0 + 80.0 * i / 60.0 for i in range(120)])
        out, _ = run(ac, [260.0] * 300, start=2.0)
        self.assertEqual(out, "#FF7100")


if __name__ == "__main__":
    unittest.main()
