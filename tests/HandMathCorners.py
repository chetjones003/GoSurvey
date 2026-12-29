"""Writes HandMathCorners.inc: the answer key for FILLET and CHAMFER (issue #1908).

Random lines, arcs and polylines, picked at random spots, worked in 60-digit decimals. Two referees:
  * HandMathCornersAutoCAD.txt holds what AutoCAD 2025 (accoreconsole) drew for the same objects and picks. This script
    compares every case with it and prints the tally to stderr.
  * Every arc here is checked to touch both objects at one radius, and to run smoothly into the parts that are kept.
Where several arcs of the radius touch both objects, the one whose ends are nearest the two picks is wanted.
Run: python tests/HandMathCorners.py > tests/HandMathCorners.inc
"""
import math
import pathlib
import random
import sys
from collections import Counter
from decimal import Decimal as D

from HandMathCourses import PI
from HandMathTraverses import atan2, sincos

TURN = 2 * PI
LEAST = D("1e-6")  # a line is never cut to nothing


def cases():
    """The same list the AutoCAD run was made from."""
    rnd = random.Random(1908)

    def num(lo, hi):
        return round(rnd.uniform(lo, hi), 3)

    def line():
        while True:
            c = (num(-50, 50), num(-50, 50), num(-50, 50), num(-50, 50))
            if math.hypot(c[2] - c[0], c[3] - c[1]) > 15:
                return ("L",) + c

    def arc():
        return ("A", num(-40, 40), num(-40, 40), num(8, 45), num(0, 6.28), num(0.8, 5.5))

    def pick(c):
        f = rnd.uniform(0.05, 0.95)
        if c[0] == "L":
            x, y = c[1] + (c[3] - c[1]) * f, c[2] + (c[4] - c[2]) * f
        else:
            t = c[4] + c[5] * f
            x, y = c[1] + c[3] * math.cos(t), c[2] + c[3] * math.sin(t)
        return round(x, 9), round(y, 9)

    out = []
    for count, make in ((70, (line, line)), (110, (line, arc)), (110, (arc, arc))):
        for i in range(count):
            a, b = make[0](), make[1]()
            if i % 2 and make[1] is arc:
                a, b = b, a
            r = 0 if i % 8 == 0 else rnd.choice([1, 2.5, 4, 6, 9, 14, 20, 30])
            out.append(dict(op="F", a=a, b=b, pa=pick(a), pb=pick(b), r=r, s=0))
    for i in range(60):
        a, b = line(), line()
        out.append(dict(op="D" if i % 2 else "G", a=a, b=b, pa=pick(a), pb=pick(b), r=rnd.choice([0, 1, 3, 7, 12]),
                        s=rnd.choice([1, 2, 5, 9]) if i % 2 else rnd.choice([15, 30, 45, 60, 100, 135])))
    for i in range(60):
        n = rnd.choice([3, 4, 5])
        closed = i % 2
        path = []
        for k in range(n):
            t = 6.283 * k / n + rnd.uniform(-0.4, 0.4)
            q = rnd.uniform(15, 50)
            path.append((round(q * math.cos(t), 3), round(q * math.sin(t), 3)))
        if rnd.random() < 0.5:
            path = path[::-1]
        k = rnd.randrange(n) if closed else rnd.randrange(1, n - 1)
        e1, e2 = (k - 1) % n, k
        if rnd.random() < 0.5:
            e1, e2 = e2, e1

        def seg(e):
            return ("L",) + path[e] + path[(e + 1) % n]
        op = "FDG"[i % 3]
        out.append(dict(op="P" + op, p=path, closed=closed, e1=e1, e2=e2, pa=pick(seg(e1)), pb=pick(seg(e2)),
                        r=rnd.choice([1, 3, 6, 10, 20]),
                        s=rnd.choice([1, 2, 5, 9]) if op == "D" else rnd.choice([15, 30, 45, 60, 100])))
    return out


def exact(c):
    return (c[0],) + tuple(D(repr(v)) for v in c[1:])


def dist(p, q):
    return ((p[0] - q[0]) ** 2 + (p[1] - q[1]) ** 2).sqrt()


def turn(a):
    a %= TURN
    return a + TURN if a < 0 else a


