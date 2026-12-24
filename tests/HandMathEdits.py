"""Writes HandMathEdits.inc: the answer key for the editing commands (issue #1908).

One set of objects is moved, turned, scaled, mirrored, arrayed and aligned by typed commands, and offset by typed
distances. Worked in 60-digit decimals. Offsets are found by growing the distance from zero in small steps and
following each corner, so nothing here repeats the app's formulas. HandMathEdits.ps1 checks it a second way.
Run: python tests/HandMathEdits.py > tests/HandMathEdits.inc
"""
import math
import random
from decimal import Decimal as D

from HandMathAreas import Leg, out
from HandMathCourses import PI
from HandMathTraverses import atan2, sincos

# line, arcs, circle, ellipse, polyline: thousandths of a foot, millionths of a radian or of an arc size
LINE = ((12345, 67891), (312500, -44125))
ARCS = ((100500, 200250, 75125, 700000, 2100000), (-60250, 33125, 410000, 5900000, -4000000))
CIRCLE = (210125, -90375, 48750)
OVAL = (-150250, -120500, 60500, 25250, 400000)
PATH = ((0, 0, 250000), (150000, 25000, 0), (140000, 160000, -414214), (20000, 140000, 1200000), (-30000, 60000, 0))
SHOT = (77777, 88888)
PLACES = ((0, 0), (3403776, 2106543), (2134567891, 13456789012))


def m(v):
    return D(v) / 1000


def u(v):
    return D(v) / 1000000


def key_points():
    """(object, 'E' for an end or centre / 'O' for a spot on it, x, y) before any edit, in feet from the place."""
    pts = [(0, "E", m(x), m(y)) for x, y in LINE]
    for i, (cx, cy, r, start, sweep) in enumerate(ARCS):
        for part, kind in ((0, "E"), (1, "E"), (D("0.5"), "O"), (D("0.2"), "O")):
            s, c = sincos(u(start) + u(sweep) * part)
            pts.append((1 + i, kind, m(cx) + m(r) * c, m(cy) + m(r) * s))
    pts.append((3, "E", m(CIRCLE[0]), m(CIRCLE[1])))
    pts += [(3, "O", m(CIRCLE[0]) + m(CIRCLE[2]) * c, m(CIRCLE[1]) + m(CIRCLE[2]) * s) for s, c in map(sincos, (D(0), D(2), D(4)))]
    cx, cy, ax, ay, ratio = OVAL
    pts.append((4, "E", m(cx), m(cy)))
    for t in range(7):
        s, c = sincos(D(t))
        pts.append((4, "O", m(cx) + m(ax) * c - m(ay) * u(ratio) * s, m(cy) + m(ay) * c + m(ax) * u(ratio) * s))
    for a, b in zip(PATH, PATH[1:] + PATH[:1]):
        pts.append((5, "E", m(a[0]), m(a[1])))
        leg = Leg(a[:2], b[:2], a[2])
        pts.append((5, "O", *leg.at(leg.length / 3)))
    pts.append((6, "E", m(SHOT[0]), m(SHOT[1])))
    return pts


class Fit:
    """x' = a x - b y + e, y' = b x + a y + n; mirrored first (y -> -y) when flip."""

    def __init__(self, a, b, e, n, flip=False):
        self.a, self.b, self.e, self.n, self.flip = a, b, e, n, flip

    def __call__(self, x, y):
        y = -y if self.flip else y
        return self.a * x - self.b * y + self.e, self.b * x + self.a * y + self.n


def about(bx, by, a, b):
    return Fit(a, b, bx - a * bx + b * by, by - b * bx - a * by)


def typed(v):
    return ("-" if v < 0 else "") + "%d.%03d" % divmod(abs(v), 1000)


def xy(x, y):
    return typed(x) + "," + typed(y)


