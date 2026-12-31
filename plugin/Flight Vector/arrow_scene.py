"""The heading arrow as screen geometry, for any renderer (native window or Modern Overlay).

The arrow points along the direction of travel in the ship's frame (right, up, forward) and is seen the way the
cockpit's own-ship hologram is: from a fixed viewpoint orbiting the ship by `yaw_deg` (0 = from straight behind, so
forward points into the screen; -90 = from the ship's right, so forward points left) and looking down by `tilt_deg`,
with perspective. So, with yaw and tilt matched to the hologram, travelling straight ahead draws the arrow along the
hologram ship's nose.

Shape: a shaft and a four-sided pyramid head. The head's faces come back sorted far to near with a shade from how much
each faces the viewer, so a renderer that fills them (the native window) shows which way the arrow points in depth;
one that only draws lines (Modern Overlay) still gets every edge.
"""

from __future__ import annotations

import math
from dataclasses import dataclass, field
from typing import List, Optional, Sequence, Tuple

Vec3 = Tuple[float, float, float]
Pt = Tuple[float, float]


@dataclass
class View:
    yaw_deg: float = 0.0
    tilt_deg: float = 25.0
    distance: float = 1.6      # the viewer, in arrow lengths from the centre: smaller is stronger perspective
    # "flat": a flat arrow lying level with the ship (its width runs along the ship's horizontal), so travel away from the
    # viewer reads as an arrow lying on the hologram's plate, narrowing into the distance, not as one standing up.
    # "solid": a shaft and a four-sided pyramid head.
    # "tube": a round shaft (a cylinder) with a round cone for the head, smooth-shaded (asked for 2026-12-05: the flat one read
    # as flat).
    # "chevron": the Elite HUD chevron, outlined and lightly filled (chosen 2026-12-31).
    style: str = "tube"


@dataclass
class Face:
    points: List[Pt]
    depth: float               # larger is farther
    shade: float               # 0..1, 1 facing the viewer
    edge: bool = True          # outline it (the top and bottom faces); the side walls are filled only
    gloss: float = 0.0         # 0..1: how far toward white (a highlight on the round surfaces)


@dataclass
class ArrowScene:
    shaft: List[Pt]            # tail, head base
    shaft_width: float         # a scale for line width: thicker when the shaft is nearer
    faces: List[Face] = field(default_factory=list)   # far to near
    tip: Pt = (0.0, 0.0)
    edges: List[List[Pt]] = field(default_factory=list)  # every edge as polylines, for line-only renderers
    outline: List[Pt] = field(default_factory=list)      # the flat style's outline, closed (first point repeated)
    echo: List[Pt] = field(default_factory=list)         # the chevron style's inner echo line
    hud: bool = False                                    # the chevron style: outlined and lightly filled, not shaded faces


def _unit(a: Vec3) -> Vec3:
    n = math.sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2])
    return (a[0] / n, a[1] / n, a[2] / n) if n > 1e-9 else (0.0, 0.0, 1.0)


def _cross(a: Vec3, b: Vec3) -> Vec3:
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def to_view(p: Vec3, view: View) -> Vec3:
    """Ship frame (right, up, forward) to the viewer's (right, up, depth away from the viewer)."""
    y_ = math.radians(view.yaw_deg)
    t = math.radians(view.tilt_deg)
    x, y, z = p
    # Orbit the viewer about the ship's up axis: yaw -90 puts the viewer on the ship's right, so forward runs left.
    xr = x * math.cos(y_) + z * math.sin(y_)
    zr = -x * math.sin(y_) + z * math.cos(y_)
    # Then look down by the tilt.
    return (xr, y * math.cos(t) + zr * math.sin(t), zr * math.cos(t) - y * math.sin(t))


def project(p: Vec3, view: View, cx: float, cy: float, length: float) -> Tuple[Pt, float, float]:
    """Screen point (y down), the perspective scale there, and depth."""
    vx, vy, depth = to_view(p, view)
    k = view.distance / max(0.2, view.distance + depth)
    return (cx + vx * k * length, cy - vy * k * length), k, depth


