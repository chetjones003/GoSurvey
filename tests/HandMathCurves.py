"""Writes HandMathCurves.inc: the answer key for curves, spirals, alignments and vertical curves (issue #1908).

Every line, arc and spiral is one power series for "a direction whose curvature changes evenly", worked out in
60-digit decimal arithmetic, so it shares no code and no formula with GoSurvey. HandMathCurves.ps1 checks it by
other methods. Run: python tests/HandMathCurves.py > tests/HandMathCurves.inc
"""
import math
import random
from decimal import Decimal as D

from HandMathCourses import PI
from HandMathTraverses import atan2, sincos

TENTH = PI / 6480000  # a tenth of a second of arc, in radians
LINE, ARC, SPIRAL = 0, 1, 2


def out(v):
    return format(v.quantize(D("1e-18")), "f")


def walk(k0, k1, length, s):
    """Displacement (off to the right, ahead) and turn after s along a path whose curvature runs k0 to k1."""
    rate = (k1 - k0) / length
    parts = 1 + int(s * max(abs(k0), abs(k1)))  # at most about one radian of turn per series
    x, y, turn, h = D(0), D(0), D(0), s / parts
    for i in range(parts):
        k = k0 + rate * (h * i)
        st, ct = sincos(turn)
        # w = exp(i turn) solves w' = i (k + rate s) w; its series is integrated term by term.
        c0, s0, c1, s1 = ct, st, D(0), D(0)
        px, py, power, n = D(0), D(0), h, 0
        while True:
            px, py = px + s0 * power / (n + 1), py + c0 * power / (n + 1)
            c2 = -(k * s0 + rate * s1) / (n + 1)
            s2 = (k * c0 + rate * c1) / (n + 1)
            c1, s1, c0, s0 = c0, s0, c2, s2
            power, n = power * h, n + 1
            if n > 4 and (abs(c0) + abs(s0) + abs(c1) + abs(s1)) * power < D(10) ** -45:
                break
        x, y, turn = x + px, y + py, turn + k * h + rate * h * h / 2
    return x, y, turn


def curvature(r, right):
    return (D(0) if r == 0 else 1000 / D(r)) * (1 if right else -1)


class Path:
    def __init__(self, e, n, az, entities):  # thousandths, tenths of a second, (kind, length, r0, r1, right)
        self.e, self.n, self.az, self.entities = e, n, az, entities
        self.nodes = [(D(e) / 1000, D(n) / 1000, D(az) * TENTH)]
        for i, item in enumerate(entities):
            self.nodes.append(self.inside(i, D(item[1]) / 1000))
        self.length = sum(item[1] for item in entities)

    def inside(self, i, s):
        kind, length, r0, r1, right = self.entities[i]
        x, y, az = self.nodes[i]
        dx, dy, turn = walk(curvature(r0, right), curvature(r1, right), D(length) / 1000, s)
        sn, cs = sincos(az)
        return x + dx * cs + dy * sn, y - dx * sn + dy * cs, az + turn

    def at(self, mils):
        for i, item in enumerate(self.entities):
            if mils <= item[1]:
                return self.inside(i, D(mils) / 1000)
            mils -= item[1]


def degrees(az):
    d = az * 180 / PI
    return d - 360 * (d / 360).to_integral_value(rounding="ROUND_FLOOR")


def coarse(path):  # doubles, only to be sure no other part of the path is nearer than the intended foot
    pts = []
    for i, item in enumerate(path.entities):
        x, y, az = (float(v) for v in path.nodes[i])
        k0, k1 = (float(curvature(r, item[4])) for r in item[2:4])
        n, h = 400, item[1] / 400000
        for j in range(n):
            k = k0 + (k1 - k0) * (j + 0.5) / n
            mid = az + k * h / 2
            x, y, az = x + h * math.sin(mid), y + h * math.cos(mid), az + k * h
            pts.append((x, y))
    return pts


def entity(rng, kind, previous):
    right = rng.random() < 0.5
    r = int(80000 * 125 ** rng.random())
    if kind == LINE:
        return (LINE, rng.randint(300, 900000), 0, 0, True)
    if kind == ARC:
        return (ARC, int(r * rng.uniform(0.002, 2.6)), r, r, right)
    r0 = previous[3] if previous and previous[0] != LINE and rng.random() < 0.8 else 0
    if r0:
        right = previous[4]
    r1 = 0 if r0 and rng.random() < 0.6 else r
    tight = min(v for v in (r0, r1) if v)
    return (SPIRAL, int(tight * rng.uniform(0.05, 1.9)), r0, r1, right)


