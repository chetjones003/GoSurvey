"""Writes HandMathSections.inc: cross sections of ground made from shots, along straight and curved roads (issue #1908).

The ground is HandMathSurfaces.py's: triangles from the definition, elevations in exact fractions. Each section line is
worked in 60-digit decimals. HandMathSections.ps1 checks the answers by other formulas.
Run: python tests/HandMathSections.py > tests/HandMathSections.inc
"""
import random
from decimal import Decimal as D

from HandMathCourses import PI
from HandMathSurfaces import Ground, delaunay, dec, out, shots
from HandMathTraverses import sincos

TINY = D(10) ** -25


def height(ground, x, y):
    for t, plane in zip(ground.triangles, ground.planes):
        q = [ground.points[i] for i in t]
        if all((q[(k + 1) % 3][0] - q[k][0]) * (y - q[k][1]) - (q[(k + 1) % 3][1] - q[k][1]) * (x - q[k][0]) > -TINY
               for k in range(3)):
            return dec(plane[0]) * x + dec(plane[1]) * y + dec(plane[2])
    return None


def section(ground, x, y, s, c, left, right):
    """Offset, elevation and whether the ground goes on to the next, for each break of a line square to bearing (s, c)."""
    ux, uy = c, -s
    marks = [-D(left), D(0), D(right)]
    for i, j in ground.edges():
        p, q = ground.points[i], ground.points[j]
        ex, ey = q[0] - p[0], q[1] - p[1]
        bottom = ux * ey - uy * ex
        if abs(bottom) < TINY:
            continue
        t = ((p[0] - x) * ey - (p[1] - y) * ex) / bottom
        v = ((p[0] - x) * uy - (p[1] - y) * ux) / bottom
        if -left <= t <= right and -TINY < v < 1 + TINY:
            marks.append(t)
    marks.sort()
    marks = [t for k, t in enumerate(marks) if not k or t - marks[k - 1] > TINY]
    at = lambda t: height(ground, x + t * ux, y + t * uy)
    found = [(t, at(t)) for t in marks]
    found = [(t, z) for t, z in found if z is not None]
    return [(t, z, k + 1 < len(found) and at((t + found[k + 1][0]) / 2) is not None) for k, (t, z) in enumerate(found)]


def main():
    rng = random.Random(1909)
    for n in range(30):
        pts, _ = shots(rng, n)
        if n % 5 == 0:  # shots in rows, so that section lines run along the sides of triangles and through the shots
            pts = [(pts[0][0] + 25000 * i + 3000 * j, pts[0][1] + 25000 * j, rng.randint(0, 40) * 500) for i in range(5) for j in range(4)]
        ground = Ground(pts, delaunay(pts))
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        size = max(max(xs) - min(xs), max(ys) - min(ys))
        print("GROUND()")
        for p in pts:
            print(f"SHOT({p[0]}LL, {p[1]}LL, {p[2]}LL)")
        for bend in (False, True):
            x0, y0, az = rng.randint(min(xs), max(xs)), rng.randint(min(ys), max(ys)), rng.randint(0, 3599999)
            if n % 5 == 0 and not bend:
                x0, y0, az = pts[0][0], pts[0][1], 0 if n % 2 else 900000
            t0, r, delta = rng.randint(size // 4, size), rng.randint(size // 4, size), rng.randint(100000, 1500000)
            right = rng.random() < 0.5
            if n % 5 == 0 and not bend:
                t0 = 100000
            whole = D(t0) + (D(r) * delta * PI / 1800000 if bend else 0)
            step = max(1, int(whole / 1000) // rng.randint(4, 9)) * 1000
            if n % 4 == 1 and step > 1000:
                step -= 750
            if n % 5 == 0 and not bend:
                step = 25000
            left, over = rng.randint(size // 20, size), rng.randint(0, 1) * rng.randint(size // 20, size)
            count = int(whole / step)
            print(f"ROAD({x0}LL, {y0}LL, {az}, {t0}LL, {r if bend else 0}LL, {delta}, {int(right)}, {step}LL, {count * step}LL, "
                  f"{left}LL, {over}LL)")
            turn = 1 if right else -1
            s0, c0 = sincos(az * PI / 1800000)
            for k in range(count + 1):
                go = D(k * step)
                x, y, s, c = x0 + min(go, D(t0)) * s0, y0 + min(go, D(t0)) * c0, s0, c0
                if go > t0:
                    cx, cy = x + turn * r * c0, y - turn * r * s0
                    s, c = sincos(az * PI / 1800000 + turn * (go - t0) / r)
                    x, y = cx - turn * r * c, cy + turn * r * s
                ft = k * step
                name = f"{ft // 100000}+{ft % 100000 // 1000:02d}" + (f".{ft % 1000 // 10:02d}" if ft % 1000 else "")
                print(f'LINE("{name}", {out(x / 1000)}, {out(y / 1000)}, {out(c)}, {out(-s)})')
                for t, z, goes_on in section(ground, x, y, s, c, left, over):
                    print(f"POINT({out(t / 1000)}, {out(z / 1000)}, {int(goes_on)})")


if __name__ == "__main__":
    main()
