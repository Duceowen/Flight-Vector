import unittest
from unittest import mock

import overlay
from accel_color import AccelColor, parse_hex


class MarkerDecelColorTests(unittest.TestCase):
    def test_markers_ease_to_slowing_colour_with_hysteresis(self):
        cls = next(c for c in vars(overlay).values() if isinstance(c, type) and hasattr(c, "_show_marker"))
        o = cls.__new__(cls)
        o.prefs = {"color": "#25f807", "opacity": 0.3, "size": 39, "thickness": 6, "accel_colors": True,
                   "accel_color_down": "#FF3030"}
        o._log = lambda _m: None
        o._accel = AccelColor()
        win = mock.Mock()
        o._markers = {"pro": win, "retro": win}
        clock = [100.0]

        def step(accel, seconds):
            o._accel.accel = accel
            end = clock[0] + seconds
            colors = []
            while clock[0] < end - 1e-9:
                clock[0] += 0.05
                o._show_marker("pro", (0.5, 0.5), (0, 0, 3440, 1440), retro=False)
                self.assertEqual(win.show_marker.call_args.args[6], 0.3)
                o._show_marker("retro", (0.5, 0.5), (0, 0, 3440, 1440), retro=True)
                self.assertEqual(win.show_marker.call_args.args[6], 0.3)
                colors.append(win.show_marker.call_args.args[5])
            return colors

        with mock.patch.object(overlay.time, "monotonic", lambda: clock[0]):
            self.assertEqual(set(step(20.0, 0.4)), {"#25f807"})
            self.assertEqual(set(step(-3.0, 0.4)), {"#25f807"})       # not past the on threshold
            mid = step(-10.0, 0.15)
            self.assertNotEqual(mid[-1], "#25f807")
            self.assertNotEqual(mid[-1].upper(), "#FF3030")
            rgb = parse_hex(mid[-1])
            self.assertGreaterEqual(max(rgb), 247)                    # no dark dip while blending
            self.assertEqual(step(-10.0, 0.25)[-1].upper(), "#FF3030")
            self.assertEqual(set(c.upper() for c in step(-3.0, 0.4)), {"#FF3030"})   # hysteresis holds
            self.assertEqual(step(0.0, 0.4)[-1], "#25f807")
            step(-10.0, 0.4)
            o.prefs["accel_colors"] = False
            self.assertEqual(set(step(-10.0, 0.1)), {"#25f807"})


if __name__ == "__main__":
    unittest.main()
