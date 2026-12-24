"""Writes HandMathVolumes.inc: the answer key for cut and fill between two surfaces (issue #1908).

Coordinates are thousandths. Everything is worked in exact fractions. The plan is sliced at every corner and every
place two lines cross, so each slice is a stack of trapezoids with one flat face of each surface over it; GoSurvey
cuts triangle against triangle instead. HandMathVolumes.ps1 checks the key by adding up thin cross-sections.
Run: python tests/HandMathVolumes.py > tests/HandMathVolumes.inc
"""
import bisect
import math
import random
from decimal import Decimal as D
from fractions import Fraction as F


def out(v):
    return format((D(v.numerator) / D(v.denominator)).quantize(D("1e-12")), "f")


def side(a, b, x, y):
    return (b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0])


class Surface:
    def __init__(self, points, triangles):
        self.points, self.triangles = points, triangles  # counter-clockwise
        self.planes = []
        for t in triangles:
            a, b, c = (points[i] for i in t)
            det = side(a, b, c[0], c[1])
            sx = F((b[2] - a[2]) * (c[1] - a[1]) - (c[2] - a[2]) * (b[1] - a[1]), det)
            sy = F((c[2] - a[2]) * (b[0] - a[0]) - (b[2] - a[2]) * (c[0] - a[0]), det)
            self.planes.append((sx, sy, a[2] - sx * a[0] - sy * a[1]))

    def edges(self):
        return {tuple(sorted((t[i], t[(i + 1) % 3]))) for t in self.triangles for i in range(3)}

    def segments(self):
        return [(self.points[a][:2], self.points[b][:2]) for a, b in self.edges()]

    def face(self, x, y):
        for t, plane in zip(self.triangles, self.planes):
            a, b, c = (self.points[i] for i in t)
            if side(a, b, x, y) > 0 and side(b, c, x, y) > 0 and side(c, a, x, y) > 0:
                return plane
        return None


def inside(ring, x, y):
    odd = False
    for a, b in zip(ring, ring[1:] + ring[:1]):
        if (a[1] > y) != (b[1] > y) and x < a[0] + F(b[0] - a[0], b[1] - a[1]) * (y - a[1]):
            odd = not odd
    return odd


def positive(area, d):
    """Volume and plan area where a flat face over a triangle is above zero."""
    up = [v for v in d if v > 0]
    down = [v for v in d if v < 0]
    if not up:
        return F(0), F(0)
    if not down:
        return area * sum(d) / 3, area
    if len(up) == 1 or len(up) + len(down) < 3:
        p = up[0]
        others = list(d)
        others.remove(p)
        share = p * p / ((p - others[0]) * (p - others[1]))
        return area * share * p / 3, area * share
    q = down[0]
    share = q * q / ((q - up[0]) * (q - up[1]))
    return area * sum(d) / 3 - area * share * q / 3, area * (1 - share)


def compare(base, other, ring):
    lines = [(min(s), max(s)) for s in base.segments() + other.segments() + (list(zip(ring, ring[1:] + ring[:1])) if ring else [])]
    lines = sorted({s for s in lines})
    xs = {F(p[0]) for s in lines for p in s}
    for i, (a, b) in enumerate(lines):
        for c, d in lines[i + 1:]:
            if c[0] > b[0]:
                break
            s0, s1 = side(a, b, *c), side(a, b, *d)
            t0, t1 = side(c, d, *a), side(c, d, *b)
            if (s0 < 0) != (s1 < 0) and (t0 < 0) != (t1 < 0) and s0 != s1:
                xs.add(c[0] + F(s0, s0 - s1) * (d[0] - c[0]))
    xs = sorted(xs)
    upright = [s for s in lines if s[0][0] != s[1][0]]
    active = [[] for _ in xs]
    for s in upright:
        for k in range(bisect.bisect_left(xs, s[0][0]), bisect.bisect_left(xs, s[1][0])):
            active[k].append(s)
    total = dict(common=F(0), cut=F(0), fill=F(0), cutArea=F(0), fillArea=F(0))

    def at(s, x):
        return s[0][1] + F(s[1][1] - s[0][1], s[1][0] - s[0][0]) * (x - s[0][0])
    for k in range(len(xs) - 1):
        x0, x1 = xs[k], xs[k + 1]
        xm = (x0 + x1) / 2
        stack = sorted((at(s, x0) + at(s, x1), at(s, x0), at(s, x1)) for s in active[k])
        for lo, hi in zip(stack, stack[1:]):
            if lo[0] == hi[0]:
                continue
            ym = (lo[0] + hi[0]) / 4
            p, q = base.face(xm, ym), other.face(xm, ym)
            if p is None or q is None or (ring and not inside(ring, xm, ym)):
                continue
            g = [p[i] - q[i] for i in range(3)]

            def d(x, y):
                return g[0] * x + g[1] * y + g[2]
            corners = [(x0, lo[1]), (x1, lo[2]), (x1, hi[2]), (x0, hi[1])]
            for tri in ((0, 1, 2), (0, 2, 3)):
                a, b, c = (corners[i] for i in tri)
                area = F(side(a, b, *c)) / 2
                if area == 0:
                    continue
                v = [d(*a), d(*b), d(*c)]
                total["common"] += area
                for sign, name in ((1, "cut"), (-1, "fill")):
                    volume, plan = positive(area, [sign * w for w in v])
                    total[name] += volume
                    total[name + "Area"] += plan
    return total


