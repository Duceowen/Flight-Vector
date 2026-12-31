import unittest
from unittest import mock

import overlay


class MarkerColorTests(unittest.TestCase):
    """The markers keep the player's colour: only the arrow turns green or red with the acceleration."""

    def test_markers_ignore_the_acceleration_colour(self):
        cls = next(c for c in vars(overlay).values() if isinstance(c, type) and hasattr(c, "_show_marker"))
        o = cls.__new__(cls)
        o.prefs = {"color": "#25f807", "opacity": 0.4, "size": 39, "thickness": 6, "accel_colors": True}
        o._log = lambda _m: None
        win = mock.Mock()
        o._markers = {"pro": win, "retro": win}
        for tint in ("#25f807", "#66BD13", "#FF3030"):      # holding speed, starting to brake, braking hard
            o._color = tint
            for key in ("pro", "retro"):
                o._show_marker(key, (0.5, 0.5), (0, 0, 3440, 1440), retro=key == "retro")
                self.assertEqual(win.show_marker.call_args.args[5:7], ("#25f807", 0.4))

    def test_marker_style_is_passed_through(self):
        cls = next(c for c in vars(overlay).values() if isinstance(c, type) and hasattr(c, "_show_marker"))
        o = cls.__new__(cls)
        o._log = lambda _m: None
        win = mock.Mock()
        o._markers = {"pro": win, "retro": win}
        o.prefs = {"color": "#25f807", "opacity": 0.4}
        o._show_marker("pro", (0.5, 0.5), (0, 0, 3440, 1440), retro=False)
        self.assertEqual(win.show_marker.call_args.args[7], "holo")
        o.prefs["marker_style"] = "classic"
        o._show_marker("retro", (0.5, 0.5), (0, 0, 3440, 1440), retro=True)
        self.assertEqual(win.show_marker.call_args.args[7], "classic")


if __name__ == "__main__":
    unittest.main()
