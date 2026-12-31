import math
import unittest

import modern_overlay as mo


class CanvasMappingTests(unittest.TestCase):
    def test_fill_on_ultrawide_shows_top_left_slice(self):
        # 3440x1440 (the flight machine): scale 2.6875 by width, so the visible canvas is 1280 x 535.8.
        scale, ox, oy = mo.canvas_transform(3440, 1440, "fill")
        self.assertAlmostEqual(scale, 2.6875)
        self.assertEqual((ox, oy), (0.0, 0.0))
        x, y = mo.canvas_point(0.5, 0.5, 3440, 1440, "fill")
        self.assertAlmostEqual(x, 640.0)
        self.assertAlmostEqual(y, 720 / 2.6875)
        x, y = mo.canvas_point(1.0, 1.0, 3440, 1440, "fill")
        self.assertAlmostEqual(x, 1280.0)
        self.assertAlmostEqual(y, 1440 / 2.6875)

    def test_fill_on_4_3_is_the_whole_canvas(self):
        self.assertEqual(mo.canvas_point(0.25, 0.75, 1280, 960, "fill"), (320.0, 720.0))

    def test_fit_centres_the_canvas(self):
        # 1920x1080 fit: scale 1.125, pillarboxed by (1920 - 1440) / 2 = 240.
        scale, ox, oy = mo.canvas_transform(1920, 1080, "fit")
        self.assertAlmostEqual(scale, 1.125)
        self.assertAlmostEqual(ox, 240.0)
        self.assertAlmostEqual(oy, 0.0)
        x, y = mo.canvas_point(0.5, 0.5, 1920, 1080, "fit")
        self.assertAlmostEqual(x, 640.0)
        self.assertAlmostEqual(y, 480.0)

    def test_round_trip_to_screen(self):
        for mode in ("fill", "fit"):
            for (w, h) in ((3440, 1440), (1920, 1080), (1280, 1024)):
                scale, ox, oy = mo.canvas_transform(w, h, mode)
                for u, v in ((0.1, 0.2), (0.5, 0.5), (0.9, 0.95)):
                    cx, cy = mo.canvas_point(u, v, w, h, mode)
                    self.assertAlmostEqual(cx * scale + ox, u * w, places=6)
                    self.assertAlmostEqual(cy * scale + oy, v * h, places=6)

    def test_bad_window_refused(self):
        with self.assertRaises(ValueError):
            mo.canvas_transform(0, 1440)


class SceneTests(unittest.TestCase):
    def test_only_visible_items(self):
        scene = mo.scene_payloads(prograde=(0.5, 0.5), width=3440, height=1440, marker_style="classic")
        self.assertEqual(set(scene), {mo.ID_PREFIX + "pro-ring"})
        ring = scene[mo.ID_PREFIX + "pro-ring"]
        self.assertEqual((ring["x"], ring["y"]), (640, round(720 / 2.6875)))
        self.assertEqual(ring["event"], "LegacyOverlay")
        self.assertEqual(ring["plugin"], "Flight Vector")

    def test_arrow_is_one_item_around_its_centre_with_no_ring_stalk_or_text(self):
        scene = mo.scene_payloads(view=(0.3, 0.2, 0.93), speed=244.6, metres=True, width=3440, height=1440,
                                  arrow_at=(0.625, 0.758), arrow_px=190)
        self.assertEqual(set(scene), {mo.ID_PREFIX + "arrow"})
        cx, cy = mo.canvas_point(0.625, 0.758, 3440, 1440)
        pts = scene[mo.ID_PREFIX + "arrow"]["vector"]
        self.assertGreaterEqual(len(pts), 8, "the round arrow's closed silhouette")
        self.assertEqual(pts[0], pts[-1], "closed")
        xs = [p["x"] for p in pts]
        self.assertTrue(min(xs) < cx < max(xs), "the arrow is drawn around its configured centre")

    def test_no_arrow_without_a_place(self):
        self.assertEqual(mo.scene_payloads(view=(0, 0, 1), width=100, height=100), {})

    def test_retrograde_is_ring_and_slash(self):
        scene = mo.scene_payloads(retrograde=(0.2, 0.3), width=1280, height=960, marker_style="classic")
        self.assertEqual(set(scene), {mo.ID_PREFIX + "retro-ring", mo.ID_PREFIX + "retro-slash"})

    def test_every_payload_parses_as_modern_overlay_legacy(self):
        import json
        scene = mo.scene_payloads(prograde=(0.5, 0.5), retrograde=(0.1, 0.1), view=(0.3, 0.5, 0.8), speed=200, metres=True,
                                  width=3440, height=1440, arrow_at=(0.6, 0.77))
        for p in list(scene.values()) + mo.clear_payloads():
            d = json.loads(mo.legacy_line(p))
            self.assertNotIn("event", d)
            self.assertIn("id", d)