def way(c):
    n = dist(c[1:3], c[3:5])
    return (c[3] - c[1]) / n, (c[4] - c[2]) / n


def meets(p, q):
    """Every spot two shapes share: 'L' a line without end, 'A' a full circle."""
    if p[0] == "L" and q[0] == "L":
        (ux, uy), (vx, vy) = way(p), way(q)
        det = ux * vy - uy * vx
        t = ((q[1] - p[1]) * vy - (q[2] - p[2]) * vx) / det
        return [(p[1] + t * ux, p[2] + t * uy)]
    if p[0] != "L" and q[0] == "L":
        p, q = q, p
    if p[0] == "L":  # solve |p + t u - centre|^2 = r^2 for t
        ux, uy = way(p)
        wx, wy = p[1] - q[1], p[2] - q[2]
        b, c = wx * ux + wy * uy, wx * wx + wy * wy - q[3] ** 2
        if b * b < c:
            return []
        h = (b * b - c).sqrt()
        return [(p[1] + t * ux, p[2] + t * uy) for t in (-b - h, -b + h)]
    # the line both circles' equations subtract to
    a, b = 2 * (q[1] - p[1]), 2 * (q[2] - p[2])
    c = p[3] ** 2 - q[3] ** 2 - p[1] ** 2 + q[1] ** 2 - p[2] ** 2 + q[2] ** 2
    at = (a * c / (a * a + b * b), b * c / (a * a + b * b))
    return meets(("L", at[0], at[1], at[0] - b, at[1] + a), p)


def beside(c, r):
    """Where the middle of an arc of radius r touching c can be."""
    if c[0] == "L":
        ux, uy = way(c)
        return [("L", c[1] - uy * s, c[2] + ux * s, c[3] - uy * s, c[4] + ux * s) for s in (r, -r)]
    return [("A", c[1], c[2], q, 0, 0) for q in (c[3] + r, c[3] - r) if q > LEAST]


def touch(c, m):
    if c[0] == "L":
        ux, uy = way(c)
        t = (m[0] - c[1]) * ux + (m[1] - c[2]) * uy
        return c[1] + t * ux, c[2] + t * uy
    d = dist(m, c[1:3])
    return c[1] + (m[0] - c[1]) / d * c[3], c[2] + (m[1] - c[2]) / d * c[3]


def keep(c, at, d):
    """The part of c that leaves 'at' in direction d, or None."""
    if c[0] == "L":
        ux, uy = way(c)
        if ux * d[0] + uy * d[1] > 0:
            return ("L", *at, *c[3:5]) if (c[3] - at[0]) * ux + (c[4] - at[1]) * uy > LEAST else None
        return ("L", *c[1:3], *at) if (at[0] - c[1]) * ux + (at[1] - c[2]) * uy > LEAST else None
    x, y = at[0] - c[1], at[1] - c[2]
    angle = atan2(y, x)
    if x * d[1] - y * d[0] > 0:
        return ("A", *c[1:4], turn(angle), turn(c[4] + c[5] - angle))
    return ("A", *c[1:4], c[4], turn(angle - c[4]))


def picked_way(c, at, pick):
    """Along c from the crossing toward the pick, the pick first brought onto the line's own length."""
    ux, uy = way(c)
    t = (pick[0] - c[1]) * ux + (pick[1] - c[2]) * uy
    t = min(max(t, D(0)), dist(c[1:3], c[3:5])) - ((at[0] - c[1]) * ux + (at[1] - c[2]) * uy)
    return (ux, uy) if t > 0 else (-ux, -uy)


def fillet(a, b, r, pa, pb):
    lines = a[0] == b[0] == "L"
    if lines:
        corner = meets(a, b)[0]
        ways = picked_way(a, corner, pa), picked_way(b, corner, pb)
    best = None
    for p in beside(a, r):
        for q in beside(b, r):
            for m in meets(p, q):
                t1, t2 = touch(a, m), touch(b, m)
                assert abs(dist(t1, m) - r) < D("1e-40") and abs(dist(t2, m) - r) < D("1e-40")
                start, end = atan2(t1[1] - m[1], t1[0] - m[0]), atan2(t2[1] - m[1], t2[0] - m[0])
                sweep = turn(end - start)
                s = 1 if sweep < PI else -1
                if s < 0:
                    sweep -= TURN
                d1 = (s * (t1[1] - m[1]) / r, -s * (t1[0] - m[0]) / r)  # against the arc's travel
                d2 = (-s * (t2[1] - m[1]) / r, s * (t2[0] - m[0]) / r)  # with it
                if lines and not (d1[0] * ways[0][0] + d1[1] * ways[0][1] > 0 and d2[0] * ways[1][0] + d2[1] * ways[1][1] > 0):
                    continue
                k1, k2 = keep(a, t1, d1), keep(b, t2, d2)
                if not k1 or not k2:
                    continue
                away = dist(t1, pa) + dist(t2, pb)
                if best is None or away < best[0]:
                    best = away, k1, k2, ("A", *m, D(r), start, sweep)
    return best[1:] if best else None


