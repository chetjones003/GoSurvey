"""Writes HandMathTraverses.inc: the answer key for traverses and their adjustment (issue #1908).

Same rules as HandMathCourses.py: whole tenths of a second and whole thousandths in, 60-digit decimal
arithmetic, no code shared with GoSurvey. HandMathTraverses.ps1 checks it a second way.
Run: python tests/HandMathTraverses.py > tests/HandMathTraverses.inc
"""
import random
from decimal import Decimal as D

from HandMathCourses import PI, atan

R = D(6371000) / D("0.3048")  # mean earth radius in feet
K, K_NET = D("0.14"), D("0.07")
SEC = PI / 648000


def sincos(x):
    x = x % (2 * PI)
    s, c, term, n = D(0), D(0), D(1), 0
    while n < 8 or abs(term) > D(10) ** -55:
        if n % 2 == 0:
            c += term if n % 4 == 0 else -term
        else:
            s += term if n % 4 == 1 else -term
        n += 1
        term = term * x / n
    return s, c


def atan2(y, x):
    if x == 0 and y == 0:
        return D(0)
    if abs(y) > abs(x):
        return (PI / 2 if y > 0 else -PI / 2) - atan2_small(x, y)
    a = atan2_small(y, x)
    return a if x > 0 else a + (PI if y >= 0 else -PI)


def atan2_small(y, x):
    q = y / x
    return atan(q) if q >= 0 else -atan(-q)


def wrap(a):
    while a > PI:
        a -= 2 * PI
    while a <= -PI:
        a += 2 * PI
    return a


def solve(rows, rhs):
    n = len(rhs)
    a = [r[:] + [b] for r, b in zip(rows, rhs)]
    for i in range(n):
        p = max(range(i, n), key=lambda r: abs(a[r][i]))
        a[i], a[p] = a[p], a[i]
        for r in range(n):
            if r != i:
                f = a[r][i] / a[i][i]
                a[r] = [x - f * y for x, y in zip(a[r], a[i])]
    return [a[i][n] / a[i][i] for i in range(n)]


def adjust(observations, x):
    """Least squares by Gauss-Newton; slopes measured by differences, so no derivative formula is shared.
    observations: (function of x, observed, sigma, is_angle)."""
    h = D(10) ** -18
    for _ in range(12):
        n = len(x)
        rows, rhs = [[D(0)] * n for _ in range(n)], [D(0)] * n
        for fn, seen, sigma, is_angle in observations:
            miss = seen - fn(x)
            if is_angle:
                miss = wrap(miss)
            slope = []
            for i in range(n):
                up, down = x[:], x[:]
                up[i] += h
                down[i] -= h
                d = fn(up) - fn(down)
                slope.append((wrap(d) if is_angle else d) / (2 * h))
            w = 1 / (sigma * sigma)
            for i in range(n):
                rhs[i] += w * slope[i] * miss
                for j in range(n):
                    rows[i][j] += w * slope[i] * slope[j]
        step = solve(rows, rhs)
        x = [a + b for a, b in zip(x, step)]
        if max(abs(s) for s in step) < D(10) ** -15:
            break
    total = D(0)
    for fn, seen, sigma, is_angle in observations:
        v = fn(x) - seen
        total += (wrap(v) if is_angle else v) ** 2 / (sigma * sigma)
    return x, total, rows


def out(v):
    return '"' + format(v, ".14f") + '"'


