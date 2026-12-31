import math
import unittest

import arrow_scene as a


def tip_offset(direction, view):
    s = a.build(direction, 0.0, 0.0, 100.0, view)
    return s.tip, s


class ViewTests(unittest.TestCase):
    def test_to_view_is_a_rotation(self):
        for yaw in (-120, -90, -30, 0, 45):
            for tilt in (0, 20, 60):
                v = a.View(yaw, tilt)
                for p in ((1, 0, 0), (0, 1, 0), (0, 0, 1), (0.3, -0.4, 0.866)):
                    q = a.to_view(p, v)
                    self.assertAlmostEqual(math.sqrt(sum(c * c for c in q)), math.sqrt(sum(c * c for c in p)), places=9)
                    back = a._inverse_view(q, v)
                    for x, y in zip(back, p):
                        self.assertAlmostEqual(x, y, places=9)

    def test_from_behind_forward_goes_into_the_screen(self):
        _, depth = a.to_view((0, 0, 1), a.View(0, 0))[0], a.to_view((0, 0, 1), a.View(0, 0))[2]
        self.assertGreater(depth, 0.99)

    def test_from_the_right_forward_points_left(self):
        tip, _ = tip_offset((0, 0, 1), a.View(-90, 0))
        self.assertLess(tip[0], -30)
        self.assertAlmostEqual(tip[1], 0.0, places=6)

    def test_yaw_matches_the_hologram_nose(self):
        # Whatever yaw is set, straight-ahead travel draws along where the ship's nose (forward) projects.
        for yaw in (-150, -90, -60, 30):
            view = a.View(yaw, 20)
            nose, _, _ = a.project((0, 0, 0.5), view, 0, 0, 100)
            tail, _, _ = a.project((0, 0, -0.5), view, 0, 0, 100)
            tip, _ = tip_offset((0, 0, 1), view)
            want = math.atan2(nose[1] - tail[1], nose[0] - tail[0])
            got = math.atan2(tip[1], tip[0])
            self.assertAlmostEqual(math.cos(want - got), 1.0, places=3)


class ShapeTests(unittest.TestCase):
    def test_reverse_is_the_opposite_screen_direction_at_a_level_view(self):
        view = a.View(-90, 0)
        fwd, _ = tip_offset((0, 0, 1), view)
        back, _ = tip_offset((0, 0, -1), view)
        self.assertLess(fwd[0], 0)
        self.assertGreater(back[0], 0)

    def test_head_faces_are_sorted_far_to_near_and_shaded(self):
        _, s = tip_offset((0.3, 0.2, 0.93), a.View(-90, 20, style='solid'))
        depths = [f.depth for f in s.faces]
        self.assertEqual(depths, sorted(depths, reverse=True))
        self.assertEqual(len(s.faces), 5)
        self.assertTrue(all(0.0 <= f.shade <= 1.0 for f in s.faces))

    def test_pointing_at_the_viewer_shows_the_lit_side(self):
        # Pointing at the viewer, the pyramid's sides face the viewer more than when pointing away.
        view = a.View(0, 0, style='solid')
        toward = max(f.shade for f in tip_offset((0, 0, -1), view)[1].faces if len(f.points) == 3)
        away = max(f.shade for f in tip_offset((0, 0, 1), view)[1].faces if len(f.points) == 3)
        self.assertGreater(toward, away)

    def test_perspective_makes_near_larger(self):
        view = a.View(0, 0, style='solid')
        _, near = tip_offset((0, 0, -1), view)
        _, far = tip_offset((0, 0, 1), view)
        size = lambda s: max(abs(p[0]) for f in s.faces for p in f.points)
        self.assertGreater(size(near), size(far))

    def test_edges_cover_the_shape(self):
        _, s = tip_offset((1, 0, 0), a.View(-90, 20, style='solid'))
        self.assertEqual(len(s.edges), 6)
        self.assertTrue(all(math.isfinite(c) for e in s.edges for p in e for c in p))

    def test_straight_up_and_zero_are_safe(self):
        for d in ((0, 1, 0), (0, -1, 0), (0, 0, 0)):
            _, s = tip_offset(d, a.View())
            self.assertTrue(all(math.isfinite(c) for e in s.edges for p in e for c in p))