def build(direction: Sequence[float], cx: float, cy: float, length: float, view: Optional[View] = None) -> ArrowScene:
    view = view or View()
    a = _unit((float(direction[0]), float(direction[1]), float(direction[2])))
    helper = (0.0, 1.0, 0.0) if abs(a[1]) < 0.9 else (1.0, 0.0, 0.0)
    b = _unit(_cross(a, helper))
    c = _cross(a, b)

    def at(along: float, ub: float = 0.0, uc: float = 0.0) -> Vec3:
        return tuple(along * a[i] + ub * b[i] + uc * c[i] for i in range(3))  # type: ignore[return-value]

    def pr(p: Vec3):
        return project(p, view, cx, cy, length)

    if view.style == "flat":
        return _build_flat(at, pr, view, c)
    if view.style == "chevron":
        return _build_chevron(at, pr)
    if view.style == "tube":
        return _build_tube(at, pr, view, a, b, c)

    tail, base, tip = at(-0.5), at(0.12), at(0.5)
    w = 0.16
    corners = [at(0.12, w, 0.0), at(0.12, 0.0, w), at(0.12, -w, 0.0), at(0.12, 0.0, -w)]

    (t2, kt, _), (b2, kb, _), (tip2, _, _) = pr(tail), pr(base), pr(tip)
    c2 = [pr(q) for q in corners]

    # The viewer's direction in the ship frame, for shading: the inverse of to_view applied to "towards the viewer".
    eye = _unit(_inverse_view((0.0, 0.0, -1.0), view))
    faces: List[Face] = []
    for i in range(4):
        q0, q1 = corners[i], corners[(i + 1) % 4]
        n = _unit(_cross(_sub(q1, q0), _sub(tip, q0)))
        if _dot(n, _sub(q0, base)) < 0:            # outward
            n = (-n[0], -n[1], -n[2])
        facing = _dot(n, eye)
        depth = (c2[i][2] + c2[(i + 1) % 4][2] + pr(tip)[2]) / 3.0
        faces.append(Face([c2[i][0], c2[(i + 1) % 4][0], tip2], depth, max(0.0, min(1.0, 0.5 + 0.5 * facing))))
    nb = (-a[0], -a[1], -a[2])                      # the base square faces back along the shaft
    faces.append(Face([q[0] for q in c2], sum(q[2] for q in c2) / 4.0, max(0.0, min(1.0, 0.5 + 0.5 * _dot(nb, eye)))))
    faces.sort(key=lambda f: -f.depth)

    edges = [[t2, b2]]
    edges.append([c2[0][0], c2[1][0], c2[2][0], c2[3][0], c2[0][0]])
    for q in c2:
        edges.append([q[0], tip2])
    return ArrowScene(shaft=[t2, b2], shaft_width=(kt + kb) / 2.0, faces=faces, tip=tip2, edges=edges)


def _chaikin(points: List[Pt], rounds: int) -> List[Pt]:
    """Corner cutting on a closed polygon: each round replaces every corner with two points a quarter in from it, rounding it off."""
    for _ in range(rounds):
        out: List[Pt] = []
        n = len(points)
        for i in range(n):
            p, q = points[i], points[(i + 1) % n]
            out.append((0.75 * p[0] + 0.25 * q[0], 0.75 * p[1] + 0.25 * q[1]))
            out.append((0.25 * p[0] + 0.75 * q[0], 0.25 * p[1] + 0.75 * q[1]))
        points = out
    return points


