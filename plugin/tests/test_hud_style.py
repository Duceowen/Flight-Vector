import math
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "Flight Vector"))

import arrow_scene  # noqa: E402
import hud_style  # noqa: E402
import modern_overlay as mo  # noqa: E402


class LineWidthTests(unittest.TestCase):
    def test_thickness_is_capped_for_the_hud_markers(self):
        self.assertEqual(hud_style.hud_line_width(39, 6), 3.0)      # the user's size 39, thickness 6: at least 3 px
        self.assertEqual(hud_style.hud_line_width(39, 1), 1.0)      # a thinner setting is kept
        self.assertEqual(hud_style.hud_line_width(14, 6), 2.5)      # never below 2.5 px
        self.assertEqual(hud_style.hud_line_width(60, 6), 4.5)      # never above 4.5 px
        self.assertAlmostEqual(hud_style.hud_line_width(30, 6), 2.5)   # 3 px * 30/39 = 2.3, floored at 2.5

    def test_arrow_width_scales_gently(self):
        self.assertEqual(hud_style.hud_arrow_width(219), 2.0)
        self.assertEqual(hud_style.hud_arrow_width(40), 1.5)
        self.assertEqual(hud_style.hud_arrow_width(400), 3.0)


class MarkerGeometryTests(unittest.TestCase):
    def test_prograde_is_three_arcs_three_ticks_and_a_dot(self):
        g = hud_style.marker_geometry(100, 100, 39, retro=False, line_width=2)
        self.assertEqual(len(g["arcs"]), 3)
        self.assertFalse(g["circle"])
        self.assertEqual(len(g["lines"]), 3)
        self.assertGreater(g["dot"], 0)
        # ticks at up, left, right, starting on the ring
        ends = []
        for (x0, y0), (x1, y1) in g["lines"]:
            self.assertAlmostEqual(math.hypot(x0 - 100, y0 - 100), 39, places=6)
            ends.append((round(x1 - 100), round(y1 - 100)))
        self.assertIn((0, -62), ends)        # up: 39 + 0.8 * wing (wing = 0.75 * 39)
        self.assertTrue(any(x < -60 and y == 0 for x, y in ends))
        self.assertTrue(any(x > 60 and y == 0 for x, y in ends))

    def test_retrograde_is_a_ring_an_x_and_four_diagonal_ticks(self):
        g = hud_style.marker_geometry(0, 0, 39, retro=True, line_width=2)
        self.assertTrue(g["circle"])
        self.assertEqual(g["arcs"], [])
        self.assertEqual(len(g["lines"]), 8)
        self.assertEqual(g["dot"], 0)
        inner = g["lines"][:4]
        for (x0, y0), (x1, y1) in inner:
            self.assertAlmostEqual(math.hypot(x0, y0), 0.22 * 39, places=6)
            self.assertAlmostEqual(math.hypot(x1, y1), 39, places=6)
        for (x0, y0), (x1, y1) in g["lines"][4:]:
            self.assertGreater(math.hypot(x0, y0), 39)

    def test_window_extent_covers_the_ticks(self):
        for retro in (False, True):
            g = hud_style.marker_geometry(0, 0, 39, retro, 2)
            far = max(math.hypot(x, y) for line in g["lines"] for x, y in line)
            self.assertGreaterEqual(hud_style.marker_extent(39, retro) + 0.01, far)


class ChevronTests(unittest.TestCase):
    def test_chevron_outline_is_closed_with_an_echo(self):
        s = arrow_scene.build((0.3, 0.1, 0.9), 50, 50, 200, arrow_scene.View(0, 18, style="chevron"))
        self.assertTrue(s.hud)
        self.assertEqual(s.outline[0], s.outline[-1])
        self.assertGreaterEqual(len(s.outline), 4)
        self.assertEqual(len(s.echo), 5)
        self.assertGreater(len(s.faces), 4, "the 3D chevron has solid faces")

    def test_chevron_points_where_the_flat_arrow_points(self):
        for d in ((0, 0, 1), (1, 0, 0), (0, -1, 0), (-0.4, 0.3, -0.8)):
            view = arrow_scene.View(-10, 25)
            tip = arrow_scene.project(arrow_scene._unit(d) and tuple(0.5 * c for c in arrow_scene._unit(d)), view, 0, 0, 100)[0]
            for style in ("chevron", "flat"):
                s = arrow_scene.build(d, 0, 0, 100, arrow_scene.View(-10, 25, style=style))
                self.assertAlmostEqual(s.tip[0], tip[0], places=4)
                self.assertAlmostEqual(s.tip[1], tip[1], places=4)

    def test_old_styles_are_unchanged(self):
        for style in ("tube", "flat"):
            s = arrow_scene.build((0, 0, 1), 0, 0, 100, arrow_scene.View(0, 25, style=style))
            self.assertFalse(s.hud)
            self.assertEqual(s.echo, [])
            self.assertTrue(s.faces)


