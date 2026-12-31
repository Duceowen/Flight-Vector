"""Draw the Flight Vector markers through EDMC Modern Overlay, when it is installed.

Modern Overlay owns a transparent window over the game that other plugins already use (Salty, BeepBeep). Payloads are
"legacy" shapes in a 1280x960 canvas; Modern Overlay scales that canvas onto the game window:

  fill (its default): uniform scale = max(w/1280, h/960), anchored top-left; on a wide window only the top-left part
                      of the canvas is on screen (Salty's notes say the same).
  fit:                uniform scale = min(w/1280, h/960), centred.

So a point at client fraction (u, v) goes to canvas (u*w - ox) / scale, (v*h - oy) / scale. The pure half below
(canvas_point, scene_payloads, Smoother, TokenBucket) has no Windows or EDMC dependency and is unit-tested in test_modern_overlay.py.
"""

from __future__ import annotations

import json
import math
import os
import sys
import time
from typing import Any, Callable, Dict, List, Optional, Tuple

try:
    from . import arrow_scene, hud_style  # type: ignore
except ImportError:
    import arrow_scene  # type: ignore
    import hud_style  # type: ignore

BASE_WIDTH = 1280.0
BASE_HEIGHT = 960.0
ID_PREFIX = "flightvector-"
HUD_IDS = 16
PLUGIN_NAME = "Flight Vector"
ARROW_ID = ID_PREFIX + "arrow"   # the whole arrow as one polyline: one item per frame keeps under the spam limit
IDS = tuple(ID_PREFIX + n for n in ("pro-ring", "retro-ring", "retro-slash")) + (ARROW_ID,) + (
    ID_PREFIX + "arrow-echo",) + tuple(ID_PREFIX + "hud-%d" % i for i in range(HUD_IDS))
# The HUD markers are sent as separate lines and circles (Modern Overlay has no arcs): up to HUD_ITEMS ids per marker.
# Smoothing 1.0 is this time constant (seconds); the arrow and markers settle about 63 % of a change in that long.
MAX_SMOOTHING_TAU = 0.5


def canvas_transform(width: float, height: float, mode: str = "fill") -> Tuple[float, float, float]:
    """(scale, offset_x, offset_y) Modern Overlay uses to put its canvas on a width x height window."""
    if width <= 0 or height <= 0:
        raise ValueError("window dimensions must be positive")
    if mode == "fit":
        scale = min(width / BASE_WIDTH, height / BASE_HEIGHT)
        return scale, (width - BASE_WIDTH * scale) / 2.0, (height - BASE_HEIGHT * scale) / 2.0
    return max(width / BASE_WIDTH, height / BASE_HEIGHT), 0.0, 0.0


def canvas_point(u: float, v: float, width: float, height: float, mode: str = "fill") -> Tuple[float, float]:
    """Client fraction (u, v), (0,0) top left, to Modern Overlay canvas units."""
    scale, ox, oy = canvas_transform(width, height, mode)
    return (u * width - ox) / scale, (v * height - oy) / scale


def _pt(p):
    return {"x": int(round(p[0])), "y": int(round(p[1]))}