def _fillet(points: List[Pt], radius: float, samples: int = 5) -> List[Pt]:
    """Round each corner of a closed polygon: cut back up to `radius` along both edges (never past half an edge) and join the cuts
    with a quadratic curve through the corner. Keeps the shape's proportions, unlike repeated corner cutting."""
    out: List[Pt] = []
    n = len(points)
    for i in range(n):
        p, c, q = points[i - 1], points[i], points[(i + 1) % n]
        d1 = math.hypot(c[0] - p[0], c[1] - p[1])
        d2 = math.hypot(q[0] - c[0], q[1] - c[1])
        r = min(radius, 0.5 * d1, 0.5 * d2)
        if r <= 1e-9:
            out.append(c)
            continue
        a = (c[0] + (p[0] - c[0]) * r / d1, c[1] + (p[1] - c[1]) * r / d1)
        b = (c[0] + (q[0] - c[0]) * r / d2, c[1] + (q[1] - c[1]) * r / d2)
        for k in range(samples + 1):
            t = k / samples
            u = 1.0 - t
            out.append((u * u * a[0] + 2 * u * t * c[0] + t * t * b[0], u * u * a[1] + 2 * u * t * c[1] + t * t * b[1]))
    # Where two cuts meet mid-edge they leave the same point twice: keep one.
    kept = [p for i, p in enumerate(out) if math.hypot(p[0] - out[i - 1][0], p[1] - out[i - 1][1]) > 1e-7]
    return kept


def rounded_outline() -> List[Pt]:
    """The arrow's outline in its own plane, (along, across) in arrow lengths: a round-ended shaft and a head with softened corners."""
    sw, hw, neck = 0.085, 0.25, 0.06
    cap = -0.5 + sw
    # Once round, one way: the shaft's top edge back to the tail, round the back, the bottom edge to the head, the head, home.
    arc = [(cap - sw * math.sin(t), sw * math.cos(t)) for t in (math.pi * k / 6.0 for k in range(7))]   # (cap, +sw) .. (cap, -sw)
    body = [(neck, -sw), (neck, -hw), (0.52, 0.0), (neck, hw)]
    # The whole outline filleted: the neck, barbs and tip round off at the radius, the half circle's short steps barely change.
    return _fillet([(neck, sw)] + arc + body, 0.07, samples=4)


_OUTLINE = rounded_outline()


def _build_chevron(at, pr) -> ArrowScene:
    """The Elite HUD chevron: a swept arrow with a notched tail, lying level with the ship (its width along the ship's
    horizontal, as the flat style), plus an inner echo line. Only the outline, the echo and the tip are needed: the
    renderers outline and lightly fill it in the arrow's colour."""
    try:
        from hud_style import CHEVRON_OUTLINE, CHEVRON_ECHO
    except ImportError:  # pragma: no cover - package import
        from .hud_style import CHEVRON_OUTLINE, CHEVRON_ECHO  # type: ignore
    outline = [pr(at(u, v))[0] for u, v in CHEVRON_OUTLINE]
    outline.append(outline[0])
    echo = [pr(at(u, v))[0] for u, v in CHEVRON_ECHO]
    return ArrowScene(shaft=[], shaft_width=1.0, faces=[], tip=pr(at(0.5))[0], edges=[outline, echo], outline=outline,
                      echo=echo, hud=True)