class FlatTests(unittest.TestCase):
    def test_forward_from_behind_narrows_into_the_distance(self):
        # Seen from behind and above, the far end of a level forward arrow is drawn smaller than its near end: the perspective
        # cue that reads as "forward", where a standing arrow would read as "up".
        view = a.View(0, 35)
        _, k_tail, _ = a.project((0, 0, -0.5), view, 0, 0, 100)
        _, k_tip, _ = a.project((0, 0, 0.5), view, 0, 0, 100)
        self.assertGreater(k_tail, k_tip * 1.2)
        s = a.build((0, 0, 1), 0, 0, 100, view)
        self.assertLess(s.tip[1], 0, "the tip is above the centre on screen")

    def test_outline_is_rounded(self):
        o = a.rounded_outline()
        self.assertGreater(len(o), 30)
        turns = []
        for i in range(len(o)):
            p, q, r = o[i - 1], o[i], o[(i + 1) % len(o)]
            v1 = (q[0] - p[0], q[1] - p[1]); v2 = (r[0] - q[0], r[1] - q[1])
            n1 = math.hypot(*v1); n2 = math.hypot(*v2)
            c = (v1[0] * v2[0] + v1[1] * v2[1]) / (n1 * n2)
            turns.append(math.degrees(math.acos(max(-1.0, min(1.0, c)))))
        self.assertLess(max(turns), 75.0, "no sharp corner left")

    def test_climb_stands_up_and_forward_lies_down(self):
        # A climb shows the arrow at its full height; level forward travel is foreshortened.
        view = a.View(0, 35)
        fwd = a.build((0, 0, 1), 0, 0, 100, view).outline
        climb = a.build((0, 1, 0), 0, 0, 100, view).outline
        height = lambda o: max(q[1] for q in o) - min(q[1] for q in o)
        self.assertGreater(height(climb), height(fwd) * 1.3)

    def test_outline_is_closed_and_single_path_uses_it(self):
        s = a.build((0.4, -0.2, 0.9), 0, 0, 100, a.View(0, 35))
        self.assertEqual(s.outline[0], s.outline[-1])
        self.assertEqual(a.single_path(s), s.outline)
        self.assertEqual(s.shaft, [])

    def test_has_thickness_and_hides_back_faces(self):
        s = a.build((0, 0, 1), 0, 0, 100, a.View(0, 25, style="flat"))
        # Seen from behind and above: the top and some walls, never the bottom, and painted far to near.
        self.assertGreaterEqual(len(s.faces), 2)
        self.assertEqual(sum(1 for f in s.faces if f.edge), 1, "one of top and bottom, never both")
        depths = [f.depth for f in s.faces]
        self.assertEqual(depths, sorted(depths, reverse=True))


class TubeTests(unittest.TestCase):
    def test_round_shaft_and_cone_seen_from_behind(self):
        view = a.View(0, 25)
        self.assertEqual(view.style, "tube")
        s = a.build((0, 0, 1), 0, 0, 100, view)
        self.assertGreater(len(s.faces), 40, "a round surface in many facets")
        self.assertTrue(all(not f.edge for f in s.faces), "smooth: no outlines between facets")
        depths = [f.depth for f in s.faces]
        self.assertEqual(depths, sorted(depths, reverse=True), "painted far to near")
        self.assertLess(s.tip[1], 0, "forward points up the screen, into the distance")
        shades = [f.shade for f in s.faces]
        self.assertGreater(max(shades) - min(shades), 0.15, "shaded across the round surface")
        self.assertGreater(min(shades), 0.7, "gentle: no dark side, so brightness holds as the arrow turns")

    def test_silhouette_for_line_renderers(self):
        s = a.build((0.6, 0.1, 0.8), 0, 0, 100, a.View(-10, 25))
        self.assertEqual(s.outline[0], s.outline[-1])
        self.assertEqual(a.single_path(s), s.outline)

    def test_pointing_at_the_viewer_shows_the_cone_round(self):
        s = a.build((0, 0, -1), 0, 0, 100, a.View(0, 0))
        xs = [p[0] for f in s.faces for p in f.points]
        ys = [p[1] for f in s.faces for p in f.points]
        self.assertAlmostEqual(max(xs) - min(xs), max(ys) - min(ys), delta=2.0, msg="end-on it is a circle")


if __name__ == "__main__":
    unittest.main()