def loops():
    rng = random.Random(1908)
    for number in range(40):
        count = rng.randint(3, 7)
        # Corners of a random loop, then what a crew would read off the instrument, with its errors.
        radius = D(rng.choice([150, 600, 2500]))
        corners = []
        for i in range(count):
            s, c = sincos(2 * PI * (i + D(rng.randint(-20, 20)) / 100) / count)
            r = radius * D(rng.randint(60, 140)) / 100
            corners.append((r * s, r * c, D(rng.randint(-400, 400)) * radius / 5000))
        if number % 2:
            corners.reverse()
        start = (rng.randint(100, 9_000_000), rng.randint(100, 9_000_000), rng.randint(0, 900_000))
        start_az = rng.randint(0, 12_959_999)

        def reading(back, at, to, hi, ht):
            de, dn, dz = (corners[to][i] - corners[at][i] for i in range(3))
            hd = (de * de + dn * dn).sqrt()
            dz += D(ht - hi) / 1000 - (1 - K) * hd * hd / (2 * R)
            ang = (atan2(de, dn) - back) / SEC * 10 + rng.randint(-40, 40)
            zen = atan2(hd, dz) / SEC * 10 + rng.randint(-60, 60)
            sd = (hd * hd + dz * dz).sqrt() * 1000 + rng.randint(-12, 12)
            return [int(ang.to_integral_value()) % 12_960_000, int(zen.to_integral_value()), int(sd.to_integral_value()), hi, ht]

        def reduce(at, back, seen):
            ang, zen, sd, hi, ht = seen
            az = back + ang * SEC / 10
            sz, cz = sincos(zen * SEC / 10)
            hd = D(sd) / 1000 * sz
            dz = D(sd) / 1000 * cz + D(hi - ht) / 1000 + (1 - K) * hd * hd / (2 * R)
            s, c = sincos(az)
            return (at[0] + hd * s, at[1] + hd * c, at[2] + dz), az, hd

        at = tuple(D(v) / 1000 for v in start)
        back = start_az * SEC / 10
        true_back = back
        shots, stations, perimeter, obs = [], [at], D(0), []
        for i in range(count):
            hi, ht = rng.randint(4500, 6000), rng.randint(4000, 7000)
            nxt = (i + 1) % count
            leg = reading(true_back, i, nxt, hi, ht)
            target = rng.choice([j for j in range(count) if j not in (i, nxt)])
            side = reading(true_back, i, target, hi, rng.randint(4000, 7000))
            there, az, hd = reduce(at, back, leg)
            aside, _, _ = reduce(at, back, side)
            shots.append((leg, there, side, aside, hd))
            stations.append(there)
            perimeter += hd
            at, back = there, az + PI
            de, dn = corners[i][0] - corners[nxt][0], corners[i][1] - corners[nxt][1]
            true_back = atan2(de, dn)
        misE, misN = at[0] - stations[0][0], at[1] - stations[0][1]
        mis = (misE * misE + misN * misN).sqrt()

        # Least squares: 5" angles, 0.01 ft + 3 ppm distances, start point and start azimuth held.
        def pos(x, i):
            return (stations[0][0], stations[0][1]) if i % count == 0 else (x[2 * i - 2], x[2 * i - 1])

        for i, shot in enumerate(shots):
            def turned(x, i=i):
                a, b = pos(x, i), pos(x, i + 1)
                fwd = atan2(b[0] - a[0], b[1] - a[1])
                if i == 0:
                    return fwd - start_az * SEC / 10
                p = pos(x, i - 1)
                return fwd - atan2(p[0] - a[0], p[1] - a[1])

            def length(x, i=i):
                a, b = pos(x, i), pos(x, i + 1)
                return ((b[0] - a[0]) ** 2 + (b[1] - a[1]) ** 2).sqrt()

            obs.append((turned, shot[0][0] * SEC / 10, 5 * SEC, True))
            obs.append((length, shot[4], D("0.01") + shot[4] * 3 / 10 ** 6, False))
        x, total, normal = adjust(obs, [v for s in stations[1:count] for v in s[:2]])
        variance = total / 2  # two redundant measurements in any loop held this way
        n = len(x)
        cov = [solve(normal, [D(int(i == j)) for i in range(n)]) for j in (2, 3)]
        ee, en, nn = cov[0][2] * variance, cov[0][3] * variance, cov[1][3] * variance
        root = (((ee - nn) / 2) ** 2 + en * en).sqrt()
        major, minor = ((ee + nn) / 2 + root).sqrt(), ((ee + nn) / 2 - root).sqrt()
        axis = atan2(2 * en, nn - ee) / 2 / SEC / 3600 % 180  # of the third station's long axis, from north
        # (station 2's always lines up with its course: a loop says nothing about its first angle)

        # The same loop adjusted in three dimensions: 5" angles, 0.01 ft distances, 10" zeniths. A zenith is
        # first brought down to the marks; the instrument then reads it (1 - k) d / 2R too large.
        def pos3(v, i):
            return stations[0] if i % count == 0 else tuple(v[3 * i - 3:3 * i])

        def flat(v, i, j):
            a, b = pos3(v, i), pos3(v, j)
            return b[0] - a[0], b[1] - a[1], ((b[0] - a[0]) ** 2 + (b[1] - a[1]) ** 2).sqrt(), b[2] - a[2]

        net = []
        for i, shot in enumerate(shots):
            ang, zen, sd, hi, ht = shot[0]

            def turned3(v, i=i):
                fwd = atan2(*flat(v, i, i + 1)[:2])
                return fwd - (start_az * SEC / 10 if i == 0 else atan2(*flat(v, i, i - 1)[:2]))

            def zenith3(v, i=i):
                _, _, hd, dz = flat(v, i, i + 1)
                return atan2(hd, dz) + (1 - K_NET) * hd / (2 * R)

            _, cz = sincos(zen * SEC / 10)
            net.append((turned3, ang * SEC / 10, 5 * SEC, True))
            net.append((lambda v, i=i: flat(v, i, i + 1)[2], shot[4], D("0.01"), False))
            net.append((zenith3, atan2(shot[4], D(sd) / 1000 * cz + D(hi - ht) / 1000), 10 * SEC, True))
        x3, _, _ = adjust(net, [c for st in stations[1:count] for c in st])

        print("LOOP(%d, %d, %d, %d, %d, %s, %s, %s, %s, %s, %s, %s, %s)" % (
            count, *start, start_az, out(misE), out(misN), out(perimeter), out(perimeter / mis), out(variance.sqrt()),
            out(major), out(minor), out(axis)))
        for i, (leg, there, side, aside, hd) in enumerate(shots):
            adj = pos(x, i + 1)
            print("LEG(%d, %d, %d, %d, %d, %s, %s, %s, %s, %s, %s, %s, %s, %s)" % (
                *leg, *map(out, there), out(hd), *map(out, adj), *map(out, pos3(x3, i + 1))))
            print("SIDE(%d, %d, %d, %d, %d, %s, %s, %s)" % (*side, *map(out, aside)))


if __name__ == "__main__":
    loops()