def _build_flat(at, pr, view: View, normal: Vec3) -> ArrowScene:
    """The flat arrow as a solid slab with a rounded-looking edge: a top and bottom face and the side wall in bands, each band shaded
    as if the edge were a half-round bead (its lighting normal turns from straight down, through outward, to straight up), lit from
    above and behind the viewer, back faces dropped and the rest painted far to near. The shape stays the outline extruded, so no band
    can cross another at the concave neck; the roundness is in the shading (flown 2026-12-05: a slab with flat walls read as flat)."""
    half_t, bands = 0.055, 3
    outline2 = _OUTLINE

    def lift(p: Vec3, k: float) -> Vec3:
        return (p[0] + k * normal[0], p[1] + k * normal[1], p[2] + k * normal[2])

    heights = [half_t * math.sin(-math.pi / 2 + math.pi * k / bands) for k in range(bands + 1)]
    rings = [[lift(at(u, v), h) for u, v in outline2] for h in heights]
    bottom, top = rings[0], rings[-1]
    eye = _unit(_inverse_view((0.0, 0.0, -1.0), view))
    light = _unit((eye[0], eye[1] + 1.2, eye[2]))          # the viewer's side, from above
    centre = tuple(sum(q[i] for q in top + bottom) / (2.0 * len(top)) for i in range(3))

    polys = [(top, normal, normal, True), (bottom, (-normal[0], -normal[1], -normal[2]), (-normal[0], -normal[1], -normal[2]), True)]
    n = len(top)
    for band in range(bands):
        lo, hi = rings[band], rings[band + 1]
        mid_ang = -math.pi / 2 + math.pi * (band + 0.5) / bands
        for i in range(n):
            j = (i + 1) % n
            quad = [hi[i], hi[j], lo[j], lo[i]]
            out = _unit(_cross(_sub(top[j], top[i]), normal))
            mid = tuple(sum(q[k] for q in quad) / 4.0 for k in range(3))
            if _dot(out, _sub(mid, centre)) < 0:
                out = (-out[0], -out[1], -out[2])
            shading = _unit(tuple(math.cos(mid_ang) * out[k] + math.sin(mid_ang) * normal[k] for k in range(3)))
            polys.append((quad, out, shading, False))

    faces: List[Face] = []
    for poly, facing, shading, is_cap in polys:
        if _dot(facing, eye) <= 0.02:                    # facing away: hidden behind the rest
            continue
        projected = [pr(q) for q in poly]
        shade = 0.3 + 0.7 * max(0.0, _dot(shading, light))
        faces.append(Face([p[0] for p in projected], sum(p[2] for p in projected) / len(projected), min(1.0, shade), edge=is_cap))
    faces.sort(key=lambda f: -f.depth)

    # The outline line renderers draw: whichever of the top and bottom faces the viewer sees.
    shown = top if _dot(normal, eye) >= 0 else bottom
    pts = [pr(q)[0] for q in shown]
    outline = pts + [pts[0]]
    tip = pr(at(0.5))[0]                                   # the centreline's tip, for direction checks
    return ArrowScene(shaft=[], shaft_width=1.0, faces=faces, tip=tip, edges=[outline], outline=outline)


TUBE_SIDES = 28
TUBE_RADIUS = 0.055         # the shaft, in arrow lengths
CONE_RADIUS = 0.14          # the head's base
CONE_START = 0.10           # where the head begins along the arrow (tail at -0.5, tip at +0.5)