def paths(rng):
    made = []
    for e, n, az, items in (
        # tangent, 600 ft spiral, 300 ft radius, 600 ft spiral, tangent: the shape a designer types
        (2345678901, 654321098, 1620000, [(0, 500000, 0, 0, True), (2, 600000, 0, 300000, True), (1, 250000, 300000, 300000, True), (2, 600000, 300000, 0, True), (0, 400000, 0, 0, True)]),
        (5000000, 5000000, 0, [(2, 1000000, 0, 400000, False), (1, 100000, 400000, 400000, False)]),
        (5000000, 5000000, 9720000, [(0, 125, 0, 0, True), (1, 450, 15000, 15000, False), (0, 333, 0, 0, True)]),  # under a foot
        (1000000, 2000000, 3240000, [(0, 1, 0, 0, True), (2, 750, 0, 12000, True), (1, 12, 12000, 12000, True)]),
        (3403776, 5000000, 6480000, [(0, 403000, 0, 0, True)]),
        (3403776, 5000000, 0, [(1, 5000000, 100000000, 100000000, True), (0, 403000, 0, 0, True)]),
        (600000000, 200000000, 1234567, [(1, 314159, 60000, 60000, True)]),  # 300 degrees
        (5000000, 5000000, 2000000, [(0, 100000, 0, 0, True), (2, 1500000, 0, 50000, True)]),  # winds 2.4 times round
    ):
        made.append(Path(e, n, az, items))
    while len(made) < 60:
        items, previous = [], None
        for _ in range(rng.randint(2, 6)):
            previous = entity(rng, rng.choice((LINE, ARC, ARC, SPIRAL, SPIRAL)), previous)
            items.append(previous)
        big = rng.random() < 0.5
        made.append(Path(rng.randint(1000000, 3000000000 if big else 20000000),
                         rng.randint(1000000, 900000000 if big else 20000000), rng.randrange(12960000), items))
    return made