def edits():
    """(name, copies kept, typed lines with E/N of the place added, fit for each instance). Bases are thousandths."""
    same = Fit(D(1), D(0), D(0), D(0))
    clockwise = lambda deg: (lambda s, c: (c, -s))(*sincos(deg * PI / 180))
    for (x, y), (tx, ty) in (((0, 0), (1, 1)), ((12345, -6789), (987654, 45678)), ((500, 500), (-123456789, 98765432))):
        by = Fit(D(1), D(0), m(tx - x), m(ty - y))
        yield "MOVE", [("P", x, y), ("P", tx, ty)], [by]
        yield "COPY", [("P", x, y), ("P", tx, ty)], [same, by]
    turns = (("90", D(90)), ("-37.25", D("-37.25")), ("180", D(180)), ("12d34m56s", D(12) + D(34) / 60 + D(56) / 3600),
             ("0.001", D("0.001")), ("359d59m59s", D(360) - D(1) / 3600), ("45", D(45)), ("271.123456", D("271.123456")))
    for i, (text, deg) in enumerate(turns):
        bx, by = ((0, 0), (12345, 67891), (-333333, 444444))[i % 3]
        turn = about(m(bx), m(by), *clockwise(deg))
        yield "ROTATE", [("P", bx, by), ("T", text)], [turn]
        yield "ROTATE", [("P", bx, by), ("T", "C"), ("T", text)], [same, turn]
    # turn the drawn line onto a typed bearing, and onto the bearing between two points
    (ax, ay), (cx, cy) = LINE
    was = atan2(m(cx - ax), m(cy - ay))
    for text, deg in (("0", D(0)), ("90", D(90)), ("123d45m06s", D(123) + D(45) / 60 + D(6) / 3600)):
        s, c = sincos(deg * PI / 180 - was)
        yield "ROTATE", [("P", ax, ay), ("T", "R"), ("P", ax, ay), ("P", cx, cy), ("T", text)], [about(m(ax), m(ay), c, -s)]
    s, c = sincos(atan2(D(300), D(-400)) - was)
    yield "ROTATE", [("P", ax, ay), ("T", "R"), ("P", ax, ay), ("P", cx, cy), ("T", "P"), ("P", 1000, 2000), ("P", 301000, -398000)], \
        [about(m(ax), m(ay), c, -s)]
    for i, factor in enumerate(("2", "0.5", "1.0000325", "0.99987654", "12", "0.0833333333333333")):
        bx, by = ((0, 0), (12345, 67891), (-333333, 444444))[i % 3]
        yield "SCALE", [("P", bx, by), ("T", factor)], [about(m(bx), m(by), D(factor), D(0))]
    long = (m(cx - ax) ** 2 + m(cy - ay) ** 2).sqrt()
    yield "SCALE", [("P", ax, ay), ("T", "R"), ("P", ax, ay), ("P", cx, cy), ("T", "325.125")], \
        [about(m(ax), m(ay), D("325.125") / long, D(0))]
    yield "SCALE", [("P", ax, ay), ("T", "R"), ("P", ax, ay), ("P", cx, cy), ("P", 0, 0), ("P", 30000, 40000)], \
        [about(m(ax), m(ay), D(50) / long, D(0))]
    for x0, y0, x1, y1 in ((0, 0, 0, 100000), (0, 0, 100000, 0), (0, 0, 100000, 100000), (12345, 67891, 312500, -44125),
                           (-5000, 7000, -4999, 507000)):
        dx, dy = m(x1 - x0), m(y1 - y0)
        q = dx * dx + dy * dy
        a, b = (dx * dx - dy * dy) / q, 2 * dx * dy / q
        x, y = m(x0), m(y0)
        flip = Fit(a, b, x - a * x - b * y, y - b * x + a * y, True)
        yield "MIRROR", [("P", x0, y0), ("P", x1, y1), ("T", "Y")], [flip]
        yield "MIRROR", [("P", x0, y0), ("P", x1, y1), ("T", "N")], [same, flip]
    for cols, dx, rows, dy in ((3, 400125, 2, -333333), (1, 0, 4, 1000001)):
        cells = [Fit(D(1), D(0), m(dx) * c, m(dy) * r) for r in range(rows) for c in range(cols)]
        yield "ARRAY", [("T", "R"), ("T", str(cols)), ("T", typed(dx)), ("T", str(rows)), ("T", typed(dy)), ("T", "1")], cells
    for n, fill in ((7, 360), (4, 90), (3, -100), (5, 360)):
        step = D(fill) / (n if fill == 360 else n - 1)
        spin = [about(m(500500), m(-250250), *((lambda s, c: (c, s))(*sincos(step * i * PI / 180)))) for i in range(n)]
        yield "ARRAY", [("T", "P"), ("P", 500500, -250250), ("T", str(n)), ("T", str(fill)), ("T", "Y")], spin
    rng = random.Random(1908)
    for i in range(12):
        pairs = [[rng.randint(-300000, 300000) for _ in range(2)] for _ in range(2 + i % 4)]
        t, k, e, n = rng.uniform(-3, 3), (1, 1, 1.0002, 0.7)[i % 4], rng.randint(-900000, 900000), rng.randint(-900000, 900000)
        noise = 0 if i % 4 == 0 else 40
        pairs = [(x, y, round(k * (x * math.cos(t) - y * math.sin(t))) + e + rng.randint(-noise, noise),
                  round(k * (x * math.sin(t) + y * math.cos(t))) + n + rng.randint(-noise, noise)) for x, y in pairs]
        c = [sum(m(p[j]) for p in pairs) / len(pairs) for j in range(4)]
        d = [[m(p[j]) - c[j] for j in range(4)] for p in pairs]
        spread = sum(p[0] ** 2 + p[1] ** 2 for p in d)
        a = sum(p[0] * p[2] + p[1] * p[3] for p in d) / spread
        b = sum(p[0] * p[3] - p[1] * p[2] for p in d) / spread
        rigid = i % 2 == 1
        if rigid:
            size = (a * a + b * b).sqrt()
            a, b = a / size, b / size
        fit = Fit(a, b, c[2] - a * c[0] + b * c[1], c[3] - b * c[0] - a * c[1])
        steps = [("P", *q) for p in pairs for q in (p[:2], p[2:])]
        yield "ALIGN RIGID" if rigid else "ALIGN", steps, [fit]


