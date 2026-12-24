"""Writes HandMathSurfaces.inc: the answer key for ground surfaces made from shots (issue #1908).

Coordinates are thousandths, elevations too. The triangles come from the definition, in whole numbers: a triangle belongs
to the surface when no other shot lies inside the circle through its three corners. A breakline is forced in by swapping
sides. Elevations, crossings, areas and contour ends are exact fractions; only square roots and angles are rounded, at 60
digits. HandMathSurfaces.ps1 checks the answers by other formulas.
Run: python tests/HandMathSurfaces.py > tests/HandMathSurfaces.inc
     python tests/HandMathSurfaces.py pads > tests/HandMathPads.inc
"""
import itertools
import math
import random
import sys
from decimal import Decimal as D
from fractions import Fraction as F

from HandMathCourses import PI
from HandMathTraverses import atan2, sincos
from HandMathVolumes import Surface, compare, inside

MIL = F(1, 1000)


def dec(v):
    return D(v.numerator) / D(v.denominator)


def out(v, places=14):
    return format((dec(v) if isinstance(v, F) else D(v)).quantize(D(10) ** -places), "f")


def root(v):
    return dec(F(v)).sqrt()


def side(a, b, c):
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])


def in_circle(a, b, c, d):  # a, b, c counter-clockwise
    rows = [(p[0] - d[0], p[1] - d[1]) for p in (a, b, c)]
    (ax, ay), (bx, by), (cx, cy) = rows
    q = [x * x + y * y for x, y in rows]
    return ax * (by * q[2] - q[1] * cy) - ay * (bx * q[2] - q[1] * cx) + q[0] * (bx * cy - by * cx)


def delaunay(pts):
    faces = []
    for t in itertools.combinations(range(len(pts)), 3):
        a, b, c = (pts[i] for i in t)
        s = side(a, b, c)
        if s == 0:
            continue
        if s < 0:
            t, b, c = (t[0], t[2], t[1]), c, b
        others = [in_circle(a, b, c, p) for i, p in enumerate(pts) if i not in t]
        assert 0 not in others, "four shots on one circle"
        if max(others, default=-1) < 0:
            faces.append(t)
    return faces


def crosses(p, q, r, s):
    return side(p, q, r) * side(p, q, s) < 0 and side(r, s, p) * side(r, s, q) < 0


def force(pts, faces, line):
    """Swap sides until the breakline is one, then swap every other side that a nearer shot would replace."""
    faces = [tuple(t) for t in faces]

    def sides():
        at = {}
        for t in faces:
            for k in range(3):
                at[t[k], t[(k + 1) % 3]] = t[(k + 2) % 3]
        return at

    def swap(a, b, c, d):  # triangles a b c and b a d become c d b and d c a
        for old in ({a, b, c}, {a, b, d}):
            faces.remove(next(t for t in faces if set(t) == old))
        faces.extend([(c, d, b), (d, c, a)])

    def pick(want):
        at = sides()
        for (a, b), c in at.items():
            d = at.get((b, a))
            if d is None or a > b or side(pts[c], pts[d], pts[b]) <= 0 or side(pts[d], pts[c], pts[a]) <= 0:
                continue
            if want(a, b, c, d):
                return a, b, c, d
        return None

    rng = random.Random(5)
    for _ in range(1000):
        at = sides()
        if (line[0], line[1]) in at or (line[1], line[0]) in at:
            break
        options = []
        pick(lambda a, b, c, d: crosses(pts[line[0]], pts[line[1]], pts[a], pts[b]) and options.append((a, b, c, d)))
        swap(*rng.choice(options))
    else:
        raise AssertionError("breakline not reached")
    while True:
        got = pick(lambda a, b, c, d: {a, b} != set(line) and in_circle(pts[a], pts[b], pts[c], pts[d]) > 0)
        if got is None:
            return faces
        swap(*got)


class Ground(Surface):
    def height(self, x, y):
        """Every face over the spot: the elevation, and the faces it is on."""
        found = [i for i, t in enumerate(self.triangles)
                 if all(side(self.points[t[k]], self.points[t[(k + 1) % 3]], (x, y)) >= 0 for k in range(3))]
        if not found:
            return None, []
        heights = {self.planes[i][0] * x + self.planes[i][1] * y + self.planes[i][2] for i in found}
        assert len(heights) == 1
        return heights.pop(), found


