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

try:
    import holo
except ImportError:  # pragma: no cover - package import
    from . import holo  # type: ignore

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
    # "dart": a faceted dart with two chevrons trailing behind it (holo.py), painted by dart_steps rather than as faces.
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

    if view.style == "dart":
        outline = holo.arrow_path(a, holo.roll_target(a, _unit(_inverse_view((0.0, 0.0, -1.0), view))), pr)
        return ArrowScene(shaft=[], shaft_width=1.0, tip=outline[0], edges=[outline], outline=outline)
    if view.style == "flat":
        return _build_flat(at, pr, view, c)
    if view.style == "chevron":
        return _build_chevron(at, pr, view, a, b, c)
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


def dart_steps(direction: Sequence[float], cx: float, cy: float, length: float, view: View, opacity: float,
               previous: Optional[Vec3] = None, ease: float = 1.0):
    """holo's paint steps for the dart, and which way its broad side faces (pass it back in for a smooth roll)."""
    a = _unit((float(direction[0]), float(direction[1]), float(direction[2])))
    eye = _unit(_inverse_view((0.0, 0.0, -1.0), view))
    light = _unit(_inverse_view((-0.45, 0.75, -0.5), view))      # fixed to the viewer: above and to the left
    broad = holo.roll_target(a, eye, previous, ease)
    return holo.arrow_steps(a, broad, eye, light, lambda p: project(p, view, cx, cy, length), length, opacity), broad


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


def _chevron_shapes():
    try:
        from hud_style import CHEVRON_OUTLINE, CHEVRON_ECHO
    except ImportError:  # pragma: no cover - package import
        from .hud_style import CHEVRON_OUTLINE, CHEVRON_ECHO  # type: ignore
    return CHEVRON_OUTLINE, CHEVRON_ECHO


# The 3D chevron (2026-12-31: the flat one lay in the ship's plane and, seen from behind or from the side at the usual
# tilt, collapsed into a thin sliver). A thick bevelled wing plate, plus a fin of the same chevron shape standing
# perpendicular to it, so from every direction some face is seen at an angle and the silhouette keeps its body.
CHEVRON_HALF_T = 0.075       # half thickness of the wing plate, in arrow lengths
CHEVRON_BEVEL = 0.035        # how far the bevel cuts in from the plate's edge, and down from its face
CHEVRON_FIN_HALF = 0.20      # how far the fin reaches above and below the centre plane
CHEVRON_FIN_T = 0.034        # half thickness of the fin
CHEVRON_MIN_WIDTH = 0.30     # the silhouette's narrowest width, as a share of the full wing span, never below this


def _inset(poly, d):
    """A simple polygon moved inward by about d: each vertex along the bisector of its two edges' inward normals."""
    n = len(poly)
    area = sum(poly[i][0] * poly[(i + 1) % n][1] - poly[(i + 1) % n][0] * poly[i][1] for i in range(n))
    sign = 1.0 if area > 0 else -1.0
    out = []
    for i in range(n):
        p, c, q = poly[i - 1], poly[i], poly[(i + 1) % n]
        normals = []
        for s, e in ((p, c), (c, q)):
            dx, dy = e[0] - s[0], e[1] - s[1]
            L = math.hypot(dx, dy) or 1.0
            normals.append((-dy / L * sign, dx / L * sign))
        bx, by = normals[0][0] + normals[1][0], normals[0][1] + normals[1][1]
        bl = math.hypot(bx, by)
        if bl < 1e-9:
            out.append(c)
            continue
        bx, by = bx / bl, by / bl
        cos_half = max(0.35, bx * normals[0][0] + by * normals[0][1])
        out.append((c[0] + bx * d / cos_half, c[1] + by * d / cos_half))
    return out


def _clip_half(poly, keep_positive, cut=0.0):
    """Sutherland-Hodgman clip of a polygon to across >= cut (or <= cut)."""
    out = []
    n = len(poly)
    inside = (lambda v: v >= cut - 1e-12) if keep_positive else (lambda v: v <= cut + 1e-12)
    for i in range(n):
        s, e = poly[i], poly[(i + 1) % n]
        si, ei = inside(s[1]), inside(e[1])
        if si:
            out.append(s)
        if si != ei and abs(e[1] - s[1]) > 1e-12:
            t = (cut - s[1]) / (e[1] - s[1])
            out.append((s[0] + t * (e[0] - s[0]), cut))
    return out


