"""Writes HandMathGrading.inc: where side slopes run from a feature line meet the ground or their target (issue #1908).

The ground is HandMathSurfaces.py's. At a corner the slope goes out along the line that splits the corner, far enough
that both side faces have the slope asked for. It is followed triangle by triangle in 60-digit decimals to the first
place it meets the ground. HandMathGrading.ps1 checks the answers by other formulas.
Run: python tests/HandMathGrading.py > tests/HandMathGrading.inc
"""
import math
import random
from decimal import Decimal as D

from HandMathSurfaces import Ground, delaunay, dec, out, shots

TINY = D(10) ** -25


def pieces(ground, x, y, ux, uy):
    """(from, to, ground at each) for every triangle the ray crosses, in order."""
    found = []
    for t, plane in zip(ground.triangles, ground.planes):
        q = [ground.points[i] for i in t]
        low, high = D(0), D(10) ** 12
        for k in range(3):
            a, b = q[k], q[(k + 1) % 3]
            ex, ey = b[0] - a[0], b[1] - a[1]
            start, rate = ex * (y - a[1]) - ey * (x - a[0]), ex * uy - ey * ux
            if abs(rate) < TINY:
                high = high if start >= -TINY else D(-1)
            elif rate > 0:
                low = max(low, -start / rate)
            else:
                high = min(high, -start / rate)
        if high > low:
            z = lambda s: dec(plane[0]) * (x + s * ux) + dec(plane[1]) * (y + s * uy) + dec(plane[2])
            found.append((low, high, z(low), z(high)))
    return sorted(found)


def meet(ground, x, y, z, ux, uy, cut, fill):
    """How far out a slope from (x, y, z) first meets the ground, its elevation there, and whether it is in cut."""
    run = pieces(ground, x, y, ux, uy)
    if not run or run[0][0] > TINY:
        return None
    above = z - run[0][2]
    rate = 1 / cut if above < 0 else -1 / fill
    away = -1 if above < 0 else 1
    reached = D(0)
    for a, b, za, zb in run:
        if a > reached + D(10) ** -15:
            return None
        f0, f1 = away * (z + rate * a - za), away * (z + rate * b - zb)
        if f1 <= 0:
            s = a + (b - a) * f0 / (f0 - f1)
            return s, z + rate * s, above < 0
        reached = max(reached, b)
    return None


def main():
    rng = random.Random(1910)
    made = 0
    while made < 160:
        pts, _ = shots(rng, made // 4)
        ground = Ground(pts, delaunay(pts))
        xs, ys, zs = zip(*pts)
        size = max(max(xs) - min(xs), max(ys) - min(ys))
        print("GROUND()")
        for p in pts:
            print(f"SHOT({p[0]}LL, {p[1]}LL, {p[2]}LL)")
        tries = 0
        while tries < 4:
            closed = made % 3 > 0
            line = []
            while len(line) < (4 if closed else 2):
                line = [(rng.randint(min(xs), max(xs)), rng.randint(min(ys), max(ys))) for _ in range(rng.randint(5, 9))]
                line = [p for p in line if ground.height(*p)[0] is not None]
            cx, cy = sum(p[0] for p in line) / len(line), sum(p[1] for p in line) / len(line)
            line.sort(key=(lambda p: math.atan2(p[1] - cy, p[0] - cx)) if closed else (lambda p: p[0]))
            if rng.random() < 0.5:
                line.reverse()
            n = len(line)
            sides = [(line[i], line[(i + 1) % n]) for i in range(n if closed else n - 1)]
            unit = []
            for a, b in sides:
                ex, ey = D(b[0] - a[0]), D(b[1] - a[1])
                h = (ex * ex + ey * ey).sqrt()
                unit.append((-ey / h, ex / h) if h else (D(0), D(0)))
            corner = lambda i: [unit[k % n] for k in ((i - 1, i) if closed else (([i - 1] if i else []) + ([i] if i < n - 1 else [])))]
            # A line that turns nearly right back on itself has no face to speak of at the turn.
            if any(len(c) == 2 and c[0][0] * c[1][0] + c[0][1] * c[1][1] < D("-0.9") for c in map(corner, range(n))):
                continue
            tries += 1
            made += 1
            target = "SSSSDAR"[made % 7]
            level = sum(ground.height(*p)[0] for p in line) / n
            tall = max(size // 30, 1)
            corners = [p + (int(ground.height(*p)[0] if target != "A" else level) + rng.choice((1, -1)) * rng.randint(tall // 20, tall),) for p in line]
            cut, fill = rng.choice(((2000, 3000), (1000, 4000), (rng.randint(250, 6000), rng.randint(250, 6000))))
            left = rng.random() < 0.5
            value = {"S": 0, "D": rng.randint(1000, size), "A": int(level), "R": rng.choice((-1, 1)) * rng.randint(100, tall)}[target]
            percent = rng.randint(-40000, 40000) if target == "D" else 0
            print(f"BASELINE({int(closed)}, {int(left)}, {cut}, {fill}, '{target}', {value}LL, {percent})")
            for p in corners:
                print(f"CORNER({p[0]}LL, {p[1]}LL, {p[2]}LL)")
            area = sum(a[0] * b[1] - b[0] * a[1] for a, b in sides)
            sign = (-1 if area > 0 else 1) if closed else 1 if left else -1
            for i, (x, y, z) in enumerate(corners):
                c = corner(i)
                mx, my = sum(u[0] for u in c) / len(c), sum(u[1] for u in c) / len(c)
                cosine = (mx * mx + my * my).sqrt()  # of half the turn: the two are one foot long
                ux, uy, reach = sign * mx / cosine, sign * my / cosine, 1 / cosine
                x, y = D(x), D(y)
                if target == "S":
                    got = meet(ground, x, y, D(z), ux, uy, D(cut) / 1000 * reach, D(fill) / 1000 * reach)
                elif target == "D":
                    got = value * reach, z + D(value) * percent / 100000, percent > 0
                else:
                    rise = value - z if target == "A" else value
                    got = abs(rise) * reach * (cut if rise > 0 else fill) / 1000, D(z + rise), rise > 0
                if got is None:
                    print("MISSES()")
                else:
                    s, up, digs = got
                    print(f"MEETS({out((x + s * ux) / 1000)}, {out((y + s * uy) / 1000)}, {out(up / 1000)}, {int(digs)})")


if __name__ == "__main__":
    main()
