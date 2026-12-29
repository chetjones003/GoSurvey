"""Writes HandMathSolids.inc: the answer key for solid volumes, areas, centroids and moments of inertia (issue #1908).

Dimensions and places in thousandths, 60-digit decimals. Flat-sided solids are added up from tetrahedra, turned ones from
their profile, extruded ones from their outline (arcs as sectors less triangles); unions and cuts from the parts.
Moments are for unit density, about the centroid and about 0,0,0; products carry the minus sign MASSPROP shows.
The referee is HandMathSolidsAutoCAD.txt: AutoCAD 2025's MASSPROP on the same solids. The tally goes to stderr.
Run: python tests/HandMathSolids.py > tests/HandMathSolids.inc
     python tests/HandMathSolids.py lisp > solids.lsp   (the AutoCAD run; its screen is HandMathSolidsAutoCAD.txt)
"""
import math
import pathlib
import random
import re
import sys
from decimal import Decimal as D
from math import factorial

from HandMathAreas import Leg
from HandMathCourses import PI
from HandMathTraverses import sincos

TEXT = pathlib.Path(__file__).with_name("HandMathSolidsAutoCAD.txt")
AXES = range(3)
PAIRS = [(0, 0), (1, 1), (2, 2), (0, 1), (0, 2), (1, 2)]


class Body:
    """Volume, first moments and second moments about 0,0,0, and the area of the skin."""

    def __init__(self, v=0, m=(0, 0, 0), s=None, area=0):
        self.v, self.m, self.area = D(v), [D(a) for a in m], D(area)
        self.s = [[D(s[i][j]) if s else D(0) for j in AXES] for i in AXES]

    def plus(self, other, sign=1):
        return Body(self.v + sign * other.v, [a + sign * b for a, b in zip(self.m, other.m)],
                    [[self.s[i][j] + sign * other.s[i][j] for j in AXES] for i in AXES], self.area)

    def moved(self, d):
        d = [D(a) for a in d]
        s = [[self.s[i][j] + self.m[i] * d[j] + d[i] * self.m[j] + self.v * d[i] * d[j] for j in AXES] for i in AXES]
        return Body(self.v, [a + self.v * b for a, b in zip(self.m, d)], s, self.area)

    def turned(self, sin, cos):
        r = [[cos, -sin, 0], [sin, cos, 0], [0, 0, 1]]
        s = [[sum(r[i][a] * r[j][b] * self.s[a][b] for a in AXES for b in AXES) for j in AXES] for i in AXES]
        return Body(self.v, [sum(r[i][a] * self.m[a] for a in AXES) for i in AXES], s, self.area)

    def scaled(self, k):
        return Body(self.v * k**3, [a * k**4 for a in self.m], [[a * k**5 for a in row] for row in self.s], self.area * k * k)

    def centroid(self):
        return [a / self.v for a in self.m]

    def inertia(self):
        trace = sum(self.s[i][i] for i in AXES)
        return [trace - self.s[i][i] if i == j else -self.s[i][j] for i, j in PAIRS]


def cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def less(a, b):
    return [x - y for x, y in zip(a, b)]


def flat(faces):
    body = Body()
    for face in faces:
        whole = [D(0)] * 3
        for b, c in zip(face[1:], face[2:]):
            a = face[0]
            n = cross(less(b, a), less(c, a))
            whole = [x + y for x, y in zip(whole, n)]
            v, t = dot(a, n) / 6, [x + y + z for x, y, z in zip(a, b, c)]
            body.v += v
            for i in AXES:
                body.m[i] += v * t[i] / 4
                for j in AXES:
                    body.s[i][j] += v / 20 * (t[i] * t[j] + a[i] * a[j] + b[i] * b[j] + c[i] * c[j])
        body.area += dot(whole, whole).sqrt() / 2
    return body


def prism(low, high):
    """The faces between two rings of the same count, both counter-clockwise from above."""
    n = len(low)
    faces = [low[::-1], high] + [[low[i], low[(i + 1) % n], high[(i + 1) % n], high[i]] for i in range(n)]
    out = []
    for face in faces:  # drop repeated corners (an apex, a wedge's edge)
        face = [p for i, p in enumerate(face) if p != face[i - 1]]
        if len(face) > 2:
            out.append(face)
    return out