class SmoothingTests(unittest.TestCase):
    def test_converges_and_passes_through_at_zero(self):
        sm = mo.Smoother(tau=0.1)
        sm.update((0.0,), 0.0)
        v = sm.update((1.0,), 0.1)[0]
        self.assertAlmostEqual(v, 1 - math.exp(-1), places=6)
        raw = mo.Smoother(tau=0.0)
        raw.update((0.0,), 0.0)
        self.assertEqual(raw.update((1.0,), 0.01), (1.0,))

    def test_gap_restarts(self):
        sm = mo.Smoother(tau=0.1, reset_after=0.5)
        sm.update((0.0,), 0.0)
        self.assertEqual(sm.update((5.0,), 2.0), (5.0,))


class BudgetTests(unittest.TestCase):
    def test_never_above_modern_overlays_spam_guard(self):
        b = mo.TokenBucket(rate=80, burst=20)
        sent, t = 0, 0.0
        while t < 2.0:
            if b.take(4, t):
                sent += 4
            t += 1 / 120
        self.assertLessEqual(sent, 200)
        self.assertGreater(sent, 150, "but uses most of it: about 20 updates a second of 4 shapes")


class _Module:
    def __init__(self, publisher, result=True):
        self._publisher = publisher
        self.calls = []
        self._result = result

    def send_overlay_message(self, payload):
        self.calls.append(payload)
        return self._result


class LookupTests(unittest.TestCase):
    def test_finds_the_copy_with_a_publisher(self):
        ours = _Module(None)                 # the stray copy an early import made: no publisher
        theirs = _Module(object())           # Modern Overlay's package copy
        found = mo.find_registered_send({"overlay_plugin.overlay_api": ours, "ModernOverlay.overlay_plugin.overlay_api": theirs, "json": object()})
        self.assertIsNotNone(found)
        found({"x": 1})
        self.assertEqual(theirs.calls, [{"x": 1}])
        self.assertEqual(ours.calls, [])

    def test_none_without_a_publisher(self):
        self.assertIsNone(mo.find_registered_send({"overlay_plugin.overlay_api": _Module(None)}))

    def test_module_does_not_import_modern_overlay(self):
        import sys
        self.assertFalse(any(n.endswith("EDMCOverlay.edmcoverlay") or n.endswith("overlay_plugin.overlay_api") for n in sys.modules),
                         "modern_overlay must never import Modern Overlay itself")


class LegacyLineTests(unittest.TestCase):
    def test_shape_line(self):
        import json
        p = mo.scene_payloads(prograde=(0.5, 0.5), width=1280, height=960, color="red", marker_style="classic")[mo.ID_PREFIX + "pro-ring"]
        line = mo.legacy_line(p)
        self.assertTrue(line.endswith(b"\n"))
        d = json.loads(line)
        self.assertNotIn("event", d)
        self.assertNotIn("type", d)
        self.assertEqual((d["shape"], d["x"], d["y"], d["plugin"]), ("circle", 640, 480, "Flight Vector"))

    def test_clear_line_is_id_with_ttl_zero(self):
        import json
        d = json.loads(mo.legacy_line(mo.clear_payloads()[0]))
        self.assertEqual(d["ttl"], 0)
        self.assertEqual(d["id"], mo.IDS[0])
        self.assertNotIn("shape", d)


