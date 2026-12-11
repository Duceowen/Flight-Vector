"""Analyse the extended Flight Vector trace: marker (pro/retro UV), velocity, view and ship direction.

Usage: python tools\\analyze_fv_trace_cols.py <fv_trace.csv> [--top 15]
"""

import argparse
import csv
import math


def norm(v):
    return math.sqrt(sum(x * x for x in v))


def vec_angle_deg(a, b):
    na, nb = norm(a), norm(b)
    if na < 1e-9 or nb < 1e-9:
        return float("nan")
    d = sum(x * y for x, y in zip(a, b)) / (na * nb)
    return math.degrees(math.acos(max(-1.0, min(1.0, d))))


def quat_angle_deg(a, b):
    if abs(norm(a) - 1.0) > 0.05 or abs(norm(b) - 1.0) > 0.05:
        return float("nan")
    d = abs(sum(x * y for x, y in zip(a, b)))
    return 2.0 * math.degrees(math.acos(min(1.0, d)))


def pct(v, p):
    if not v:
        return 0.0
    s = sorted(v)
    return s[min(len(s) - 1, max(0, int(round((len(s) - 1) * p / 100.0))))]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("trace")
    ap.add_argument("--top", type=int, default=15)
    args = ap.parse_args()

    rows = []
    with open(args.trace, newline="", encoding="utf-8", errors="replace") as f:
        for r in csv.DictReader(f):
            if r["kind"] != "C":
                continue
            try:
                rows.append({
                    "t": float(r["t"]),
                    "q": [float(r["qx"]), float(r["qy"]), float(r["qz"]), float(r["qw"])],
                    "cam": [float(r[k]) for k in ("fx", "fy", "fz")],
                    "v": [float(r["vx"]), float(r["vy"]), float(r["vz"])],
                    "pro": (float(r["pro_u"]), float(r["pro_v"])),
                    "ret": (float(r["ret_u"]), float(r["ret_v"])),
                    "speed": float(r["speed"]),
                    "pick": int(float(r["pick"] or 0)),
                    "swing": float(r["swing"] or 0),
                })
            except (KeyError, TypeError, ValueError):
                continue
    if not rows:
        print("no C rows with the extended columns; was this trace written by the extended build?")
        return 1
    print("camera samples: %d  span: %.2f s" % (len(rows), rows[-1]["t"] - rows[0]["t"]))
    picks = {}
    for r in rows:
        picks[r["pick"]] = picks.get(r["pick"], 0) + 1
    print("pick counts: %s" % ", ".join("%d=%d" % kv for kv in sorted(picks.items())))

    # Marker values themselves: how often is a marker off screen or absurd?
    for name, idx in (("prograde", "pro"), ("retrograde", "ret")):
        us = [r[idx][0] for r in rows]
        vs = [r[idx][1] for r in rows]
        off = sum(1 for u, v in zip(us, vs) if not (0.0 <= u <= 1.0 and 0.0 <= v <= 1.0))
        wild = sum(1 for u, v in zip(us, vs) if abs(u) > 2.0 or abs(v) > 2.0)
        print("%-11s u range [%.3f, %.3f]  v range [%.3f, %.3f]  off screen %d (%.0f%%)  |u| or |v| > 2: %d"
              % (name, min(us), max(us), min(vs), max(vs), off, 100.0 * off / len(rows), wild))

    pro_d, ret_d, v_rate, q_rate = [], [], [], []
    events = []
    for a, b in zip(rows, rows[1:]):
        dt = b["t"] - a["t"]
        if dt <= 0.001 or dt > 0.2:
            continue
        dp = math.hypot(b["pro"][0] - a["pro"][0], b["pro"][1] - a["pro"][1])
        dr = math.hypot(b["ret"][0] - a["ret"][0], b["ret"][1] - a["ret"][1])
        pro_d.append(dp)
        ret_d.append(dr)
        if norm(b["v"]) > 10.0 and norm(a["v"]) > 10.0:
            v_rate.append(vec_angle_deg(a["v"], b["v"]) / dt)
        qa = quat_angle_deg(a["q"], b["q"])
        if not math.isnan(qa):
            q_rate.append(qa / dt)
        events.append((max(dp, dr), b["t"], dt, dp, dr, norm(b["v"]), qa, b["pick"], b["swing"]))

    for name, v in (("prograde UV step", pro_d), ("retrograde UV step", ret_d), ("velocity dir rate deg/s", v_rate),
                    ("quat rate deg/s", q_rate)):
        print("%-26s p50 %8.4f  p95 %8.4f  p99 %8.4f  max %10.4f" % (name, pct(v, 50), pct(v, 95), pct(v, 99), max(v) if v else 0))

    print("\nworst marker steps:")
    for e in sorted(events, key=lambda x: -x[0])[:args.top]:
        print("  t=%.3f dt=%5.1fms  pro-step=%8.4f retro-step=%8.4f  |v|=%6.1f  q-step=%6.1f deg  pick=%d swing=%.1f"
              % (e[1], e[2] * 1000, e[3], e[4], e[5], e[6], e[7], e[8]))

    turn_p, straight_p = [], []
    for e in events:
        (turn_p if e[6] > 5.0 else straight_p).append(e[3])
    print("\nprograde step while turning (>5 deg quat step): p50 %.4f p95 %.4f n=%d" % (pct(turn_p, 50), pct(turn_p, 95), len(turn_p)))
    print("prograde step straight:                        p50 %.4f p95 %.4f n=%d" % (pct(straight_p, 50), pct(straight_p, 95), len(straight_p)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