def cut(faces, p, n):
    """What is left of a convex solid on the side the plane faces away from."""
    out, rim = [], []
    for face in faces:
        kept = []
        for a, b in zip(face, face[1:] + face[:1]):
            da, db = dot(less(a, p), n), dot(less(b, p), n)
            if da <= 0:
                kept.append(a)
            if da * db < 0:
                q = [x + (y - x) * da / (da - db) for x, y in zip(a, b)]
                kept.append(q)
                rim.append(q)
        if len(kept) > 2:
            out.append(kept)
    middle = [sum(q[i] for q in rim) / len(rim) for i in AXES]
    u = less(rim[0], middle)
    w = cross(n, u)
    scale = dot(n, n).sqrt()
    rim.sort(key=lambda q: math.atan2(dot(less(q, middle), w) / scale, dot(less(q, middle), u)))
    cap = [q for i, q in enumerate(rim) if max(abs(a - b) for a, b in zip(q, rim[i - 1])) > D("1e-30")]
    return out + [cap]


def power(v, n):
    return v**n if n else D(1)  # Decimal has no answer for 0**0


def spread(ring, a, b):
    """The integral of x^a y^b over a polygon, from triangles to 0,0."""
    total = D(0)
    for (px, py), (qx, qy) in zip(ring, ring[1:] + ring[:1]):
        part = D(0)
        for i in range(a + 1):
            for j in range(b + 1):
                s, t = a - i + b - j, i + j
                part += (math.comb(a, i) * math.comb(b, j) * power(px, a - i) * power(qx, i) * power(py, b - j) * power(qy, j)
                         * factorial(s) * factorial(t)) / factorial(s + t + 2)
        total += (px * qy - py * qx) * part
    return total


D0 = D(0)
MOMENTS = [(0, 0), (1, 0), (0, 1), (2, 0), (0, 2), (1, 1)]


def extruded(corners, height):
    ring = [(D(x) / 1000, D(y) / 1000) for x, y, _ in corners]
    a, qx, qy, xx, yy, xy = (spread(ring, *k) for k in MOMENTS)
    around = D0
    for p, q in zip(corners, corners[1:] + corners[:1]):
        leg = Leg(p[:2], q[:2], p[2])
        around += leg.length
        if not p[2]:
            continue
        # The sector the arc sweeps about its centre, less the triangle to its chord.
        r, ang = abs(leg.radius), leg.angle
        s0, c0, s1, c1 = (leg.ay - leg.cy) / r, (leg.ax - leg.cx) / r, (leg.by - leg.cy) / r, (leg.bx - leg.cx) / r
        t = [(D0, D0), (leg.ax - leg.cx, leg.ay - leg.cy), (leg.bx - leg.cx, leg.by - leg.cy)]
        sector = [r**2 * ang / 2, r**3 / 3 * (s1 - s0), r**3 / 3 * (c0 - c1), r**4 / 8 * (ang + s1 * c1 - s0 * c0),
                  r**4 / 8 * (ang - s1 * c1 + s0 * c0), r**4 / 8 * (s1 * s1 - s0 * s0)]
        da, dx, dy, dxx, dyy, dxy = (v - spread(t, *k) for v, k in zip(sector, MOMENTS))
        cx, cy = leg.cx, leg.cy
        a, qx, qy = a + da, qx + dx + da * cx, qy + dy + da * cy
        xx, yy = xx + dxx + 2 * cx * dx + cx * cx * da, yy + dyy + 2 * cy * dy + cy * cy * da
        xy += dxy + cx * dy + cy * dx + cx * cy * da
    sign = 1 if a * height > 0 else -1
    h, half, third = height * sign, height * height / 2 * sign, height**3 / 3 * sign
    return Body(a * h, (qx * h, qy * h, a * half), [[xx * h, xy * h, qx * half], [xy * h, yy * h, qy * half], [qx * half, qy * half, a * third]],
                2 * abs(a) + around * abs(height))