def _sink(send=None, tcp_ok=False):
    sink = mo.ModernOverlaySink("/nonexistent/plugins/Flight Vector")
    sink._installed = True
    sink._mode_checked = 1e18
    tcp = []

    class _Tcp:
        def send(self, p):
            tcp.append(p)
            return tcp_ok

    sink._tcp = _Tcp()
    if send is not None:
        sink._send = send
    else:
        sink._next_lookup = 1e18
    return sink, tcp


SHOW = dict(width=3440, height=1440, smoothing=0.0)


class SinkTests(unittest.TestCase):
    def test_in_process_route(self):
        sent = []
        sink, tcp = _sink(send=lambda p: sent.append(p) or True)
        sink.show(prograde=(0.5, 0.5), **SHOW)
        self.assertTrue(sent)
        self.assertEqual(tcp, [])
        self.assertEqual(sink.route, "in-process")

    def test_falls_back_to_tcp_when_send_fails(self):
        sink, tcp = _sink(send=lambda p: False, tcp_ok=True)
        sink.show(prograde=(0.5, 0.5), **SHOW)
        self.assertTrue(tcp)
        self.assertEqual(sink.route, "tcp-5010")
        self.assertEqual(sink.failed, 0)

    def test_counts_failures_when_nothing_takes_it(self):
        sink, _ = _sink(tcp_ok=False)
        sink.show(prograde=(0.5, 0.5), **SHOW)
        self.assertGreater(sink.failed, 0)
        self.assertEqual(sink.sent, 0)

    def test_clears_only_what_disappears(self):
        sent = []
        sink, _ = _sink(send=lambda p: sent.append(p) or True)
        sink.show(prograde=(0.5, 0.5), view=(0, 0, 1), arrow_at=(0.6, 0.77), speed=100, marker_style="classic", **SHOW)
        self.assertFalse([p for p in sent if p["type"] == "legacy_clear"], "nothing to clear on the first frame")
        sent.clear()
        sink._bucket = mo.TokenBucket(rate=1e9, burst=1e9)
        sink.show(prograde=None, view=(0, 0, 1), arrow_at=(0.6, 0.77), speed=100, marker_style="classic", **SHOW)   # prograde went off
        clears = [p["id"] for p in sent if p["type"] == "legacy_clear"]
        self.assertEqual(clears, [mo.ID_PREFIX + "pro-ring"])
        sent.clear()
        sink.show(prograde=None, view=(0, 0, 1), arrow_at=(0.6, 0.77), speed=100, marker_style="classic", **SHOW)
        self.assertFalse([p for p in sent if p["type"] == "legacy_clear"], "no repeated clears")
        sent.clear()
        sink.hide()
        self.assertEqual({p["id"] for p in sent}, {mo.ID_PREFIX + "arrow"})
        sent.clear()
        sink.hide()
        self.assertEqual(sent, [])

    def test_budget_holds_back_updates(self):
        sent = []
        sink, _ = _sink(send=lambda p: sent.append(p) or True)
        for _ in range(100):           # all at the same instant: only the burst goes out
            sink.show(prograde=(0.5, 0.5), view=(0, 0, 1), arrow_at=(0.6, 0.77), speed=100, **SHOW)
        self.assertLessEqual(len(sent), 20)

    def test_smoothing_eases_the_marker(self):
        sent = []
        sink, _ = _sink(send=lambda p: sent.append(p) or True)
        sink._bucket = mo.TokenBucket(rate=1e9, burst=1e9)
        sink.show(prograde=(0.5, 0.5), width=1280, height=960, smoothing=1.0, marker_style="classic")
        sent.clear()
        sink.show(prograde=(0.9, 0.5), width=1280, height=960, smoothing=1.0, marker_style="classic")
        x = [p for p in sent if p["id"] == mo.ID_PREFIX + "pro-ring"][0]["x"]
        self.assertGreaterEqual(x, 640)
        self.assertLess(x, 1152, "a jump is eased in, not taken at once")

    def test_not_installed_is_unavailable(self):
        sink = mo.ModernOverlaySink("/nonexistent/plugins/Flight Vector")
        self.assertFalse(sink.available)
        sink.show(prograde=(0.5, 0.5), width=100, height=100)
        self.assertEqual(sink.sent + sink.failed, 0)


if __name__ == "__main__":
    unittest.main()