def _hull(points):
    pts = sorted(set((round(x, 6), round(y, 6)) for x, y in points))
    if len(pts) <= 2:
        return pts

    def cross(o, p, q):
        return (p[0] - o[0]) * (q[1] - o[1]) - (p[1] - o[1]) * (q[0] - o[0])
    lower = []
    for p in pts:
        while len(lower) >= 2 and cross(lower[-2], lower[-1], p) <= 0:
            lower.pop()
        lower.append(p)
    upper = []
    for p in reversed(pts):
        while len(upper) >= 2 and cross(upper[-2], upper[-1], p) <= 0:
            upper.pop()
        upper.append(p)
    return lower[:-1] + upper[:-1]


def _min_width(hull):
    """The narrowest width of a convex hull over all directions."""
    if len(hull) < 3:
        return 0.0
    best = float("inf")
    for i in range(len(hull)):
        p, q = hull[i], hull[(i + 1) % len(hull)]
        ex, ey = q[0] - p[0], q[1] - p[1]
        L = math.hypot(ex, ey)
        if L < 1e-9:
            continue
        nx, ny = -ey / L, ex / L
        ds = [(r[0] - p[0]) * nx + (r[1] - p[1]) * ny for r in hull]
        best = min(best, max(ds) - min(ds))
    return best


def _build_chevron(at, pr, view: View, a: Vec3, b: Vec3, c: Vec3) -> ArrowScene:
    """The Elite HUD chevron with 3D volume: a thick bevelled wing plate lying level with the ship and a fin of the same
    chevron shape standing perpendicular to it (above and below), both solid and shaded by a fixed light. The outline is
    the silhouette of the whole solid, so it stays a closed shape from every direction, and the echo line is kept while
    the wing's face is seen well enough to read it."""
    outline2, echo2 = _chevron_shapes()
    eye = _unit(_inverse_view((0.0, 0.0, -1.0), view))
    light = _unit(_inverse_view((-0.35, 0.85, -0.6), view))     # fixed to the viewer: above and a little left

    def wing(u, v, h):
        return at(u, v, h)

    def fin(u, v, s):
        return at(u, s, v)

    wing_face = abs(_dot(c, eye))

    # Minimum silhouette width: the projected cross-section against the full wing span at the same place.
    span = math.dist(pr(at(0.0, 0.26))[0], pr(at(0.0, -0.26))[0])
    cross = [pr(at(0.0, sb * 0.26, sc * CHEVRON_HALF_T))[0] for sb in (-1, 1) for sc in (-1, 1)]
    cross += [pr(at(0.0, sb * CHEVRON_FIN_T, sc * CHEVRON_FIN_HALF))[0] for sb in (-1, 1) for sc in (-1, 1)]
    narrow = _min_width(_hull(cross))
    grow = 1.0
    if span > 1e-6 and narrow < CHEVRON_MIN_WIDTH * span:
        grow = min(2.5, CHEVRON_MIN_WIDTH * span / max(narrow, 1e-6))
    ht = CHEVRON_HALF_T * grow
    fh = CHEVRON_FIN_HALF * grow

    polys = []   # (points3d, outward normal, kind)

    def add_prism(shape, place, half_t, bevel, kind):
        inner = _inset(shape, bevel)
        top = [place(u, v, half_t) for u, v in inner]
        bot = [place(u, v, -half_t) for u, v in inner]
        rim_t = [place(u, v, half_t - bevel) for u, v in shape]
        rim_b = [place(u, v, -(half_t - bevel)) for u, v in shape]
        up = _unit(_sub(place(0.0, 0.0, 1.0), place(0.0, 0.0, 0.0)))
        centre = place(sum(u for u, _ in shape) / len(shape), sum(v for _, v in shape) / len(shape), 0.0)
        polys.append((top, up, kind + "-top"))
        polys.append((bot, (-up[0], -up[1], -up[2]), kind + "-bottom"))
        n = len(shape)
        for i in range(n):
            j = (i + 1) % n
            mid = tuple((rim_t[i][k] + rim_t[j][k] + rim_b[i][k] + rim_b[j][k]) / 4.0 for k in range(3))
            out = _sub(mid, centre)
            out = _sub(out, tuple(_dot(out, up) * up[k] for k in range(3)))
            if _dot(out, out) < 1e-12:
                continue
            out = _unit(out)
            polys.append(([rim_t[i], rim_t[j], rim_b[j], rim_b[i]], out, kind + "-wall"))
            polys.append(([top[i], top[j], rim_t[j], rim_t[i]],
                          _unit(tuple(out[q] + up[q] for q in range(3))), kind + "-bevel"))
            polys.append(([rim_b[i], rim_b[j], bot[j], bot[i]],
                          _unit(tuple(out[q] - up[q] for q in range(3))), kind + "-bevel"))

    add_prism(outline2, wing, ht, CHEVRON_BEVEL, "wing")
    for positive in (True, False):
        part = _clip_half(outline2, positive)
        part = [(u, v / 0.26 * fh) for u, v in part]
        part = _clip_half(part, positive, ht if positive else -ht)
        if len(part) >= 3:
            add_prism(part, fin, CHEVRON_FIN_T, 0.012, "fin")

    faces: List[Face] = []
    for poly, normal, kind in polys:
        if _dot(normal, eye) <= 0.0:
            continue
        projected = [pr(q) for q in poly]
        diffuse = max(0.0, _dot(normal, light))
        shade = 0.70 + 0.30 * diffuse          # high floor: the body stays bright whichever way it faces
        if kind.startswith("fin"):
            shade *= 0.92
        faces.append(Face([p[0] for p in projected], sum(p[2] for p in projected) / len(projected), min(1.0, shade),
                          edge=False))
    faces.sort(key=lambda f: -f.depth)

    hull = _hull([pr(q)[0] for poly, _, _ in polys for q in poly])
    outline = hull + [hull[0]] if hull else []

    echo: List[Pt] = []
    if wing_face > 0.33:
        h = ht if _dot(c, eye) >= 0 else -ht
        echo = [pr(wing(u, v, h))[0] for u, v in echo2]
    return ArrowScene(shaft=[], shaft_width=1.0, faces=faces, tip=pr(at(0.5))[0], edges=[outline], outline=outline,
                      echo=echo, hud=True)