def revolved(ring, degrees):
    """A profile of (distance from the axis, along the axis), turned about Z from the X side towards Y."""
    ring = [(D(r), D(z)) for r, z in ring]
    if spread(ring, 0, 0) < 0:
        ring = ring[::-1]
    full = abs(degrees) == 360
    ang = D(abs(degrees)) * PI / 180
    s, c = (D0, D(1)) if full else sincos(ang)
    r1, r2, r3 = (spread(ring, k, 0) for k in (1, 2, 3))
    xz, yz = s * spread(ring, 2, 1), (1 - c) * spread(ring, 2, 1)
    xy = s * s / 2 * r3
    body = Body(ang * r1, (s * r2, (1 - c) * r2, ang * spread(ring, 1, 1)),
                [[(ang + s * c) / 2 * r3, xy, xz], [xy, (ang - s * c) / 2 * r3, yz], [xz, yz, ang * spread(ring, 1, 2)]])
    body.area = ang * sum(((q[0] - p[0]) ** 2 + (q[1] - p[1]) ** 2).sqrt() * (p[0] + q[0]) / 2 for p, q in zip(ring, ring[1:] + ring[:1]))
    if not full:
        body.area += 2 * spread(ring, 0, 0)
    return body


def about(v, area, xx, zz):
    return Body(v, (0, 0, 0), [[xx, 0, 0], [0, xx, 0], [0, 0, zz]], area)


def box(l, w, h):
    ring = [(-l / 2, -w / 2), (l / 2, -w / 2), (l / 2, w / 2), (-l / 2, w / 2)]
    return prism([[x, y, D0] for x, y in ring], [[x, y, h] for x, y in ring])


def wedge(l, w, h):
    ring = [(-l / 2, -w / 2), (l / 2, -w / 2), (l / 2, w / 2), (-l / 2, w / 2)]
    return prism([[x, y, D0] for x, y in ring], [[x, y, h if x < 0 else D0] for x, y in ring])


def typed(v):
    return "%.3f" % (D(v) / 1000) if isinstance(v, int) else str(v)


class Case:
    def __init__(self, origin=(0, 0)):
        self.origin, self.lines, self.shapes, self.bodies = origin, [], [], []

    def do(self, *lines):
        self.lines += lines
        return self


def primitive(rng, kind, at, size):
    """One solid: its command, and its body there."""
    d = lambda low, high: rng.randint(low * size, high * size)
    mil = lambda v: D(v) / 1000
    if kind in ("BOX", "WEDGE"):
        dims = [d(5, 90), d(5, 90), d(2, 60)]
        body = flat((box if kind == "BOX" else wedge)(*map(mil, dims)))
    elif kind == "PYRAMID":
        sides, base, top, h = rng.choice((3, 4, 5, 8)), d(10, 60), rng.choice((0, d(2, 9))), d(5, 80)
        dims = [sides, base, top, h]
        turn = [sincos(2 * PI * i / sides) for i in range(sides)]
        out = 1 / sincos(PI / sides)[1]
        low, high = ([[mil(r) * out * c, mil(r) * out * s, z] for s, c in turn] for r, z in ((base, D0), (top, mil(h))))
        body = flat(prism(low, high if top else [[D0, D0, mil(h)]] * sides))
    elif kind == "CYLINDER":
        dims = [d(1, 60), d(1, 90)]
        body = revolved([(0, 0), (mil(dims[0]), 0), (mil(dims[0]), mil(dims[1])), (0, mil(dims[1]))], 360)
    elif kind == "CONE":
        dims = [d(5, 60), rng.choice((0, d(1, 4))), d(5, 90)]
        body = revolved([(0, 0), (mil(dims[0]), 0), (mil(dims[1]), mil(dims[2])), (0, mil(dims[2]))], 360)
    elif kind == "SPHERE":
        dims = [d(1, 70)]
        r = mil(dims[0])
        v = 4 * PI * r**3 / 3
        body = about(v, 4 * PI * r * r, v * r * r / 5, v * r * r / 5)
    else:
        dims = [d(20, 90), d(1, 18)]
        big, small = map(mil, dims)
        v = 2 * PI**2 * big * small**2
        body = about(v, 4 * PI**2 * big * small, v * (big * big / 2 + 3 * small * small / 8), v * small * small / 4)
    words = [str(v) if kind == "PYRAMID" and i == 0 else typed(v) for i, v in enumerate(dims)]
    if kind in ("BOX", "WEDGE", "PYRAMID", "CYLINDER", "CONE", "SPHERE", "TORUS"):
        text = "%s %s %s" % (kind, point(at), " ".join(words))
    return text, body.moved([mil(v) for v in at]), dims