def gap(leg, p):
    """Signed distance of p to the left of a leg's whole line or circle, and the direction it grows in."""
    if leg.angle == 0:
        nx, ny = -leg.dy / leg.chord, leg.dx / leg.chord
        return (p[0] - leg.ax) * nx + (p[1] - leg.ay) * ny, (nx, ny)
    x, y = p[0] - leg.cx, p[1] - leg.cy
    r = (x * x + y * y).sqrt()
    side = 1 if leg.angle > 0 else -1
    return side * (abs(leg.radius) - r), (-side * x / r, -side * y / r)


def foot(leg, p, d):
    for _ in range(3):
        g, (nx, ny) = gap(leg, p)
        p = (p[0] + (d - g) * nx, p[1] + (d - g) * ny)
    return p


def corner(a, b, p, d):
    """Where the parallels of a and b meet, followed out from their shared corner p. None when they never do."""
    _, na = gap(a, p)
    _, nb = gap(b, p)
    turn = na[0] * nb[1] - na[1] * nb[0]
    if abs(turn) < D("1e-9"):
        return foot(a, p, d) if na[0] * nb[0] + na[1] * nb[1] > 0 else None
    steps = 200
    for i in range(1, steps + 1):
        want = d * i / steps
        for _ in range(12 if i < steps else 40):
            ga, na = gap(a, p)
            gb, nb = gap(b, p)
            det = na[0] * nb[1] - na[1] * nb[0]
            if abs(det) < min(D("0.0005"), abs(turn) / 1000):
                return None
            ea, eb = want - ga, want - gb
            if abs(ea) + abs(eb) < D("1e-45"):
                break
            p = (p[0] + (ea * nb[1] - eb * na[1]) / det, p[1] + (na[0] * eb - nb[0] * ea) / det)
        else:
            if abs(ea) + abs(eb) > D("1e-30"):
                return None
    return p


def swing(leg, p, q):
    """The angle an arc's parallel turns through from p to q."""
    a = atan2(q[1] - leg.cy, q[0] - leg.cx) - atan2(p[1] - leg.cy, p[0] - leg.cx)
    side = 1 if leg.angle > 0 else -1
    a *= side
    while a <= 0:
        a += 2 * PI
    while a > 2 * PI:
        a -= 2 * PI
    return side * a


def offset(corners, closed, d):
    """[(x, y, tan of a quarter of the arc)] for the parallel d to the left, or None where there is no clean answer."""
    ends = list(zip(corners, corners[1:] + corners[:1]))
    legs = [Leg(a[:2], b[:2], a[2]) for a, b in (ends if closed else ends[:-1])]
    for leg in legs:
        if leg.angle and abs(leg.radius) - (d if leg.angle > 0 else -d) <= abs(leg.radius) / 20:
            return None
    starts, stops, joins = [None] * len(legs), [None] * len(legs), [None] * len(legs)
    for i, leg in enumerate(legs):
        after = legs[(i + 1) % len(legs)]
        here = (leg.bx, leg.by)
        if i + 1 == len(legs) and not closed:
            stops[i] = foot(leg, here, d)
            continue
        p = corner(leg, after, here, d)
        if p is None:
            _, na = gap(leg, here)
            _, nb = gap(after, here)
            turn = atan2(na[0] * nb[1] - na[1] * nb[0], na[0] * nb[0] + na[1] * nb[1])
            if turn * d > 0:
                return None
            s, c = sincos(turn / 4)
            joins[i] = s / c
            stops[i], starts[(i + 1) % len(legs)] = foot(leg, here, d), foot(after, here, d)
        else:
            stops[i] = starts[(i + 1) % len(legs)] = p
    if not closed:
        starts[0] = foot(legs[0], (legs[0].ax, legs[0].ay), d)
    result = []
    for i, leg in enumerate(legs):
        p, q, size = starts[i], stops[i], D(0)
        if leg.angle == 0:
            if ((q[0] - p[0]) * leg.dx + (q[1] - p[1]) * leg.dy) / leg.chord < D("0.01"):
                return None
        else:
            a = swing(leg, p, q)
            if abs(a) > abs(leg.angle) + PI:  # the ends passed each other
                return None
            s, c = sincos(a / 4)
            size = s / c
        result.append((*p, size))
        if joins[i] is not None:
            result.append((*q, joins[i]))
    if not closed:
        result.append((*stops[-1], D(0)))
    return result