def _silhouette(polys, eye: Vec3, pr) -> List[Pt]:
    """The outline of the visible solid: edges between a front face and a back face (or with no neighbour), chained into one
    closed polyline, retracing where pieces meet. Keeps the chevron's notches, unlike the convex hull."""
    def key(p):
        return (round(p[0], 5), round(p[1], 5), round(p[2], 5))
    edges = {}
    for poly, normal, kind in polys:
        front = _dot(normal, eye) > 0.0
        n = len(poly)
        for i in range(n):
            p, q = poly[i], poly[(i + 1) % n]
            if key(p) == key(q):
                continue
            k = tuple(sorted((key(p), key(q))))
            edges.setdefault(k, []).append((front, p, q))
    segs = []
    for items in edges.values():
        fronts = [it for it in items if it[0]]
        backs = [it for it in items if not it[0]]
        if fronts and (backs or len(items) == 1):
            segs.append((fronts[0][1], fronts[0][2]))
        elif fronts and len(fronts) >= 1 and not backs:
            segs.append((fronts[0][1], fronts[0][2]))
    # chain
    adj = {}
    for i, (p, q) in enumerate(segs):
        adj.setdefault(key(p), []).append(i)
        adj.setdefault(key(q), []).append(i)
    used = set()
    loops = []
    for i in range(len(segs)):
        if i in used:
            continue
        used.add(i)
        p, q = segs[i]
        loop = [p, q]
        while True:
            cur = loop[-1]
            nxt = None
            for j in adj.get(key(cur), []):
                if j not in used:
                    nxt = j
                    break
            if nxt is None:
                break
            used.add(nxt)
            a_, b_ = segs[nxt]
            loop.append(b_ if key(a_) == key(cur) else a_)
            if key(loop[-1]) == key(loop[0]):
                break
        loops.append(loop)
    if not loops:
        return []
    # one path: largest loop first, others joined by retracing to the nearest point
    loops.sort(key=len, reverse=True)
    path = list(loops[0])
    for lp in loops[1:]:
        best = min(range(len(path)), key=lambda i: (path[i][0] - lp[0][0]) ** 2 + (path[i][1] - lp[0][1]) ** 2 + (path[i][2] - lp[0][2]) ** 2)
        back = list(reversed(path[:best + 1]))
        path = path[:best + 1] + lp + [lp[0]] + list(reversed(lp))[1:] + [path[best]] 
    return [pr(p)[0] for p in path]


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
        faces.append(Face([p_[0] for p_ in projected], sum(p_[2] for p_ in projected) / len(projected),
                          min(1.0, 0.72 + 0.28 * diffuse), edge=False, gloss=0.0))
    faces.sort(key=lambda f: -f.depth)

    # A silhouette for line-only renderers: the shaft's sides, the head's rim and tip, offset across the arrow as the viewer sees it.
    w = _cross(a, eye)
    if _dot(w, w) < 1e-6:
        w = b
    w = _unit(w)

    def edge_pt(s_: float, r: float):
        return pr(tuple(s_ * a[k] + r * w[k] for k in range(3)))[0]
    hull = _hull([pr(q)[0] for poly, _normal in polys for q in poly])
    outline = hull + [hull[0]] if hull else []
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
