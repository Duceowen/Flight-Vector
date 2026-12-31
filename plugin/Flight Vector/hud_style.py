"""The Elite HUD look (style "hud", chosen 2026-12-31): screen geometry for the prograde / retrograde markers and the
chevron arrow, shared by Flight Vector's own GDI+ windows and the Modern Overlay route. Pure Python, no Windows calls.

Markers, in units of the marker radius r (mockup option B):
- prograde: a ring broken into three arcs, with ticks at the top, left and right that start on the ring in the breaks, and a
  centre dot.
- retrograde: a full ring, an X inside reaching the ring and open at the centre, and four short diagonal ticks outside.
Lines are thin: the thickness setting is capped (hud_line_width) so a high setting does not make the thin look chunky.
The arrow is a swept chevron with a notched tail and an inner echo line, lying level with the ship like the flat arrow.
"""

from __future__ import annotations

import math
from typing import List, Tuple

Pt = Tuple[float, float]

MARKER_STYLES = ("holo", "hud", "classic")
ARROW_STYLES = ("dart", "chevron", "tube", "flat")

PRO_BREAK_DEG = 16.0        # half the break in the prograde ring, each side of a tick
PRO_TICKS = (90.0, 180.0, 0.0)


def hud_line_width(radius: float, thickness: float) -> float:
    """The line width drawn for the HUD markers: at least 3 px at the reference size 39, scaled with the marker size (never
    below 2.5 px, never above 4.5 px). Thicker than the first HUD look (capped at 2 px): thin anti-aliased lines at the user's
    0.3 opacity let the background through and seemed to pulse as the marker moved (2026-12-31). A thinner thickness setting
    is still kept."""
    want = max(2.5, min(4.5, 3.0 * float(radius) / 39.0))
    if float(thickness) < want and float(thickness) < 3.0:
        return max(1.0, float(thickness))
    return want


def hud_arrow_width(length: float) -> float:
    """Outline width of the chevron arrow: 2 px at the mockup's arrow size 219, scaled with the size, 1.5 to 3 px."""
    return max(1.5, min(3.0, 2.0 * float(length) / 219.0))


def _radial(cx: float, cy: float, ang: float, r0: float, r1: float) -> List[Pt]:
    a = math.radians(ang)
    return [(cx + r0 * math.cos(a), cy - r0 * math.sin(a)), (cx + r1 * math.cos(a), cy - r1 * math.sin(a))]


def marker_extent(radius: float, retro: bool) -> float:
    """How far from the centre the marker reaches, in px (for sizing its window)."""
    wing = max(10.0, 0.75 * radius)
    if retro:
        gap = max(3.0, 0.18 * radius)
        return radius + gap + wing * 0.55
    return radius + wing


def marker_geometry(cx: float, cy: float, radius: float, retro: bool, line_width: float = 2.0) -> dict:
    """{"arcs": [(a0, a1)] math degrees CCW, "circle": bool, "lines": [[p0, p1]], "dot": radius or 0} around (cx, cy)."""
    r = float(radius)
    wing = max(10.0, 0.75 * r)
    gap = max(3.0, 0.18 * r)
    if not retro:
        brk = PRO_BREAK_DEG
        arcs = [(90 + brk, 180 - brk), (180 + brk, 360 - brk), (brk, 90 - brk)]
        lines = [_radial(cx, cy, 180.0, r, r + wing), _radial(cx, cy, 0.0, r, r + wing),
                 _radial(cx, cy, 90.0, r, r + wing * 0.8)]
        return {"arcs": arcs, "circle": False, "lines": lines, "dot": max(1.6, line_width * 0.95)}
    lines = [_radial(cx, cy, ang, 0.22 * r, r) for ang in (45.0, 135.0, 225.0, 315.0)]
    lines += [_radial(cx, cy, ang, r + gap, r + gap + wing * 0.55) for ang in (45.0, 135.0, 225.0, 315.0)]
    return {"arcs": [], "circle": True, "lines": lines, "dot": 0.0}


def arc_points(cx: float, cy: float, radius: float, a0: float, a1: float, step_deg: float = 8.0) -> List[Pt]:
    """An arc as a polyline, for renderers that only draw lines."""
    n = max(2, int(math.ceil((a1 - a0) / step_deg)))
    out = []
    for i in range(n + 1):
        a = math.radians(a0 + (a1 - a0) * i / n)
        out.append((cx + radius * math.cos(a), cy - radius * math.sin(a)))
    return out


def marker_polyline(cx: float, cy: float, radius: float, retro: bool, line_width: float = 2.0) -> List[Pt]:
    """The whole marker as one polyline (pieces joined by retracing), so a line-only renderer needs one or two items."""
    g = marker_geometry(cx, cy, radius, retro, line_width)
    pieces: List[List[Pt]] = []
    if g["circle"]:
        pieces.append(arc_points(cx, cy, radius, 0.0, 360.0, 10.0))
    for a0, a1 in g["arcs"]:
        pieces.append(arc_points(cx, cy, radius, a0, a1))
    pieces += g["lines"]
    path: List[Pt] = []
    for piece in pieces:
        if path:
            # retrace back to the start of this piece along the same route is not possible; go back along the piece itself
            path.append(piece[0])
        path.extend(piece)
        if piece is not pieces[-1]:
            path.extend(reversed(piece))
    return path


CHEVRON_OUTLINE = [(0.50, 0.0), (-0.30, 0.26), (-0.50, 0.26), (-0.16, 0.0), (-0.50, -0.26), (-0.30, -0.26)]
CHEVRON_ECHO = [(-0.34, 0.17), (-0.22, 0.17), (0.30, 0.0), (-0.22, -0.17), (-0.34, -0.17)]