def write_paths(rng, made):
    skipped = 0
    for path in made:
        print(f"PATH({path.e}LL, {path.n}LL, {path.az})")
        for kind, length, r0, r1, right in path.entities:
            print(f"PIECE({kind}, {length}, {r0}, {r1}, {str(right).lower()})")
        for x, y, az in path.nodes[1:]:
            print(f"NODE({out(x)}, {out(y)}, {out(degrees(az))})")
        shape, start = coarse(path), 0
        for i, item in enumerate(path.entities):
            for _ in range(3):
                s = rng.randint(1, max(1, item[1] - 1))
                x, y, az = path.inside(i, D(s) / 1000)
                tight = min([v for v in item[2:4] if v] or [1000000])
                off = rng.randint(-min(300000, tight * 7 // 10), min(300000, tight * 7 // 10))
                sn, cs = sincos(az)
                ox, oy = x + D(off) / 1000 * cs, y - D(off) / 1000 * sn
                near = min(math.hypot(px - float(ox), py - float(oy)) for px, py in shape)
                unique = near > abs(off) / 1000 - 0.001 * max(1, path.length / 1e6)
                skipped += not unique
                print(f"AT({start + s}, {out(x)}, {out(y)}, {out(degrees(az))}, {off}, {out(ox)}, {out(oy)}, {str(unique).lower()})")
            if item[0] == SPIRAL and (item[2] == 0) != (item[3] == 0) and item[1] < 6 * max(item[2:4]):  # past half a turn: no SPI
                r = D(item[2] or item[3]) / 1000
                length = D(item[1]) / 1000
                x, y, theta = walk(D(0), 1 / r, length, length)
                sn, cs = sincos(theta)
                sx, sy, saz = path.nodes[i] if item[2] == 0 else path.nodes[i + 1]
                long = x and y - x * cs / sn
                a, b = sincos(saz)
                sign = 1 if item[2] == 0 else -1
                print(f"SPIRALDATA({i}, {out(theta * 180 / PI)}, {out((r * length).sqrt())}, {out(y)}, {out(x)}, "
                      f"{out(x - r * (1 - cs))}, {out(y - r * sn)}, {out(long)}, {out(x / sn)}, "
                      f"{out(sx + sign * long * a)}, {out(sy + sign * long * b)})")
            start += item[1]
    return skipped


def write_curves(rng):
    rows = [(100000, 324000 * 10), (300000, 36000), (5729578, 36000), (15000, 900000 * 10), (1000000, 6 * 600), (80000, 6479000)]
    while len(rows) < 80:
        rows.append((int(15000 * 6000 ** rng.random()), int(60 * 100000 ** rng.random()) + rng.randint(0, 200000)))
    for radius, delta in rows:  # thousandths; tenths of a second
        r, turn = D(radius) / 1000, D(delta) * TENTH
        e, n, az, right = rng.randint(1000000, 900000000), rng.randint(1000000, 900000000), rng.randrange(12960000), rng.random() < 0.5
        sh, ch = sincos(turn / 2)
        sign = 1 if right else -1
        sa, ca = sincos(D(az) * TENTH)
        pc = (D(e) / 1000, D(n) / 1000)
        centre = (pc[0] + sign * r * ca, pc[1] - sign * r * sa)

        def swing(angle):  # the start's radius line turned about the centre
            s, c = sincos(angle)
            dx, dy = pc[0] - centre[0], pc[1] - centre[1]
            return centre[0] + dx * c + sign * dy * s, centre[1] - sign * dx * s + dy * c
        pt, mid = swing(turn), swing(turn / 2)
        t = r * sh / ch if turn < PI else D(0)
        ext = r * (1 - ch) / ch if turn < PI else D(0)
        dc = 2 * atan2(D(50), (r * r - 2500).sqrt()) * 180 / PI if r > 50 else D(0)
        pi = (pc[0] + t * sa, pc[1] + t * ca)
        print(f"CURVE({e}LL, {n}LL, {az}, {radius}, {delta}, {str(right).lower()}, {out(r * turn)}, {out(t)}, {out(2 * r * sh)}, "
              f"{out(ext)}, {out(r * (1 - ch))}, {out(18000 / (PI * r))}, {out(dc)}, {out(pi[0])}, {out(pi[1])}, "
              f"{out(mid[0])}, {out(mid[1])}, {out(pt[0])}, {out(pt[1])}, {out(centre[0])}, {out(centre[1])})")


def write_corners(rng):
    """A tangent, a corner, a tangent: where a designer's curve or spiral-curve-spiral starts and ends."""
    count = 0
    while count < 40:
        radius = rng.randint(100000, 3000000)
        turn = D(rng.randint(400000, 5000000)) * TENTH
        plain = count % 4 == 0
        lin, lout = (0, 0) if plain else (rng.randint(20000, 400000), 0 if count % 4 == 1 else rng.randint(20000, 400000))
        r, right, sign = D(radius) / 1000, count % 2 == 0, 1 if count % 2 == 0 else -1
        arc = turn - D(lin + lout) / 1000 / (2 * r)
        if arc < D("0.05"):
            continue
        group = []
        if lin:
            group.append((SPIRAL, D(lin) / 1000, D(0), 1 / r))
        group.append((ARC, arc * r, 1 / r, 1 / r))
        if lout:
            group.append((SPIRAL, D(lout) / 1000, 1 / r, D(0)))
        x, y, heading, joints = D(0), D(0), D(0), []
        for _, length, k0, k1 in group:
            dx, dy, t = walk(k0, k1, length, length)
            s, c = sincos(heading)
            x, y, heading = x + dx * c + dy * s, y - dx * s + dy * c, heading + t
            joints.append((x, y))
        s, c = sincos(turn)  # the end lies on the ahead tangent through (0, back); back it out
        ahead = x / s
        back = y - ahead * c
        e, n, az = rng.randint(1000000, 900000000), rng.randint(1000000, 900000000), rng.randrange(12960000)
        sa, ca = sincos(D(az) * TENTH)
        before, after = back + rng.randint(5, 900), ahead + rng.randint(5, 900)

        def place(px, py):  # py ahead along the back tangent from the start of the curve group
            px, py = px * sign, py + before - back
            return D(e) / 1000 + px * ca + py * sa, D(n) / 1000 - px * sa + py * ca
        pi, end = place(D(0), back), place(after * s, back + after * c)
        pts = [place(D(0), D(0))] + [place(*j) for j in joints]
        pts += [pts[-1]] * (4 - len(pts))
        total = before - back + sum(g[1] for g in group) + after - ahead
        print(f"CORNER({e}LL, {n}LL, {out(pi[0])}, {out(pi[1])}, {out(end[0])}, {out(end[1])}, {radius}, {lin}, {lout}, "
              f"{str(right).lower()}, {out(back)}, {out(ahead)}, {out(total)}, {', '.join(out(v) for p in pts for v in p)})")
        count += 1


def write_crossings(rng, made):
    """The second alignment is laid out backwards from a chosen point on the first, so the crossing is known."""
    count = 0
    while count < 60:
        a = rng.randrange(len(made))
        i = rng.randrange(len(made[a].entities))
        first = made[a].entities[i]
        if first[1] < 5000 or (count % 3 and first[0] != SPIRAL):
            continue
        s = rng.randint(1000, first[1] - 1000)
        x, y, az = made[a].inside(i, D(s) / 1000)
        kind = (LINE, SPIRAL, ARC)[count % 3 if first[0] == SPIRAL else 1]
        r = rng.randint(150000, 4000000)
        length = rng.randint(50000, 400000) if kind == LINE else int(r * rng.uniform(0.2, 1.2))
        item = (kind, length, 0 if kind == LINE or kind == SPIRAL else r, 0 if kind == LINE else r, rng.random() < 0.5)
        along = rng.randint(1000, length - 1000)
        cross = rng.choice((-1, 1)) * rng.randint(400000, 6000000)  # 11 to 167 degrees, in tenths of a second
        k = [curvature(v, item[4]) for v in item[2:4]]
        dx, dy, turn = walk(k[0], k[1], D(length) / 1000, D(along) / 1000)
        start = az + D(cross) * TENTH - turn
        sn, cs = sincos(start)
        where = sum(p[1] for p in made[a].entities[:i]) + s
        print(f"CROSSING({a}, {where}, {out(x)}, {out(y)}, {kind}, {length}, {item[2]}, {item[3]}, {str(item[4]).lower()}, "
              f"{out(x - dx * cs - dy * sn)}, {out(y + dx * sn - dy * cs)}, {out(degrees(start))}, {along}, "
              f"{out(D(min(abs(cross), 6480000 - abs(cross))) / 36000)})")
        count += 1


def write_stations(rng):
    values = [0, 1, 5, 4, -4, 5005, 1005, 100000, 99995, 99999, 124532, 1005000, -12345, 12345675, 1234565, 2675, 8605, 123456789]
    values += [rng.randint(0, 20000000) * 5 for _ in range(40)] + [rng.randint(-9000000, 99999999) for _ in range(40)]
    for mils in values:
        for digits, places in ((2, 2), (2, 0), (3, 2), (2, 1), (2, 3), (3, 4)):
            unit = 10 ** places
            n = (abs(mils) * unit * 2 + 1000) // 2000
            whole, frac = n // unit, n % unit
            text = f"{whole // 10 ** digits}+{whole % 10 ** digits:0{digits}d}" + (f".{frac:0{places}d}" if places else "")
            print(f'STATION({mils}LL, {digits}, {places}, "{"-" if mils < 0 and n else ""}{text}")')


def write_profiles(rng):
    for number in range(30):
        big = 1000000 if number % 2 else 0
        points, at = [], big + rng.randint(0, 5000000)
        count = rng.randint(2, 6)
        for i in range(count):
            points.append([at, rng.randint(-50000, 9000000) if i == 0 else points[-1][1], 0])
            at += rng.randint(100000, 1500000)
            if i:
                points[-1][1] += (points[-1][0] - points[-2][0]) * rng.randint(-90, 90) // 1000 + rng.randint(-9, 9)
        for i in range(1, count - 1):
            room = 2 * min(points[i][0] - points[i - 1][0] - points[i - 1][2] // 2 - 1, (points[i + 1][0] - points[i][0]) // 2)
            points[i][2] = rng.randint(0, room // 2) * 2 if number % 5 else room // 2 * 2
        print(f"PROFILE({count})")
        for p in points:
            print(f"PVI({p[0]}, {p[1]}, {p[2]})")
        for _ in range(12):
            s = rng.randint(points[0][0], points[-1][0])
            i = max(j for j in range(count - 1) if points[j][0] <= s)
            grades = [D(points[j + 1][1] - points[j][1]) / (points[j + 1][0] - points[j][0]) for j in range(count - 1)]
            z, g = points[i][1] + grades[i] * (s - points[i][0]), grades[i]
            for j in range(1, count - 1):
                x = D(s) - points[j][0] + D(points[j][2]) / 2
                if points[j][2] and 0 <= x <= points[j][2]:  # y = tangent + A x^2 / 2L
                    bend = (grades[j] - grades[j - 1]) / points[j][2]
                    z = points[j][1] + grades[j - 1] * (s - points[j][0]) + bend * x * x / 2
                    g = grades[j - 1] + bend * x
            print(f"LEVEL({s}, {out(z / 1000)}, {out(g)})")


def main():
    rng = random.Random(1908)
    made = paths(rng)
    print("// Generated by HandMathCurves.py; do not edit. Lengths typed in thousandths of a foot, angles in tenths of a second.")
    print("#ifdef PATH")
    skipped = write_paths(rng, made)
    print("#endif\n#ifdef CURVE")
    write_curves(rng)
    print("#endif\n#ifdef CORNER")
    write_corners(rng)
    print("#endif\n#ifdef CROSSING")
    write_crossings(rng, made)
    print("#endif\n#ifdef STATION")
    write_stations(rng)
    print("#endif\n#ifdef PROFILE")
    write_profiles(rng)
    print("#endif")
    print(f"// {skipped} offset points are nearer to another part of their own path, so their station is not checked.")


if __name__ == "__main__":
    main()