def mesh(rng, x, y, w, h, nx, ny, z, relief, holes):
    dx, dy = w // nx, h // ny
    pts = []
    for j in range(ny + 1):
        for i in range(nx + 1):
            pts.append((x + i * dx + rng.randint(-dx // 4, dx // 4), y + j * dy + rng.randint(-dy // 4, dy // 4),
                        z + rng.randint(-relief, relief)))
    tris = []
    for j in range(ny):
        for i in range(nx):
            a = j * (nx + 1) + i
            b, c, d = a + 1, a + nx + 2, a + nx + 1
            both = ((a, b, c), (a, c, d)) if rng.random() < 0.5 else ((a, b, d), (b, c, d))
            tris += [t for t in both if rng.random() >= holes]
    good = []
    for t in tris:
        s = side(pts[t[0]], pts[t[1]], pts[t[2]][0], pts[t[2]][1])
        assert s > 0
        good.append(t)
    return Surface(pts, good)


def cases(rng):
    for n in range(40):
        big = n % 2
        x, y = (rng.randint(100000000, 3000000000), rng.randint(100000000, 900000000)) if big else (0, 0)
        size = int(5000 * 400 ** rng.random())  # 5 ft to 2,000 ft across
        relief = rng.choice((50, 1500, 20000))
        z = rng.randint(-5000, 5000000)
        base = mesh(rng, x, y, size, size * rng.randint(4, 12) // 8, rng.randint(1, 5), rng.randint(1, 5), z, relief, 0.1 if n % 3 == 0 else 0)
        other = mesh(rng, x + rng.randint(-size // 3, size // 3), y + rng.randint(-size // 3, size // 3), size, size, rng.randint(1, 5),
                     rng.randint(1, 5), z + rng.choice((0, 0, relief, -relief)), relief, 0.1 if n % 5 == 0 else 0)
        ring = None
        if n % 4 == 1:  # a ring with notches
            ring = [(x + rng.randint(0, size), y + rng.randint(0, size)) for _ in range(rng.randint(3, 7))]
            cx, cy = sum(p[0] for p in ring) / len(ring), sum(p[1] for p in ring) / len(ring)
            ring.sort(key=lambda p: math.atan2(p[1] - cy, p[0] - cx))
        yield base, other, ring


def write(pairs):
    for base, other, ring in pairs:
        total = compare(base, other, ring)
        print("PAIR()")
        for name, s in (("BASE", base), ("OTHER", other)):
            for p in s.points:
                print(f"{name}_POINT({p[0]}LL, {p[1]}LL, {p[2]}LL)")
            for t in s.triangles:
                print(f"{name}_FACE({t[0]}, {t[1]}, {t[2]})")
        for p in ring or []:
            print(f"RING({p[0]}LL, {p[1]}LL)")
        area, volume = F(1, 10 ** 6), F(1, 10 ** 9)
        print(f"ANSWER({out(total['common'] * area)}, {out(total['cutArea'] * area)}, {out(total['fillArea'] * area)}, "
              f"{out(total['cut'] * volume)}, {out(total['fill'] * volume)})")


if __name__ == "__main__":
    write(cases(random.Random(1908)))
