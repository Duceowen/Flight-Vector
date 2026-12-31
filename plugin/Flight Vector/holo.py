"""The "dart" look for the heading arrow and the "holo" look for the prograde / retrograde markers.

Pure geometry: everything comes back as a list of paint steps in screen pixels, which native_arrow paints with GDI+.

The arrow is a faceted dart with two chevrons trailing behind it. It is mostly seen from behind (the ship flies into the
screen), where a round arrow collapses into a disc; the row of chevrons still leads the eye along the direction of travel.
An arrow may roll freely about its own axis, so it turns its broad side toward the viewer (roll_target).

A paint step is (kind, polygons, width, tone, alpha): kind "fill" or "line" (closed) or "open" (not closed); tone 0 is the
dark keyline, 1 the player's colour, 2 white; alpha 0..1.
"""

from __future__ import annotations

import math
from typing import List, Optional, Tuple

Vec3 = Tuple[float, float, float]
Pt = Tuple[float, float]
Step = Tuple[str, List[List[Pt]], float, float, float]

# The dart, in arrow lengths: along the arrow, across it, and the height of its spine.
TIP, WING, NOTCH, SPINE = 0.50, (-0.05, 0.25), 0.10, (0.13, 0.085)
# Each trailing chevron: where its point is, how far it sweeps back, half its width, its thickness, height, and brightness.
CHEVRONS = ((-0.055, 0.17, 0.19, 0.075, 0.034, 0.88), (-0.285, 0.13, 0.14, 0.064, 0.027, 0.68))


def _dot(p, q):
    return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]


def _sub(p, q):
    return (p[0] - q[0], p[1] - q[1], p[2] - q[2])


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def _unit(a):
    n = math.sqrt(_dot(a, a))
    return (a[0] / n, a[1] / n, a[2] / n) if n > 1e-9 else (0.0, 0.0, 0.0)


def _reject(v, a):
    """The part of v at right angles to the unit vector a."""
    k = _dot(v, a)
    return (v[0] - k * a[0], v[1] - k * a[1], v[2] - k * a[2])


def roll_target(a: Vec3, eye: Vec3, previous: Optional[Vec3] = None, ease: float = 1.0) -> Vec3:
    """The direction the dart's broad side faces: between the ship's up and the viewer. `previous` with `ease` below 1 turns
    toward it gradually, since the ideal roll swings quickly as the arrow passes close to that direction. The dart is the
    same above and below, so it never turns more than a quarter."""
    want = _reject((eye[0], eye[1] + 1.0, eye[2]), a)
    strength = math.sqrt(_dot(want, want))
    kept = _reject(previous, a) if previous is not None else (0.0, 0.0, 0.0)
    if _dot(kept, kept) < 1e-4:
        kept = None
    if strength < 1e-3:
        want = kept or _reject((1.0, 0.0, 0.0), a)
    want = _unit(want)
    if kept is None:
        return want
    kept = _unit(kept)
    if _dot(kept, want) < 0.0:
        want = (-want[0], -want[1], -want[2])
    k = ease * min(1.0, strength / 0.35)
    return _unit(tuple(kept[i] + k * (want[i] - kept[i]) for i in range(3)))


def _solids():
    """[(facets, brightness)] for the dart and its chevrons; a facet is (points, inside point, kind)."""
    out = []
    facets = []
    for side in (1.0, -1.0):
        tip, wing, notch = (TIP, 0.0, 0.0), (WING[0], side * WING[1], 0.0), (NOTCH, 0.0, 0.0)
        inside = (0.12, side * 0.05, 0.0)
        for up in (1.0, -1.0):
            spine = (SPINE[0], 0.0, up * SPINE[1])
            facets.append(([tip, wing, spine], inside, "top"))
            facets.append(([wing, notch, spine], inside, "rear"))
    out.append((facets, 1.0))
    for point, sweep, half, thick, height, bright in CHEVRONS:
        facets = []
        for side in (1.0, -1.0):
            a, b = (point, 0.0, 0.0), (point - sweep, side * half, 0.0)
            c, d = (point - sweep - 0.55 * thick, side * half, 0.0), (point - thick, 0.0, 0.0)
            inside = tuple((a[i] + b[i] + c[i] + d[i]) / 4.0 for i in range(3))
            for up in (1.0, -1.0):
                r0 = (point - 0.55 * thick, 0.0, up * height)
                r1 = (point - sweep - 0.3 * thick, side * half * 0.97, up * height * 0.5)
                facets.append(([a, b, r1, r0], inside, "top"))
                facets.append(([d, r0, r1, c], inside, "rear"))
        out.append((facets, bright))
    return out