def _build_tube(at, pr, view: View, a: Vec3, b: Vec3, c: Vec3) -> ArrowScene:
    """A round shaft and a round cone: rings of quads (and triangles for the cone), each with its own outward normal, lit from above
    and behind the viewer with a soft highlight, back faces dropped and the rest painted far to near. Two caps close it: the tail's
    disc and the ring on the back of the head."""
    n = TUBE_SIDES
    eye = _unit(_inverse_view((0.0, 0.0, -1.0), view))
    light = _unit((eye[0] - 0.35, eye[1] + 1.1, eye[2]))      # from above, a little left of the viewer
    half = _unit((light[0] + eye[0], light[1] + eye[1], light[2] + eye[2]))

    def ring_dir(i: int) -> Vec3:
        t = 2.0 * math.pi * i / n
        return tuple(math.cos(t) * b[k] + math.sin(t) * c[k] for k in range(3))  # type: ignore[return-value]

    dirs = [ring_dir(i) for i in range(n)]
    polys = []   # (points 3D, normal)
    stations = [-0.5, -0.25, 0.0, CONE_START]                 # the shaft in pieces, so far-to-near painting stays right
    for s0, s1 in zip(stations, stations[1:]):
        for i in range(n):
            j = (i + 1) % n
            mid = _unit(tuple(dirs[i][k] + dirs[j][k] for k in range(3)))
            p = lambda s, d: tuple(s * a[k] + TUBE_RADIUS * d[k] for k in range(3))
            quad = [p(s0, dirs[i]), p(s1, dirs[i]), p(s1, dirs[j]), p(s0, dirs[j])]
            polys.append((quad, mid))
    # The cone: from the ring at CONE_START (radius CONE_RADIUS) to the tip. Its surface normal leans forward by the cone's slope.
    slope = CONE_RADIUS / (0.5 - CONE_START)
    tip3 = at(0.5)
    for i in range(n):
        j = (i + 1) % n
        mid = _unit(tuple(dirs[i][k] + dirs[j][k] for k in range(3)))
        normal = _unit(tuple(mid[k] + slope * a[k] for k in range(3)))
        base_i = tuple(CONE_START * a[k] + CONE_RADIUS * dirs[i][k] for k in range(3))
        base_j = tuple(CONE_START * a[k] + CONE_RADIUS * dirs[j][k] for k in range(3))
        polys.append(([base_i, tip3, base_j], normal))
    # The back of the head: the ring between the shaft and the cone's rim, facing back.
    back = (-a[0], -a[1], -a[2])
    for i in range(n):
        j = (i + 1) % n
        q = lambda r, d: tuple(CONE_START * a[k] + r * d[k] for k in range(3))
        polys.append(([q(TUBE_RADIUS, dirs[i]), q(CONE_RADIUS, dirs[i]), q(CONE_RADIUS, dirs[j]), q(TUBE_RADIUS, dirs[j])], back))
    # The tail's disc.
    polys.append(([tuple(-0.5 * a[k] + TUBE_RADIUS * d[k] for k in range(3)) for d in dirs], back))

    faces: List[Face] = []
    for poly, normal in polys:
        if _dot(normal, eye) <= 0.0:                          # facing away
            continue
        projected = [pr(q) for q in poly]
        diffuse = max(0.0, _dot(normal, light))
        spec = max(0.0, _dot(normal, half)) ** 24
        faces.append(Face([p_[0] for p_ in projected], sum(p_[2] for p_ in projected) / len(projected),
                          min(1.0, 0.28 + 0.72 * diffuse), edge=False, gloss=min(0.6, 0.6 * spec)))
    faces.sort(key=lambda f: -f.depth)

    # A silhouette for line-only renderers: the shaft's sides, the head's rim and tip, offset across the arrow as the viewer sees it.
    w = _cross(a, eye)
    if _dot(w, w) < 1e-6:
        w = b
    w = _unit(w)

    def edge_pt(s_: float, r: float):
        return pr(tuple(s_ * a[k] + r * w[k] for k in range(3)))[0]
    outline = [edge_pt(-0.5, TUBE_RADIUS), edge_pt(CONE_START, TUBE_RADIUS), edge_pt(CONE_START, CONE_RADIUS), pr(tip3)[0],
               edge_pt(CONE_START, -CONE_RADIUS), edge_pt(CONE_START, -TUBE_RADIUS), edge_pt(-0.5, -TUBE_RADIUS)]
    outline.append(outline[0])
    return ArrowScene(shaft=[], shaft_width=1.0, faces=faces, tip=pr(tip3)[0], edges=[outline], outline=outline)


def _sub(p: Vec3, q: Vec3) -> Vec3:
    return (p[0] - q[0], p[1] - q[1], p[2] - q[2])


def _dot(p: Vec3, q: Vec3) -> float:
    return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]


def _inverse_view(v: Vec3, view: View) -> Vec3:
    """A viewer-frame direction back in the ship frame (to_view is a rotation, so its inverse is its transpose)."""
    y_ = math.radians(view.yaw_deg)
    t = math.radians(view.tilt_deg)
    vx, vy, vd = v
    # undo the tilt
    yy = vy * math.cos(t) - vd * math.sin(t)
    zr = vy * math.sin(t) + vd * math.cos(t)
    # undo the yaw
    x = vx * math.cos(y_) - zr * math.sin(y_)
    z = vx * math.sin(y_) + zr * math.cos(y_)
    return (x, yy, z)


def single_path(scene: ArrowScene) -> List[Pt]:
    """Every edge in one polyline (some retraced), so a line-only renderer needs one item per frame."""
    if scene.outline:
        return list(scene.outline)
    tail, base = scene.shaft
    c = [scene.edges[1][i] for i in range(4)]
    tip = scene.tip
    return [tail, base, c[0], c[1], c[2], c[3], c[0], tip, c[1], tip, c[2], tip, c[3]]