def offsets():
    q = 414214
    known = [
        (True, [(0, 0, 0), (100000, 0, 0), (100000, 150000, 0), (0, 150000, 0)]),
        (True, [(0, 0, 1000000), (200000, 0, 1000000)]),
        (True, [(0, 0, 0), (300000, 0, 1000000), (300000, 50000, 0), (0, 50000, 1000000)]),       # slot: tangent arcs
        (True, [(0, 0, 0), (100000, 0, -300000), (100000, 150000, 0), (0, 150000, 300000)]),
        (True, [(0, 0, 1000000), (200000, 0, 0)]),
        (False, [(0, 0, 0), (200000, 0, q), (250000, 50000, 0), (250000, 300000, 0)]),            # curb return
        (False, [(0, 0, 0), (200000, 10, q), (250013, 50007, -q), (300000, 100000, 0), (500000, 100000, 0)]),
        (False, [(0, 0, 0), (100000, 0, 0), (0, 5000, 0)]),
        (False, [(0, 0, 0), (100000, 0, 0), (200000, 1, 0), (300000, -1, 0), (400000, 100000, 0)]),   # almost straight
        (False, [(0, 0, 0), (100000, 0, 900000), (100000, -60000, 0), (0, -60000, 0)]),
        (False, [(0, 0, 0), (100000, 0, -900000), (100000, 60000, 0), (0, 60000, 0)]),
        (False, [(0, 0, 300000), (100000, 0, 300000), (200000, 0, -300000), (300000, 0, 0)]),
    ]
    rng = random.Random(8)
    for i in range(60):
        n, size = rng.randint(3, 9), rng.choice((60000, 400000))
        turn, corners = rng.random(), []
        for k in range(n):
            a = 2 * math.pi * (k + turn + 0.4 * rng.random()) / n
            r = size * rng.uniform(0.7, 1.0)
            corners.append((round(r * math.cos(a)), round(r * math.sin(a)), rng.randint(-250000, 250000) if rng.random() < 0.6 else 0))
        if i % 2:
            corners = [(b[0], b[1], -a[2]) for a, b in reversed(list(zip(corners, corners[1:] + corners[:1])))]
        known.append((i % 3 != 2, corners))
    for i, (closed, corners) in enumerate(known):
        e, n = PLACES[i % 3]
        moved = [(x + e, y + n, b) for x, y, b in corners]
        for d in (10, 1000, 5250, 12345, 25000):
            for side in (1, -1):
                result = offset(moved, closed, m(d * side))
                if result:
                    yield closed, moved, d * side, result


if __name__ == "__main__":
    print("// Written by HandMathEdits.py. Do not edit.")
    points = key_points()
    for i, (name, steps, fits) in enumerate(edits()):
        e, n = PLACES[i % 3]
        print('EDIT("%s", %d, %d, %d)' % (name, e, n, len(fits)))
        for step in steps:
            print('TYPE("%s")' % (xy(step[1] + e, step[2] + n) if step[0] == "P" else step[1]))
        for k, fit in enumerate(fits):
            for thing, kind, x, y in points:
                x, y = fit(x, y)
                print("SPOT(%d, %d, '%s', %s, %s)" % (k, thing, kind, out(x + m(e)), out(y + m(n))))
    for closed, corners, d, result in offsets():
        print("PATH(%s, %d)" % ("true" if closed else "false", d))
        for c in corners:
            print("CORNER(%d, %d, %d)" % c)
        for x, y, size in result:
            print("MOVED(%s, %s, %s)" % (out(x), out(y), out(size)))
    for i, (ax, ay, ratio) in enumerate(((60500, 25250, 400000), (100000, 0, 900000), (-3000, 40000, 750000), (500000, 1000, 250000))):
        e, n = PLACES[i % 3]
        a = (m(ax) ** 2 + m(ay) ** 2).sqrt()
        b = a * u(ratio)
        for d in (1000, 25000, -int(b * b / a * 1000 * D("0.5"))):
            print("OVAL(%d, %d, %d, %d, %d, %d)" % (e, n, ax, ay, ratio, d))
            for k in range(24):
                s, c = sincos(2 * PI * k / 24)
                nx, ny = b * c, a * s  # square to the curve
                size = (nx * nx + ny * ny).sqrt()
                x, y = a * c + m(d) * nx / size, b * s + m(d) * ny / size
                print("RIM(%s, %s)" % (out(m(e) + (x * m(ax) - y * m(ay)) / a), out(m(n) + (x * m(ay) + y * m(ax)) / a)))