SOLIDS = _solids()


def _body(opacity: float) -> Tuple[float, float]:
    """How solid the coloured body and its dark backing are. The bright lines always stay solid, so the shape holds."""
    k = max(0.0, min(1.0, opacity))
    return 0.3 + 0.7 * k, 0.25 + 0.6 * k


def _glow(polys: List[List[Pt]], reach: float, strength: float) -> List[Step]:
    """A soft halo: strokes of the same shape, each a little wider, that add up toward the middle."""
    return [("line", polys, reach * k / 6.0, 1.0, strength * (1.25 - 0.17 * k)) for k in range(6, 0, -1)]


def _wound(poly: List[Pt]) -> List[Pt]:
    """Every polygon the same way round, so several fill as one shape."""
    area = sum(poly[i - 1][0] * poly[i][1] - poly[i][0] * poly[i - 1][1] for i in range(len(poly)))
    return poly if area >= 0 else poly[::-1]


def arrow_steps(a: Vec3, broad: Vec3, eye: Vec3, light: Vec3, project, length: float, opacity: float) -> List[Step]:
    """The dart along the unit vector a. `project` takes a ship-frame point to ((x, y), scale, depth); `eye` and `light` are
    ship-frame directions toward the viewer and the light."""
    across = _cross(broad, a)
    px = length / 219.0
    line = max(1.1, min(2.4, 1.35 * px))
    glass, back = _body(opacity)

    def place(p):
        return tuple(p[0] * a[i] + p[1] * across[i] + p[2] * broad[i] for i in range(3))

    parts = []
    for facets, bright in SOLIDS:
        seen, front, ridges, depth, top_shown = [], [], [], 0.0, False
        for n, (points, inside, kind) in enumerate(facets):
            world = [place(p) for p in points]
            normal = _unit(_cross(_sub(world[1], world[0]), _sub(world[2], world[0])))
            if _dot(normal, _sub(world[0], place(inside))) < 0.0:
                normal = (-normal[0], -normal[1], -normal[2])
            flat = [project(p) for p in world]
            depth += sum(f[2] for f in flat) / len(flat)
            # Seen from the viewer's own position, not just along the view: the perspective is strong.
            area = _dot(normal, _sub(tuple(1.6 * e for e in eye), world[0]))
            if area > 0.0:
                seen.append(([f[0] for f in flat], normal, kind))
            # The bright front edge, or the ridge above it when that hides the front (facets come in top, rear pairs).
            if kind == "top":
                top_shown, edge, ridge = area > 0.0, [flat[0][0], flat[1][0]], [flat[-1][0], flat[1 if len(flat) == 3 else 2][0]]
                if top_shown:
                    front.append((n // 4, edge))
            elif area > 0.0 and not top_shown:
                ridges.append((n // 4, ridge))
        # Four facets a side. A ridge shows only when neither front of its side does; otherwise it is behind the dart.
        shown = {side for side, _edge in front}
        lines = [edge for _side, edge in front] + [ridge for side, ridge in ridges if side not in shown]
        parts.append((depth / len(facets), seen, bright, lines))
    parts.sort(key=lambda p: -p[0])

    steps: List[Step] = []
    every = [_wound(f[0]) for part in parts for f in part[1]]
    steps += _glow(every, 17.0 * px + 2.0, 0.055)
    for _depth, seen, bright, front in parts:
        polys = [_wound(f[0]) for f in seen]
        steps.append(("line", polys, 2.0 * line + 2.2, 0.0, back))
        steps.append(("fill", polys, 0.0, 0.0, back))
        for points, normal, kind in sorted(seen, key=lambda f: f[2]):      # the rear first: the top covers part of it
            lit = max(0.0, _dot(normal, light))
            tone = (0.34 + 0.50 * lit * lit) if kind == "top" else (0.72 + 0.50 * lit)
            steps.append(("fill", [points], 0.0, tone * bright, glass))
            steps.append(("line", [points], line * 0.75, 0.98 * bright, 0.85))
        steps.append(("open", front, line * 1.5, 1.0 + 0.55 * bright * bright, 1.0))
    return steps


def arrow_path(a: Vec3, broad: Vec3, project) -> List[Pt]:
    """The dart and its chevrons as one line (some of it retraced), for a renderer that only draws lines."""
    across = _cross(broad, a)

    def at(u, v):
        return project(tuple(u * a[i] + v * across[i] for i in range(3)))[0]

    path = [at(TIP, 0.0), at(*WING), at(NOTCH, 0.0)]
    points = [at(c[0], 0.0) for c in CHEVRONS]
    for point, (along, sweep, half, *_rest) in zip(points, CHEVRONS):
        path += [point, at(along - sweep, half), point, at(along - sweep, -half), point]
    return path + points[-2::-1] + [at(NOTCH, 0.0), at(WING[0], -WING[1]), at(TIP, 0.0)]


# -- markers -------------------------------------------------------------------------------------------------------------


def marker_reach(radius: float) -> float:
    return 1.78 * radius + 4.0


def _polar(c, r, deg):
    t = math.radians(deg)
    return (c + r * math.cos(t), c - r * math.sin(t))


def _arc(c, r, a0, a1):
    n = max(3, int(abs(a1 - a0) / 5.0))
    return [_polar(c, r, a0 + (a1 - a0) * i / n) for i in range(n + 1)]


def _band(c, r0, r1, a0, a1):
    return _wound(_arc(c, r1, a0, a1) + _arc(c, r0, a1, a0))


def _blade(c, r0, r1, deg, w0, w1):
    """A straight blade along a radius, w0 and w1 wide at its two ends."""
    t = math.radians(deg)
    ux, uy = math.cos(t), -math.sin(t)
    return _wound([(c + r0 * ux - w0 * uy, c + r0 * uy + w0 * ux), (c + r1 * ux - w1 * uy, c + r1 * uy + w1 * ux),
                   (c + r1 * ux + w1 * uy, c + r1 * uy - w1 * ux), (c + r0 * ux + w0 * uy, c + r0 * uy - w0 * ux)])


def marker_steps(c: float, radius: float, thickness: float, retro: bool, opacity: float) -> List[Step]:
    r = float(radius)
    w = max(1.6, min(0.115 * r, 0.035 * r + 0.45 * thickness))      # the ring's weight
    glass, back = _body(opacity)
    if not retro:
        gaps, cut = (90.0, 180.0, 360.0), 11.0
        ring = [_band(c, r - w, r, 90 + cut, 180 - cut), _band(c, r - w, r, 180 + cut, 360 - cut), _band(c, r - w, r, cut, 90 - cut)]
        blades = [_blade(c, 0.86 * r, (1.42 if g == 90.0 else 1.58) * r, g, 0.075 * r, 0.02 * r) for g in gaps]
        d = max(2.4, 0.085 * r)
        core = [[(c, c - d), (c + d, c), (c, c + d), (c - d, c)]]
    else:
        cut = 13.0
        ring = [_band(c, r - w, r, g + cut, g + 90 - cut) for g in (45.0, 135.0, 225.0, 315.0)]
        blades = [_blade(c, 1.24 * r, 0.27 * r, g, 0.075 * r, 0.02 * r) for g in (45.0, 135.0, 225.0, 315.0)]
        core = []
    solid = ring + blades + core
    steps = _glow(solid, 0.34 * r + 2.0, 0.045)
    steps += [("line", solid, 2.6, 0.0, back), ("fill", solid, 0.0, 0.0, back)]
    steps.append(("fill", ring, 0.0, 1.0, glass))
    steps.append(("fill", blades, 0.0, 1.35 if not retro else 1.0, max(glass, 0.8)))
    if core:
        steps.append(("fill", core, 0.0, 1.85, 1.0))
    return steps