def sharp(a, b, pa, pb):
    spots = meets(a, b)
    if not spots:
        return None
    at = min(spots, key=lambda p: dist(p, pa) + dist(p, pb))
    out = []
    for c, pick in ((a, pa), (b, pb)):
        if c[0] == "L":
            out.append(keep(c, at, picked_way(c, at, pick)))
            continue
        cut = turn(atan2(at[1] - c[2], at[0] - c[1]) - c[4])
        spot = turn(atan2(pick[1] - c[2], pick[0] - c[1]) - c[4])
        first = spot >= cut if cut <= c[5] else spot <= c[5] / 2
        angle = c[4] + cut
        out.append(("A", *c[1:4], turn(angle), turn(c[4] + c[5] - angle)) if first else ("A", *c[1:4], c[4], cut))
    return (out[0], out[1], None) if all(out) else None


def chamfer(a, b, op, r, s, pa, pb):
    at = meets(a, b)[0]
    u, v = picked_way(a, at, pa), picked_way(b, at, pb)
    d1 = (at[0] + r * u[0], at[1] + r * u[1])
    if op == "D":
        d2 = (at[0] + s * v[0], at[1] + s * v[1])
    else:  # turn from line 1, at the first chamfer point, by the typed angle toward line 2; meet line 2 on the kept side
        sn, cs = sincos(s * PI / 180)
        side = 1 if u[0] * v[1] - u[1] * v[0] > 0 else -1
        ray = (-u[0] * cs - side * u[1] * sn, -u[1] * cs + side * u[0] * sn)
        det = ray[0] * v[1] - ray[1] * v[0]
        if side * det >= 0:  # never gets there
            return None
        if r == 0:
            d2 = at
        else:
            d2 = meets(("L", *d1, d1[0] + ray[0], d1[1] + ray[1]), b)[0]
    k1, k2 = keep(a, d1, u), keep(b, d2, v)
    if not k1 or not k2:
        return None
    return k1, k2, ("L", *d1, *d2) if r or (op == "D" and s) else None


def corner(c):
    """The polyline's corners after the cut, each with the size of the arc that leaves it."""
    path = [tuple(D(repr(v)) for v in p) for p in c["p"]]
    n = len(path)
    k = c["e2"] if (c["e1"] + 1) % n == c["e2"] else c["e1"]
    first = c["e2"] == k  # the first pick is on the leg that arrives
    before, at, after = path[(k - 1) % n], path[k], path[(k + 1) % n]
    legs = [("L", *before, *at), ("L", *after, *at)]
    picks = [before, after]
    if not first:
        legs.reverse()
        picks.reverse()
    r, s = D(repr(c["r"])), D(repr(c["s"]))
    done = fillet(*legs, r, *picks) if c["op"] == "PF" else chamfer(*legs, c["op"][1], r, s, *picks)
    if not done:
        return None
    cuts = [done[0][3:5], done[1][3:5]]
    size = D(0)
    if c["op"] == "PF":
        sn, cs = sincos(done[2][5] / 4)
        size = sn / cs
    if not first:
        cuts.reverse()
        size = -size
    out = [(*p, D(0)) for p in path]
    out[k:k + 1] = [(*cuts[0], size), (*cuts[1], D(0))]
    return out