def scene_payloads(*, prograde=None, retrograde=None, view=None, speed=None, metres=False,
                   width: float, height: float, mode: str = "fill", color: str = "#39FF14",
                   radius_px: int = 24, thickness_px: int = 3,
                   arrow_at: Optional[Tuple[float, float]] = None, arrow_px: int = 190, arrow_view=None,
                   ttl: int = 1, marker_style: str = "hud") -> Dict[str, Dict[str, Any]]:
    """The LegacyOverlay shapes visible this frame, by id. prograde/retrograde: client fractions (u, v) or None.
    view: (right, up, forward) or None. arrow_at: client fractions of the arrow's centre, or None for no arrow.
    marker_style "hud" draws the Elite HUD markers from lines and circles; "classic" the earlier circles."""
    scale, _, _ = canvas_transform(width, height, mode)
    r = max(2.0, radius_px / scale)
    out: Dict[str, Dict[str, Any]] = {}

    def shape(item_id: str, **fields: Any) -> None:
        d = {"event": "LegacyOverlay", "type": "shape", "id": item_id, "color": color, "ttl": ttl, "plugin": PLUGIN_NAME}
        d.update(fields)
        out[item_id] = d

    hud_ids = iter(ID_PREFIX + "hud-%d" % i for i in range(HUD_IDS))

    def hud_marker(x: float, y: float, retro: bool) -> None:
        w = hud_style.hud_line_width(radius_px, thickness_px) / scale
        geo = hud_style.marker_geometry(x, y, r, retro, w * scale)
        th = max(1, int(round(w)))
        if geo["circle"]:
            shape(next(hud_ids), shape="circle", fill="", x=int(round(x)), y=int(round(y)), radius=round(r, 2), thickness=th)
        for a0, a1 in geo["arcs"]:
            shape(next(hud_ids), shape="vect", vector=[_pt(p) for p in hud_style.arc_points(x, y, r, a0, a1)], thickness=th)
        for line in geo["lines"]:
            shape(next(hud_ids), shape="vect", vector=[_pt(p) for p in line], thickness=th)
        if geo["dot"] > 0:
            d = geo["dot"] / scale
            shape(next(hud_ids), shape="circle", fill=color, x=int(round(x)), y=int(round(y)), radius=round(max(1.0, d), 2),
                  thickness=1)

    hud = marker_style != "classic"
    if prograde is not None:
        x, y = canvas_point(prograde[0], prograde[1], width, height, mode)
        if hud:
            hud_marker(x, y, retro=False)
        else:
            shape(IDS[0], shape="circle", fill="", x=int(round(x)), y=int(round(y)), radius=round(r, 2), thickness=thickness_px)
    if retrograde is not None:
        x, y = canvas_point(retrograde[0], retrograde[1], width, height, mode)
        if hud:
            hud_marker(x, y, retro=True)
        else:
            d = r * 0.7
            shape(IDS[1], shape="circle", fill="", x=int(round(x)), y=int(round(y)), radius=round(r, 2), thickness=thickness_px)
            shape(IDS[2], shape="vect", vector=[_pt((x - d, y + d)), _pt((x + d, y - d))])
    if view is not None and arrow_at is not None:
        cx, cy = canvas_point(arrow_at[0], arrow_at[1], width, height, mode)
        length = max(8.0, arrow_px / scale)
        scene = arrow_scene.build(view, cx, cy, length, arrow_view or arrow_scene.View())
        shape(ARROW_ID, shape="vect", vector=[_pt(p) for p in arrow_scene.single_path(scene)])
        if getattr(scene, "hud", False) and len(scene.echo) >= 2:
            shape(ID_PREFIX + "arrow-echo", shape="vect", vector=[_pt(p) for p in scene.echo])
    return out


def clear_payload(item_id: str) -> Dict[str, Any]:
    return {"event": "LegacyOverlay", "type": "legacy_clear", "id": item_id, "ttl": 0, "plugin": PLUGIN_NAME}


def clear_payloads() -> List[Dict[str, Any]]:
    return [clear_payload(i) for i in IDS]


class Smoother:
    """Exponential smoothing by elapsed time: tau seconds to cover about 63 % of a change; tau 0 passes values through.
    Vectors of any length; a gap longer than `reset_after` starts again rather than sweeping across the gap."""

    def __init__(self, tau: float = 0.08, reset_after: float = 0.5):
        self.tau = tau
        self.reset_after = reset_after
        self._value: Optional[List[float]] = None
        self._at = 0.0

    def reset(self) -> None:
        self._value = None

    def update(self, value, now: float):
        if self._value is None or len(value) != len(self._value) or now - self._at > self.reset_after or self.tau <= 0:
            self._value = list(value)
        else:
            k = 1.0 - math.exp(-(now - self._at) / self.tau)
            self._value = [a + k * (b - a) for a, b in zip(self._value, value)]
        self._at = now
        return tuple(self._value)