def point(p):
    return ",".join(map(typed, p))


def outline(rng, size):
    """A closed outline (thousandths, millionths) with some arcs, none over a half circle."""
    n, corners = rng.randint(3, 8), []
    start = rng.random()
    for k in range(n):
        a = 2 * math.pi * (k + start + 0.4 * rng.random()) / n
        r = size * rng.uniform(25, 60)
        corners.append((round(r * math.cos(a)), round(r * math.sin(a)), rng.choice((0, 0, rng.randint(-200000, 400000)))))
    return corners


def cases():
    rng = random.Random(1908)
    places = [((0, 0), (0, 0, 0)), ((0, 0), (12345, -67890, 4321)), ((3400000, 2100000), (3403776123, 2106543210, 812345)),
              ((13400000, 7100000), (13399723050, 7100877844, -45678))]
    for k, kind in enumerate(["BOX", "WEDGE", "PYRAMID", "CYLINDER", "CONE", "SPHERE", "TORUS"]):
        for i in range(8):
            origin, at = places[i % 4]
            case = Case(origin)
            text, body, _ = primitive(rng, kind, at, 1000 if i < 6 else 40)
            case.do(text).bodies = [body]
            yield case
    for i in range(20):
        origin, at = places[i % 4]
        case, corners, h = Case(origin), outline(rng, 1000), rng.randint(500, 60000)
        if i % 5 == 4:
            h = -h
        case.shapes = [[(x + at[0], y + at[1], b) for x, y, b in corners], 0]
        case.do("*OUTLINE", "EXTRUDE " + typed(h)).bodies = [extruded(corners, D(h) / 1000).moved([D(at[0]) / 1000, D(at[1]) / 1000, 0])]
        yield case
    for i in range(20):  # about a line along Y; the far side of the axis from +X turns up out of the plan
        origin, at = places[i % 4]
        case, gap = Case(origin), rng.choice((0, rng.randint(500, 9000)))
        wide, tall = rng.randint(3000, 40000), rng.randint(3000, 40000)
        ring = [(gap, 0), (gap + wide, rng.randint(-2000, 2000)), (gap + rng.randint(1000, wide), tall), (gap, tall + rng.randint(-900, 900))]
        degrees = 360 if i % 3 == 0 else rng.choice((30, 90, 135, 200, 270.5))
        case.shapes = [[(x + at[0], y + at[1], 0) for x, y in ring], 0]
        case.do("*OUTLINE", "REVOLVE", point(at[:2]), point((at[0], at[1] + 10000)), str(degrees))
        b = revolved([(D(x) / 1000, D(y) / 1000) for x, y in ring], D(str(degrees)))
        # built standing on Z; here the axis is Y and the turn goes from +X towards -Z
        swap = [0, 2, 1]
        sign = [1, 1, -1]
        lying = Body(b.v, [b.m[swap[j]] * sign[j] for j in AXES],
                     [[b.s[swap[j]][swap[k]] * sign[j] * sign[k] for k in AXES] for j in AXES], b.area)
        case.bodies = [lying.moved([D(at[0]) / 1000, D(at[1]) / 1000, 0])]
        yield case
    for i in range(24):
        origin, at = places[i % 4]
        case, kind = Case(origin), ("BOX", "WEDGE")[i % 2]
        text, _, dims = primitive(rng, kind, at, 1000)
        l, w, h = (D(v) / 1000 for v in dims)
        solid = [[[a + D(b) / 1000 for a, b in zip(p, at)] for p in face] for face in (box if kind == "BOX" else wedge)(l, w, h)]
        inside = [at[0] - dims[0] // 5, at[1] + dims[1] // 9, at[2] + dims[2] // 4]
        p = [[c + rng.randint(-30000, 30000) for c in inside] for _ in range(2)]
        p = [inside] + p
        q = [[D(c) / 1000 for c in v] for v in p]
        n = cross(less(q[1], q[0]), less(q[2], q[0]))
        keep = [a + rng.randint(-50000, 50000) for a in inside]
        side = dot(less([D(c) / 1000 for c in keep], q[0]), n)
        n = [-a if side > 0 else a for a in n]
        case.do(text, "*ALL", "SLICE", *map(point, p))
        if i % 6 == 5:
            case.do("B").bodies = [flat(cut(solid, q[0], n)), flat(cut(solid, q[0], [-a for a in n]))]
        else:
            case.do(point(keep)).bodies = [flat(cut(solid, q[0], n))]
        yield case
    for i in range(24):  # two boxes corner to corner
        origin, at = places[i % 4]
        size = [[rng.randint(10000, 60000) for _ in AXES] for _ in range(2)]
        shift = [rng.choice((-1, 1)) * rng.randint(1000 + abs(a - b) // 2, (a + b) // 2 - 1000) for a, b in zip(*size)]
        shift[2] = rng.randint(1000, size[0][2] - 1000)
        size[1][2] = max(size[1][2], size[0][2] - shift[2] + 1000)
        spots = [at, [a + b for a, b in zip(at, shift)]]
        spans = [[(D(s[k]) / 1000 - (D(l[k]) / 2000 if k < 2 else 0), D(s[k]) / 1000 + (D(l[k]) / 2000 if k < 2 else D(l[k]) / 1000)) for k in AXES]
                 for s, l in zip(spots, size)]
        both = [(max(a[0], b[0]), min(a[1], b[1])) for a, b in zip(*spans)]
        a, b, shared = (flat([[[c + m for c, m in zip(p, ((s[0][0] + s[0][1]) / 2, (s[1][0] + s[1][1]) / 2, s[2][0]))] for p in f]
                              for f in box(*(hi - lo for lo, hi in s))]) for s in (spans[0], spans[1], both))
        case, verb = Case(origin), ("UNION", "SUBTRACT", "INTERSECT")[i % 3]
        case.do(*("BOX %s %s" % (point(s), " ".join(map(typed, l))) for s, l in zip(spots, size)))
        if verb == "SUBTRACT":  # the notch swaps three faces for three the same size
            body = a.plus(shared, -1)
            case.do("*0", "SUBTRACT", "*1", "")
        else:
            body = a.plus(b).plus(shared, -1) if verb == "UNION" else shared
            body.area = a.area + b.area - shared.area if verb == "UNION" else shared.area
            case.do("*ALL", verb)
        case.bodies = [body]
        yield case
    for i in range(8):  # a hole drilled right through
        origin, at = places[i % 4]
        case = Case(origin)
        l, w, h = (rng.randint(20000, 60000) for _ in AXES)
        r = rng.randint(1000, 7000)
        c = [at[0] + rng.randint(-2000, 2000), at[1] + rng.randint(-2000, 2000), at[2] - 5000]
        case.do("BOX %s %s %s %s" % (point(at), typed(l), typed(w), typed(h)), "CYLINDER %s %s %s" % (point(c), typed(r), typed(h + 10000)),
                "*0", "SUBTRACT", "*1", "")
        L, W, H, R = (D(v) / 1000 for v in (l, w, h, r))
        hole = revolved([(0, 0), (R, 0), (R, H), (0, H)], 360).moved([D(c[0]) / 1000, D(c[1]) / 1000, D(at[2]) / 1000])
        body = flat(box(L, W, H)).moved([D(v) / 1000 for v in at]).plus(hole, -1)
        body.area += 2 * PI * R * H - 2 * PI * R * R
        case.bodies = [body]
        yield case
    for i, kind in enumerate(["BOX", "WEDGE", "PYRAMID", "CYLINDER", "CONE", "SPHERE", "TORUS", "WEDGE"] * 2):
        origin, at = places[i % 4]
        case = Case(origin)
        text, body, _ = primitive(rng, kind, at, 1000)
        hub = [a + rng.randint(-90000, 90000) for a in at[:2]]
        off = [D(-v) / 1000 for v in hub] + [D0]
        back = [-v for v in off]
        case.do(text, "*ALL")
        if i < 8:
            ang = D(rng.randint(-180000, 180000)) / 1000
            case.do("ROTATE", point(hub), str(ang))
            body = body.moved(off).turned(*sincos(ang * PI / 180)).moved(back)
        else:
            k = D(rng.randint(200, 4000)) / 1000
            case.do("SCALE", point(hub), str(k))
            body = body.moved(off).scaled(k).moved(back)
        case.bodies = [body]
        yield case


def lisp():
    """An AutoLISP file that makes each case in AutoCAD and runs MASSPROP on it."""
    print('(setvar "CMDECHO" 0)(setvar "FILEDIA" 0)(setvar "LUNITS" 2)(setvar "LUPREC" 8)(setvar "OSMODE" 0)(setvar "DELOBJ" 0)')
    print("(defun say (n / s i) (setq s (ssget \"_X\" '((0 . \"3DSOLID\"))) i 0) (princ (strcat \"\nCASE \" (itoa n) \"\n\"))"
          ' (if s (repeat (sslength s) (command "_.MASSPROP" (ssname s i) "") (while (> (getvar "CMDACTIVE") 0) (command "_N"))'
          ' (command "_.AREA" "_O" (ssname s i)) (princ (strcat "\nSkin: " (rtos (getvar "AREA") 2 12) "\n")) (setq i (1+ i)))))')
    for number, case in enumerate(cases()):
        print('(if (setq s (ssget "_X")) (command "_.ERASE" s ""))')
        made, todo = 0, list(case.lines)
        spot = lambda t: '"_non" "%s"' % ("*" + t)
        while todo:
            words = todo.pop(0).split()
            verb = words[0] if words else ""
            if verb in ("BOX", "WEDGE"):
                x, y, z = map(D, words[1].split(","))
                l, w, h = map(D, words[2:])
                print('(command "_.%s" %s %s "%s")(setq S%d (entlast))' % (verb, spot("%s,%s,%s" % (x - l / 2, y - w / 2, z)), spot("%s,%s,%s" % (x + l / 2, y + w / 2, z)), h, made))
                made += 1
            elif verb == "PYRAMID":
                print('(command "_.PYRAMID" "_S" "%s" %s "%s" "_T" "%s" "%s")(setq S%d (entlast))' % (words[2], spot(words[1]), words[3], words[4], words[5], made))
                made += 1
            elif verb in ("CYLINDER", "CONE", "SPHERE", "TORUS"):
                dims = ['"%s"' % w for w in words[2:]]
                if verb == "CONE":
                    dims.insert(1, '"_T"')
                print('(command "_.%s" %s %s)(setq S%d (entlast))' % (verb, spot(words[1]), " ".join(dims), made))
                made += 1
            elif verb == "*OUTLINE":
                corners = case.shapes[0]
                print("(entmake '((0 . \"LWPOLYLINE\") (100 . \"AcDbEntity\") (100 . \"AcDbPolyline\") (90 . %d) (70 . 1) %s))(setq P (entlast))" % (
                    len(corners), " ".join("(10 %.3f %.3f) (42 . %.6f)" % (x / 1000, y / 1000, b / 1e6) for x, y, b in corners)))
            elif verb == "EXTRUDE":
                print('(command "_.EXTRUDE" P "" "%s")' % words[1])
            elif verb == "REVOLVE":
                a, b, turn = todo.pop(0), todo.pop(0), todo.pop(0)
                print('(command "_.REVOLVE" P "" %s %s "%s")' % (spot(a), spot(b), turn))
            elif verb == "SLICE":
                p = [todo.pop(0) for _ in range(4)]
                print('(command "_.SLICE" S0 "" "_3" %s %s)' % (" ".join(map(spot, p[:3])), '"_B"' if p[3] == "B" else spot(p[3])))
            elif verb in ("UNION", "INTERSECT"):
                print('(command "_.%s" S0 S1 "")' % verb)
            elif verb == "SUBTRACT":
                print('(command "_.SUBTRACT" S0 "" S1 "")')
                todo = []
            elif verb in ("ROTATE", "SCALE"):
                print('(command "_.%s" S0 "" %s "%s")' % (verb, spot(todo.pop(0)), todo.pop(0)))
        print("(say %d)" % number)


def referee(all_cases):
    """How far AutoCAD's volumes, centroids and moments are from the key's."""
    if not TEXT.exists():
        return print("AutoCAD: not run", file=sys.stderr)
    worst, count, odd = {}, 0, []
    for block in TEXT.read_text().split("CASE ")[1:]:
        case = all_cases[int(block.split()[0])]
        number = r"(-?[\d.]+(?:E[+-]?\d+)?)"
        # AutoCAD lists the solids in no set order; pair them by volume.
        found = []
        for text in block.split("SOLIDS")[1:]:
            volume = D(re.search(r"Volume:\s*" + number, text)[1])
            after = lambda title, names: [D(re.search(k + r":\s*" + number, text[text.index(title):])[1]) for k in names]
            about = [r * r * volume for r in after("Radii", "XYZ")]
            found.append((volume, after("Centroid", "XYZ"), about + after("Products", ("XY", "ZX", "YZ")), after("Principal", "IJK"), D(re.search(r"Skin:\s*" + number, text)[1])))
        if len(found) != len(case.bodies):
            odd.append((int(block.split()[0]), len(found)))
            continue
        for body, (volume, middle, moments, main, skin) in zip(sorted(case.bodies, key=lambda b: b.v), sorted(found)):
            count += 1
            key = body.inertia()
            own = body.moved([-v for v in body.centroid()]).inertia()
            total, squares = sum(own[:3]), sum(v * v for v in own[:3] + own[3:] + own[3:])  # the same whichever way the axes point
            off = {"volume": abs(volume - body.v) / body.v, "area": abs(skin - body.area) / body.area, "centroid": max(abs(a - b) for a, b in zip(middle, body.centroid())),
                   "moments": max(abs(a - abs(b)) for a, b in zip([abs(v) for v in moments], key)) / max(key[:3]),
                   "principal": max(abs(sum(main) - total) / total, abs(sum(v * v for v in main) - squares) / squares)}
            for k, v in off.items():
                worst.setdefault(k + (", far" if case.origin[0] else ", near"), []).append((float(v), int(block.split()[0]), case.lines[-1]))
    print("AutoCAD: %d solids, unlike in number %s" % (count, odd), file=sys.stderr)
    for k, v in worst.items():
        print("  %s worst %s" % (k, sorted(v, reverse=True)[:4]), file=sys.stderr)


def out(v):
    return "%.25g" % v if isinstance(v, float) else format(v.normalize(), ".30g")


if __name__ == "__main__":
    if sys.argv[1:] == ["lisp"]:
        lisp()
        sys.exit()
    every = list(cases())
    print("// Written by HandMathSolids.py. Do not edit.")
    for case in every:
        print("CASE(%d, %d)" % case.origin)
        for corner in case.shapes[0] if case.shapes else ():
            print("CORNER(%d, %d, %d)" % corner)
        for i, line in enumerate(case.lines):
            if i > 1 and case.lines[i - 2] == "ROTATE":  # GoSurvey turns clockwise, AutoCAD the other way
                line = format(-D(line), "f")
            print('TYPE("%s")' % line)
        for body in case.bodies:
            c = body.centroid()
            print("SOLID(%s, %s, %s)" % (out(body.v), out(body.area), ", ".join(map(out, c))))
            print("MOMENTS(%s)" % ", ".join(map(out, body.moved([-v for v in c]).inertia())))
            print("MOMENTS(%s)" % ", ".join(map(out, body.inertia())))
    referee(every)