def solve(c):
    if c["op"][0] == "P":
        return corner(c)
    a, b = exact(c["a"]), exact(c["b"])
    pa, pb = [tuple(D(repr(v)) for v in c[k]) for k in ("pa", "pb")]
    r, s = D(repr(c["r"])), D(repr(c["s"]))
    if c["op"] != "F":
        return chamfer(a, b, c["op"], r, s, pa, pb)
    if r:
        return fillet(a, b, r, pa, pb)
    if a[0] == b[0] == "L":
        at = meets(a, b)[0]
        k1, k2 = keep(a, at, picked_way(a, at, pa)), keep(b, at, picked_way(b, at, pb))
        return (k1, k2, None) if k1 and k2 else None
    return sharp(a, b, pa, pb)


def autocad():
    """What AutoCAD left: per case, a list of lines ('L') and arcs ('A', always counter-clockwise)."""
    out = []
    for text in pathlib.Path(__file__).with_name("HandMathCornersAutoCAD.txt").read_text().split("\n"):
        if text.startswith("@@"):
            out.append([])
        elif text.startswith(("@LINE", "@ARC")):
            v = {}
            for part in text.split(" ")[1:]:
                code, _, values = part.partition("=")
                v[code] = [D(x) for x in values.split(",") if x]
            if text.startswith("@LINE"):
                out[-1].append(("L", *v["10"][:2], *v["11"][:2]))
            else:
                out[-1].append(("A", *v["10"][:2], v["40"][0], v["50"][0], turn(v["51"][0] - v["50"][0])))
    return out


def same(p, q):
    if p[0] != q[0]:
        return False
    if p[0] == "A" and p[5] < 0:
        p = (*p[:4], p[4] + p[5], -p[5])
    apart = [abs(x - y) for x, y in zip(p[1:], q[1:])]
    if p[0] == "A":
        apart[3] = min(turn(p[4] - q[4]), turn(q[4] - p[4]))
    return max(apart) < D("1e-7")


def ends(c):
    """A line's ends, or an arc's centre, radius, ends and sweep."""
    if c[0] == "L":
        return "KEPT(%s)" % ", ".join("%.12f" % v for v in c[1:])
    spots = []
    for t in (c[4], c[4] + c[5]):
        sn, cs = sincos(t)
        spots += [c[1] + c[3] * cs, c[2] + c[3] * sn]
    return "ARC(%s)" % ", ".join("%.12f" % v for v in (*c[1:4], *spots, c[5]))


def main():
    theirs, tally = autocad(), Counter()
    kinds = {"LL": "two lines", "AL": "line and arc", "LA": "line and arc", "AA": "two arcs"}
    print("// Written by HandMathCorners.py. Do not edit.")
    for i, c in enumerate(cases()):
        got = solve(c)
        if c["op"][0] == "P":
            print('PATH("%s", %s, %s, %d, %d, %d)' % (c["op"], c["r"], c["s"], c["closed"], c["e1"], c["e2"]))
            print(" ".join("AT(%s, %s)" % p for p in c["p"]))
            print("PICKS(%s, %s, %s, %s)" % (*c["pa"], *c["pb"]))
            if got:
                print(" ".join("CORNER(%.12f, %.12f, %.15f)" % p for p in got))
            continue
        a, b = exact(c["a"]), exact(c["b"])
        what = ("chamfer" if c["op"] != "F" else "radius 0" if not c["r"] else "fillet") + ", " + kinds[a[0] + b[0]]
        print('CASE("%s", %s, %s, %s, %s, %s, %s)' % (c["op"], c["r"], c["s"], *c["pa"], *c["pb"]))
        for part in (c["a"], c["b"]):
            print("%s(%s)" % ("LINE" if part[0] == "L" else "CURVE", ", ".join(map(str, part[1:]))))
        if got:
            print("\n".join(ends(g) for g in got if g))
        # AutoCAD drew nothing new and changed nothing when it refused.
        made = theirs[i]
        refused = len(made) == 2 and same(a, made[0]) and same(b, made[1])
        if not got:
            tally[what, "refused by both" if refused else "refused here only"] += 1
        elif refused:
            tally[what, "refused by AutoCAD only"] += 1
        else:
            want = [g for g in got if g]
            tally[what, "same" if len(want) == len(made) and all(map(same, want, made)) else "another arc"] += 1
    for (what, how), count in sorted(tally.items()):
        print("%-24s %-24s %d" % (what, how, count), file=sys.stderr)


if __name__ == "__main__":
    main()