class TokenBucket:
    """At most `rate` payloads a second over time, up to `burst` at once (Modern Overlay drops a plugin over 200 per 2 s)."""

    def __init__(self, rate: float = 80.0, burst: float = 20.0):
        self.rate = rate
        self.burst = burst
        self._tokens = burst
        self._at: Optional[float] = None

    def take(self, n: int, now: float) -> bool:
        if self._at is not None:
            self._tokens = min(self.burst, self._tokens + (now - self._at) * self.rate)
        self._at = now
        if n <= self._tokens:
            self._tokens -= n
            return True
        return False


def find_registered_send(modules=None) -> Optional[Callable[[Dict[str, Any]], bool]]:
    """Modern Overlay's own send_overlay_message: the overlay_api module that has a publisher registered.

    Never import it ourselves. EDMC loads plugins in name order and "Flight Vector" loads before "ModernOverlay"; an
    early `from EDMCOverlay import edmcoverlay` made a second copy of overlay_plugin.overlay_api, and Modern Overlay then
    registered its publisher on its own package copy, so every send through ours returned False (2026-12-05)."""
    for name, mod in list((modules if modules is not None else sys.modules).items()):
        if name.endswith("overlay_plugin.overlay_api") and getattr(mod, "_publisher", None) is not None:
            send = getattr(mod, "send_overlay_message", None)
            if callable(send):
                return send
    return None


def legacy_line(payload: Dict[str, Any]) -> bytes:
    """One payload in the original edmcoverlay TCP form (Modern Overlay's compatibility server on 127.0.0.1:5010):
    no event/type keys; a clear is an id with ttl 0."""
    if payload.get("type") == "legacy_clear":
        d = {"id": payload["id"], "ttl": 0}
    else:
        d = {k: v for k, v in payload.items() if k not in ("event", "type")}
    if "plugin" in payload:
        d["plugin"] = payload["plugin"]
    return (json.dumps(d) + "\n").encode("utf-8")


class _LegacySocket:
    """A kept-open connection to Modern Overlay's legacy TCP server; reconnects at most once a second."""

    def __init__(self, host: str = "127.0.0.1", port: int = 5010):
        self._addr = (host, port)
        self._sock = None
        self._next_try = 0.0

    def send(self, payload: Dict[str, Any]) -> bool:
        import socket
        if self._sock is None:
            now = time.monotonic()
            if now < self._next_try:
                return False
            self._next_try = now + 1.0
            try:
                self._sock = socket.create_connection(self._addr, timeout=0.2)
            except OSError:
                self._sock = None
                return False
        try:
            self._sock.sendall(legacy_line(payload))
            return True
        except OSError:
            try:
                self._sock.close()
            except OSError:
                pass
            self._sock = None
            return False

    def close(self) -> None:
        if self._sock is not None:
            try:
                self._sock.close()
            except OSError:
                pass
            self._sock = None