def grade(plane):
    return 100 * root(plane[0] ** 2 + plane[1] ** 2)


def degrees(y, x):
    return atan2(D(y) if isinstance(y, D) else dec(F(y)), D(x) if isinstance(x, D) else dec(F(x))) * 180 / PI


def shots(rng, n):
    big = (0, 0) if n % 3 == 0 else (2100000000, 700000000) if n % 3 == 1 else (3200000000, 13400000000)
    size = int(20000 * 100 ** rng.random())  # 20 ft to 2,000 ft across
    interval = rng.choice((100, 200, 500, 1000, 2000, 5000))
    z0 = rng.randint(-20, 5000) * interval
    pts = []
    while len(pts) < rng.randint(9, 16):
        x, y = big[0] + rng.randint(0, size), big[1] + rng.randint(0, size)
        if all((x - p[0]) ** 2 + (y - p[1]) ** 2 > (size // 12) ** 2 for p in pts):
            # A third of the surfaces have ground shot at whole contour levels, so pads and corners sit on contours.
            z = z0 + (rng.randint(0, 6) * interval if n % 3 == 0 or n % 7 == 1 else rng.randint(0, 9 * interval))
            pts.append((x, y, z))
    return pts, interval


def contours(ground, interval):
    levels = {}
    for t in ground.triangles:
        p = sorted((ground.points[i] for i in t), key=lambda q: q[2])
        for k in range(p[0][2] // interval + 1, p[2][2] // interval + 1):  # above the low corner, up to the high one
            level = k * interval

            def at(a, b):
                s = F(level - a[2], b[2] - a[2])
                return a[0] + s * (b[0] - a[0]), a[1] + s * (b[1] - a[1])
            u, v = at(p[0], p[2]), at(p[0], p[1]) if level <= p[1][2] else at(p[1], p[2])
            length = root((u[0] - v[0]) ** 2 + (u[1] - v[1]) ** 2)
            total = levels.setdefault(level, [D(0), D(0), D(0)])
            total[0] += length
            for axis in (0, 1):
                total[axis + 1] += length * dec((u[axis] + v[axis]) / 2 - ground.points[0][axis])
    return levels


def along(ground, a, b):
    """Every place the line a-b crosses a side, as (fraction, elevation)."""
    marks = {F(0), F(1)}
    for i, j in ground.edges():
        p, q = ground.points[i], ground.points[j]
        s0, s1 = side(p, q, a), side(p, q, b)
        t0, t1 = side(a, b, p), side(a, b, q)
        if s0 != s1 and t0 != t1 and s0 * s1 <= 0 and t0 * t1 <= 0:
            marks.add(F(s0, s0 - s1))
    found = []
    for s in sorted(marks):
        z, _ = ground.height(a[0] + s * (b[0] - a[0]), a[1] + s * (b[1] - a[1]))
        if z is not None:
            found.append((s, z))
    return found


def sight(ground, a, ha, b, hb):
    """Where ground first rises above the line of sight, or None: False when part of the line is off the surface."""
    marks = along(ground, a, b)
    if not marks or marks[0][0] != 0 or marks[-1][0] != 1:
        return False
    eye, target = marks[0][1] + ha, marks[-1][1] + hb
    last = None
    for s, z in marks:
        over = z - (eye + s * (target - eye))
        if last is not None:
            middle = (s + last[0]) / 2
            if ground.height(a[0] + middle * (b[0] - a[0]), a[1] + middle * (b[1] - a[1]))[0] is None:
                return False
            if over > 0 and last[1] <= 0:
                return last[0] + (s - last[0]) * last[1] / (last[1] - over)
        last = (s, over)
    return None


def curve_profile(rng, ground):
    """A tangent, a curve and a tangent across the surface: every side crossed, as (station, elevation)."""
    xs, ys = [p[0] for p in ground.points], [p[1] for p in ground.points]
    size = max(max(xs) - min(xs), max(ys) - min(ys))
    x0, y0 = rng.randint(min(xs), max(xs)), rng.randint(min(ys), max(ys))
    az, delta = rng.randint(0, 3599999), rng.randint(50000, 2900000)  # ten-thousandths of a degree
    r, t0, t1 = rng.randint(size // 10, size // 2), rng.randint(size // 20, size // 2), rng.randint(size // 20, size // 2)
    right = rng.random() < 0.5
    rad = PI / 1800000
    s, c = sincos(az * rad)
    pc = (x0 + t0 * s, y0 + t0 * c)
    turn = 1 if right else -1
    centre = (pc[0] + turn * r * c, pc[1] - turn * r * s)
    end = az * rad + turn * delta * rad
    s1, c1 = sincos(end)
    pt = (centre[0] - turn * r * c1, centre[1] + turn * r * s1)
    arc = r * delta * rad
    marks = []

    def add(p, station):
        found = []
        for t, plane in zip(ground.triangles, ground.planes):
            q = [ground.points[i] for i in t]
            low = min(((q[(k + 1) % 3][0] - q[k][0]) * (p[1] - q[k][1]) - (q[(k + 1) % 3][1] - q[k][1]) * (p[0] - q[k][0])
                       for k in range(3)))
            if low > -D(10) ** -30:
                found.append(dec(plane[0]) * p[0] + dec(plane[1]) * p[1] + dec(plane[2]))
        if found:
            marks.append((station, found[0]))
    for i, j in ground.edges():
        p, q = ground.points[i], ground.points[j]
        ex, ey = D(q[0] - p[0]), D(q[1] - p[1])
        for start, ds, dc, length, at in (((D(x0), D(y0)), s, c, D(t0), D(0)), (pt, s1, c1, D(t1), t0 + arc)):
            bottom = ds * ey - dc * ex
            if abs(bottom) < D(10) ** -20:
                continue
            u = ((p[0] - start[0]) * ey - (p[1] - start[1]) * ex) / bottom
            v = ((p[0] - start[0]) * dc - (p[1] - start[1]) * ds) / bottom
            if 0 <= u <= length and 0 <= v <= 1:
                add((start[0] + u * ds, start[1] + u * dc), at + u)
        fx, fy = p[0] - centre[0], p[1] - centre[1]
        qa, qb, qc = ex * ex + ey * ey, fx * ex + fy * ey, fx * fx + fy * fy - D(r) * r
        under = qb * qb - qa * qc
        if under <= 0:
            continue
        for sign in (1, -1):
            v = (-qb + sign * under.sqrt()) / qa
            x, y = fx + v * ex, fy + v * ey
            angle = turn * (atan2(x, y) - atan2(pc[0] - centre[0], pc[1] - centre[1]))
            while angle < 0:
                angle += 2 * PI
            while angle >= 2 * PI:
                angle -= 2 * PI
            if 0 <= v <= 1 and angle <= delta * rad:
                add((centre[0] + x, centre[1] + y), t0 + r * angle)
    for p, station in (((D(x0), D(y0)), D(0)), (pc, D(t0)), (pt, t0 + arc), ((pt[0] + t1 * s1, pt[1] + t1 * c1), t0 + arc + t1)):
        add(p, station)
    marks.sort()
    print(f"ROUTE({x0}LL, {y0}LL, {az}, {t0}LL, {r}LL, {delta}, {int(right)}, {t1}LL)")
    for station, z in marks:
        print(f"MARK({out(station / 1000)}, {out(z / 1000)})")


def write(rng, n):
    pts, interval = shots(rng, n)
    faces, line = delaunay(pts), None
    if n % 2:
        sides = {frozenset((t[k], t[(k + 1) % 3])) for t in faces for k in range(3)}
        chords = [c for c in itertools.combinations(range(len(pts)), 2) if frozenset(c) not in sides]
        chords = [c for c in chords if all(side(pts[c[0]], pts[c[1]], pts[k]) for k in range(len(pts)) if k not in c)]
        line = rng.choice(chords)
        faces = force(pts, faces, line)
    ground = Ground(pts, faces)
    print(f"SURFACE({interval})")
    for p in pts:
        print(f"SHOT({p[0]}LL, {p[1]}LL, {p[2]}LL)")
    if line:
        print(f"BREAKLINE({line[0]}, {line[1]})")
    plan = [F(side(*(pts[i] for i in t)), 2) * MIL ** 2 for t in faces]
    steep = [grade(p) for p in ground.planes]
    angle = [degrees(g / 100, D(1)) for g in steep]
    area = sum(plan)
    zs = [p[2] for p in pts]
    print(f"TOTALS({len(faces)}, {out(area)}, {out(sum(dec(a) * (1 + (g / 100) ** 2).sqrt() for a, g in zip(plan, steep)))}, "
          f"{out(min(zs) * MIL)}, {out(max(zs) * MIL)}, {out(min(plan))}, {out(max(plan))})")
    print(f"GRADES({out(min(steep))}, {out(max(steep))}, {out(sum(dec(a) * g for a, g in zip(plan, steep)) / dec(area))}, "
          f"{out(min(angle))}, {out(max(angle))}, {out(sum(dec(a) * g for a, g in zip(plan, angle)) / dec(area))})")
    for level, (length, mx, my) in sorted(contours(ground, interval).items()):
        print(f"LEVEL({level}LL, {out(length / 1000)}, {out(mx / 10 ** 6)}, {out(my / 10 ** 6)})")
    x0, x1, y0, y1 = (f(p[a] for p in pts) for a in (0, 1) for f in (min, max))
    spots = [(rng.randint(x0, x1), rng.randint(y0, y1)) for _ in range(12)]
    spots += [pts[0][:2], pts[-1][:2]]
    for x, y in spots:
        z, on = ground.height(x, y)
        if z is None:
            print(f"OFF({x}LL, {y}LL)")
        elif len(on) > 1:
            print(f"SPOT({x}LL, {y}LL, {out(z * MIL)}, -1, -1, -1)")
        else:
            sx, sy, _ = ground.planes[on[0]]
            face = degrees(-sx, -sy) % 360 if sx or sy else D(-1)
            face += 360 if (sx or sy) and face < 0 else 0
            print(f"SPOT({x}LL, {y}LL, {out(z * MIL)}, {out(steep[on[0]])}, {out(angle[on[0]])}, {out(face)})")
    for _ in range(4):
        a, b = ((rng.randint(x0, x1), rng.randint(y0, y1)) for _ in range(2))
        marks = along(ground, a, b)
        if len(marks) < 3 or a == b:
            continue
        run = root((b[0] - a[0]) ** 2 + (b[1] - a[1]) ** 2) / 1000
        print(f"LINE({a[0]}LL, {a[1]}LL, {b[0]}LL, {b[1]}LL)")
        for s, z in marks:
            print(f"MARK({out(dec(s) * run)}, {out(z * MIL)})")
        ha, hb = rng.randint(0, 6000), rng.randint(0, 6000)
        s = sight(ground, a, ha, b, hb)
        if s is not False:
            at = "0, 0, 0" if s is None else f"1, {out((a[0] + s * (b[0] - a[0])) * MIL)}, {out((a[1] + s * (b[1] - a[1])) * MIL)}"
            print(f"SIGHT({a[0]}LL, {a[1]}LL, {ha}, {b[0]}LL, {b[1]}LL, {hb}, {at})")
    for _ in range(2):
        curve_profile(rng, ground)


def pads(rng):
    for n in range(24):
        pts, interval = shots(rng, n)
        ground = Ground(pts, delaunay(pts))
        xs, ys, zs = zip(*pts)
        ring = []
        while len(ring) < 3:
            ring = [(rng.randint(min(xs), max(xs)), rng.randint(min(ys), max(ys))) for _ in range(rng.randint(3, 7))]
            if n % 4:  # otherwise the pad may hang off the surface
                ring = [p for p in ring if ground.height(*p)[0] is not None]
        cx, cy = sum(p[0] for p in ring) / len(ring), sum(p[1] for p in ring) / len(ring)
        ring.sort(key=lambda p: math.atan2(p[1] - cy, p[0] - cx))
        z = rng.choice(zs) if n % 3 == 0 else rng.randint(min(zs), max(zs))
        far = 10 * (max(xs) - min(xs) + max(ys) - min(ys))
        x, y = min(xs), min(ys)
        pad = Surface([(x - far, y - far, z), (x + far, y - far, z), (x + far, y + far, z), (x - far, y + far, z)],
                      [(0, 1, 2), (0, 2, 3)])
        yield ground, pad, ring


def main():
    rng = random.Random(1908)
    if sys.argv[1:] == ["pads"]:
        from HandMathVolumes import write as write_volumes
        write_volumes(pads(rng))
        return
    for n in range(36):
        write(rng, n)


if __name__ == "__main__":
    main()