class ModernOverlayHudTests(unittest.TestCase):
    def test_hud_markers_are_lines_and_circles(self):
        scene = mo.scene_payloads(prograde=(0.5, 0.5), retrograde=(0.2, 0.3), width=1280, height=960, marker_style="hud")
        ids = set(scene)
        self.assertTrue(ids)
        self.assertTrue(all(i.startswith(mo.ID_PREFIX + "hud-") for i in ids), ids)
        self.assertEqual(len(ids), 7 + 9)
        self.assertTrue(ids <= set(mo.IDS), "every id can be cleared")

    def test_chevron_adds_its_echo_line(self):
        # climbing: the wing face is seen well enough for the echo (straight ahead it is edge-on and the echo is left out)
        scene = mo.scene_payloads(view=(0, 0.6, 0.8), width=1280, height=960, arrow_at=(0.5, 0.5),
                                  arrow_view=arrow_scene.View(0, 18, style="chevron"))
        self.assertEqual(set(scene), {mo.ID_PREFIX + "arrow", mo.ID_PREFIX + "arrow-echo"})

    def test_chevron_keeps_its_body_from_every_direction(self):
        # Straight ahead, sideways and away: the solid 3D chevron's silhouette never collapses into a sliver.
        for d in ((0, 0, 1), (0, 0.2, 1), (0, -0.2, 1), (1, 0, 0), (-1, 0, 0), (0, 0, -1), (0, 1, 0), (0, -1, 0)):
            s = arrow_scene.build(d, 0, 0, 219, arrow_scene.View(0, 18, style="chevron"))
            self.assertTrue(s.faces, d)
            pts = [p for f in s.faces for p in f.points]
            width = arrow_scene._min_width(arrow_scene._hull(pts))
            self.assertGreaterEqual(width, 0.30 * 0.52 * 219, d)
            shades = [f.shade for f in s.faces]
            self.assertGreaterEqual(min(shades), 0.6, d)

    def test_chevron_echo_only_while_the_wing_face_shows(self):
        ahead = arrow_scene.build((0, 0, 1), 0, 0, 219, arrow_scene.View(0, 18, style="chevron"))
        climb = arrow_scene.build((0, 0.6, 0.8), 0, 0, 219, arrow_scene.View(0, 18, style="chevron"))
        self.assertEqual(ahead.echo, [])
        self.assertEqual(len(climb.echo), 5)
    def test_classic_is_still_available(self):
        scene = mo.scene_payloads(prograde=(0.5, 0.5), retrograde=(0.2, 0.3), width=1280, height=960, marker_style="classic")
        self.assertEqual(set(scene), {mo.ID_PREFIX + n for n in ("pro-ring", "retro-ring", "retro-slash")})


class DefaultsTests(unittest.TestCase):
    def test_dart_and_holo_are_the_defaults(self):
        path = os.path.join(HERE, "..", "Flight Vector", "load.py")
        with open(path, encoding="utf-8") as f:
            src = f.read()
        self.assertIn('"arrow_style": "dart"', src)
        self.assertIn('"marker_style": "holo"', src)
        self.assertIn('VERSION = "0.2.0"', src)
        self.assertIn('7: ("arrow_style",)', src)
        self.assertIn('8: ("arrow_style",)', src)
        self.assertIn('9: ("arrow_style", "marker_style", "arrow_tilt")', src)
        self.assertIn('"prefs_version": 9', src)


if __name__ == "__main__":
    unittest.main()