class ModernOverlaySink:
    """Sends the visible shapes to Modern Overlay within a payload budget (TokenBucket: 80 a second, under its spam guard
    of 200 per 2 s): about 30 updates a second for the marker and arrow together. Only changes of visibility send clears."""

    def __init__(self, plugin_dir: str, log: Optional[Callable[[str], None]] = None):
        self._log = log or (lambda _m: None)
        overlay_dir = os.path.join(os.path.dirname(os.path.abspath(plugin_dir)), "ModernOverlay")
        self._installed = os.path.isdir(overlay_dir)
        self._send = None          # Modern Overlay's in-process sender, looked up when first needed
        self._next_lookup = 0.0
        self._tcp = _LegacySocket()
        self._route = ""
        self._settings = os.path.join(overlay_dir, "overlay_settings.json")
        self._bucket = TokenBucket(rate=90.0, burst=10.0)
        self._visible: set = set()
        self._pro, self._retro, self._view = Smoother(), Smoother(), Smoother()
        self._shown = False
        self._mode = "fill"
        self._mode_checked = 0.0
        self.sent = 0
        self.failed = 0
        self._log("Modern Overlay: %s" % ("installed; markers are drawn through it" if self._installed else "not installed; using Flight Vector's own window"))

    @property
    def available(self) -> bool:
        return self._installed

    @property
    def route(self) -> str:
        return self._route

    def _scale_mode(self) -> str:
        now = time.monotonic()
        if now - self._mode_checked > 5.0:
            self._mode_checked = now
            try:
                with open(self._settings, encoding="utf-8") as f:
                    mode = str(json.load(f).get("scale_mode", "fill")).lower()
                self._mode = mode if mode in ("fill", "fit") else "fill"
            except Exception:
                pass
        return self._mode

    def _deliver(self, payload: Dict[str, Any]) -> bool:
        if self._send is None and time.monotonic() >= self._next_lookup:
            self._send = find_registered_send()
            if self._send is None:
                self._next_lookup = time.monotonic() + 1.0
        if self._send is not None:
            try:
                if self._send(payload):
                    self._set_route("in-process")
                    return True
            except Exception:
                pass
            self._send = None      # look it up again next time (Modern Overlay restarted, or not ready yet)
        if self._tcp.send(payload):
            self._set_route("tcp-5010")
            return True
        return False

    def _set_route(self, route: str) -> None:
        if route != self._route:
            self._route = route
            self._log("Modern Overlay: sending %s" % ("through its plugin API" if route == "in-process" else "to its legacy TCP server on 127.0.0.1:5010"))

    def _emit(self, payloads: List[Dict[str, Any]]) -> None:
        for p in payloads:
            if self._deliver(p):
                self.sent += 1
            else:
                self.failed += 1

    def show(self, *, prograde=None, retrograde=None, view=None, speed=None, metres=False, width: int, height: int,
             color: str = "#FF7100", radius_px: int = 24, thickness_px: int = 3, arrow_at=None, arrow_px: int = 190,
             arrow_view=None, smoothing: float = 0.6, marker_style: str = "hud") -> None:
        if not self._installed:
            return
        now = time.monotonic()
        tau = max(0.0, min(1.0, smoothing)) * MAX_SMOOTHING_TAU
        for sm in (self._pro, self._retro, self._view):
            sm.tau = tau
        prograde = self._pro.update(prograde, now) if prograde is not None else self._pro.reset()
        retrograde = self._retro.update(retrograde, now) if retrograde is not None else self._retro.reset()
        if view is not None:
            v = self._view.update(view, now)
            n = math.sqrt(sum(c * c for c in v)) or 1.0
            view = tuple(c / n for c in v)
        else:
            self._view.reset()
        scene = scene_payloads(prograde=prograde, retrograde=retrograde, view=view, speed=speed, metres=metres,
                               width=width, height=height, mode=self._scale_mode(), color=color,
                               radius_px=radius_px, thickness_px=thickness_px, arrow_at=arrow_at, arrow_px=arrow_px,
                               arrow_view=arrow_view, marker_style=marker_style)
        gone = [i for i in self._visible if i not in scene]
        batch = list(scene.values()) + [clear_payload(i) for i in gone]
        if not batch or not self._bucket.take(len(batch), now):
            return
        self._emit(batch)
        self._visible = set(scene)
        self._shown = bool(scene)

    def hide(self) -> None:
        if not self._installed or not self._visible:
            return
        self._emit([clear_payload(i) for i in self._visible])
        self._visible = set()
        self._shown = False
        for sm in (self._pro, self._retro, self._view):
            sm.reset()
