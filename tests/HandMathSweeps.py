"""Writes HandMathSweeps.inc: the answer key for SWEEP, LOFT and POLYSOLID (issue #1908).

Each solid is its skin: flat faces cut into triangles, and the faces an edge sweeps added up at Gauss points (40-digit decimals).
Corners are cut where each edge of the last leg meets the plane halfway between the two legs. Places in thousandths.
The referee is HandMathSweepsAutoCAD.txt: AutoCAD 2025's MASSPROP on the same solids. The tally goes to stderr.
AutoCAD builds some shapes its own way: twisted lofts whose corners it pairs differently, slots, arcs in walls that end at a
corner or are typed with the path on one side, and A N along an arc, where it turns the outline after all. It cannot close a
ring of corners at state-plane coordinates. HandMathSweeps.ps1 checks all of them, those too, without AutoCAD.
Run: python tests/HandMathSweeps.py > tests/HandMathSweeps.inc
     python tests/HandMathSweeps.py lisp > sweeps.lsp   (the AutoCAD run; its screen is HandMathSweepsAutoCAD.txt)
"""
import pathlib
import random
import sys
from decimal import Decimal as D
from decimal import getcontext

import HandMathSolids as solids
from HandMathCourses import PI
from HandMathSolids import AXES, Body, cross, dot, flat, less, out
from HandMathTraverses import atan2, sincos

getcontext().prec = 40
solids.TEXT = pathlib.Path(__file__).with_name("HandMathSweepsAutoCAD.txt")
D0, D1 = D(0), D(1)
UP = [D0, D0, D1]


def add(a, b, k=1):
    return [x + k * y for x, y in zip(a, b)]


def times(a, k):
    return [x * k for x in a]


def size(a):
    return dot(a, a).sqrt()


def unit(a):
    return times(a, 1 / size(a))


def gauss(n):
    """Points and weights on 0 to 1, from the roots of the Legendre polynomial."""
    found = []
    for i in range(n):
        x = sincos(PI * (D(i) + D("0.75")) / (D(n) + D("0.5")))[1]
        for _ in range(12):
            p, q = D1, x
            for k in range(2, n + 1):
                p, q = q, ((2 * k - 1) * x * q - (k - 1) * p) / k
            slope = n * (x * q - p) / (x * x - 1)
            x -= q / slope
        found.append(((1 - x) / 2, 1 / ((1 - x * x) * slope * slope)))
    return found


POINTS = gauss(14)


def steps(panels):
    return [((k + x) / panels, w / panels) for k in range(panels) for x, w in POINTS]


def fine(turn):
    """Points along something that turns: a fresh set for each quarter."""
    return steps(max(1, int(abs(turn) / (PI / 2) + D("0.99"))))


# ---- curves, and the faces they sweep -------------------------------------------------------------

class Line:
    turn = 0

    def __init__(self, a, b):
        self.a, self.b = a, b

    def at(self, u):
        return add(times(self.a, 1 - u), self.b, u), less(self.b, self.a)

    def map(self, f):
        return Line(f(self.a), f(self.b))


class Arc:
    """From a, about a centre and a unit axis, through a signed angle."""

    def __init__(self, a, centre, axis, turn):
        self.a, self.centre, self.axis, self.turn = a, centre, axis, turn
        self.b = self.at(D1)[0]

    def at(self, u):
        arm = less(self.a, self.centre)
        rise = times(self.axis, dot(arm, self.axis))
        x = less(arm, rise)
        y = cross(self.axis, x)
        s, c = sincos(self.turn * u)
        return add(add(add(self.centre, rise), x, c), y, s), times(add(times(y, c), x, -s), self.turn)

    def map(self, f):
        centre = f(self.centre)
        return Arc(f(self.a), centre, less(f(add(self.centre, self.axis)), centre), self.turn)


class Moving:
    """One curve carried straight onto another."""

    def __init__(self, first, last):
        self.first, self.last = first, last

    def spots(self):
        for u, w in fine(max(abs(self.first.turn), abs(self.last.turn))):
            (p, dp), (q, dq) = self.first.at(u), self.last.at(u)
            for v, k in steps(1):
                yield add(times(p, 1 - v), q, v), add(times(dp, 1 - v), dq, v), less(q, p), w * k


class Turning:
    """A curve turned with an arc, or carried along it facing as it did."""

    def __init__(self, curve, path, fixed):
        self.curve, self.path, self.fixed = curve, path, fixed

    def spots(self):
        path = self.path
        row = [(self.curve.at(u), w) for u, w in fine(self.curve.turn)]
        for v, k in fine(path.turn):
            s, c = sincos(path.turn * v)
            along, pace = path.at(v)
            for (p, dp), w in row:
                if self.fixed:
                    yield add(less(p, path.a), along), dp, pace, w * k
                    continue
                spin = lambda x: add(add(times(x, c), cross(path.axis, x), s), path.axis, dot(path.axis, x) * (1 - c))
                arm = spin(less(p, path.centre))
                yield add(path.centre, arm), spin(dp), times(cross(path.axis, arm), path.turn), w * k


def skin(body, spots, facing=None, sign=1):
    """Adds the piece of skin the spots cover. It faces du x dv, or the other way when sign is -1."""
    for p, du, dv, w in spots:
        n = times(cross(du, dv), w * sign)
        k = dot(p, n)
        body.v += k / 3
        body.area += dot(n, facing) if facing else size(n)
        for i in AXES:
            body.m[i] += p[i] * k / 4
            for j in AXES:
                body.s[i][j] += p[i] * p[j] * k / 5


def join(body, other):
    body.v, body.m, body.area = body.v + other.v, add(body.m, other.m), body.area + other.area
    body.s = [add(a, b) for a, b in zip(body.s, other.s)]


def normal(ring):
    """The way a flat outline faces: counter-clockwise seen from there."""
    total = [D0] * 3
    for c in ring:
        total = add(total, cross(less(c.a, ring[0].a), less(c.b, ring[0].a)))
        if c.turn:
            arm = less(c.a, c.centre)
            total = add(total, c.axis, dot(arm, arm) * (c.turn - sincos(c.turn)[0]))
    return unit(total)


def cap(body, ring, facing):
    """A flat end: the corners in a fan, then the slice between each arc and its chord."""
    corners = [c.a for c in ring]
    if len(corners) > 2:
        join(body, flat([corners if dot(normal(ring), facing) > 0 else corners[::-1]]))
    for c in ring:
        if not c.turn:
            continue
        chord, spots = Line(c.a, c.b), []
        for v, k in fine(c.turn):
            (p, dp), (q, dq) = c.at(v), chord.at(v)
            spots += [(add(q, less(p, q), u), less(p, q), add(dq, less(dp, dq), u), w * k) for u, w in steps(1)]
        skin(body, spots, facing, 1 if dot(normal(ring), facing) > 0 else -1)


def solid(rings, bands, closed=False):
    """rings: outlines counter-clockwise about the way they travel; bands: the pieces of skin between them."""
    body = Body()
    if not closed:
        cap(body, rings[0], times(normal(rings[0]), -1))
        cap(body, rings[-1], normal(rings[-1]))
    for piece in bands:
        skin(body, piece.spots())
    return body


# ---- outlines and paths, from thousandths ---------------------------------------------------------

def leg(a, b, bulge):
    if not bulge:
        return Line(a, b)
    bulge = D(bulge)
    half = times(less(b, a), D("0.5"))
    return Arc(a, add(add(a, half), cross(UP, half), (1 - bulge * bulge) / (2 * bulge)), UP, 4 * atan2(bulge, D1))


def legs_of(shape):
    """A drawn shape as curves: ("PATH", closed, [(x, y, z, bulge)]) or ("CIRCLE", x, y, z, radius)."""
    if shape[0] == "CIRCLE":
        x, y, z, r = (D(v) / 1000 for v in shape[1:])
        return [Arc([x + r * k, y, z], [x, y, z], UP, PI) for k in (1, -1)]
    p = [[D(v) / 1000 for v in c[:3]] for c in shape[2]]
    return [leg(a, b, c[3]) for a, b, c in zip(p, p[1:] + (p[:1] if shape[1] else []), shape[2])]


def is_circle(ring):
    return len(ring) == 2 and ring[0].turn == PI


def middle(ring):
    if is_circle(ring):
        return ring[0].centre
    return times([sum(c.a[i] for c in ring) for i in AXES], D1 / len(ring))


def placed(ring, spot, way):
    """The flat outline at the start of a path: its middle on the path, turned the short way to face along it."""
    base = middle(ring)
    axis, c = cross(UP, way), way[2]
    if c < 0 and size(axis) == 0:
        spin = lambda v: [v[0], -v[1], -v[2]]
    else:
        spin = lambda v: add(add(v, cross(axis, v)), cross(axis, cross(axis, v)), 1 / (1 + c))
    return [p.map(lambda v: add(spot, spin(less(v, base)))) for p in ring]


def way(piece, u):
    return unit(piece.at(u)[1])


def bends(a, b):
    return size(cross(way(a, D1), way(b, D0))) > D("1e-25")


def cut(ring, along, spot, facing):
    """Each straight edge slid along the leg onto a plane."""
    slide = lambda v: add(v, along, dot(less(spot, v), facing) / dot(along, facing))
    return [p if p.turn else p.map(slide) for p in ring]


def swept(ring, path, align=True, closed=False):
    """path: Lines and Arcs, end to end. Legs that meet at a corner are both straight."""
    base = middle(ring)
    first = path[0]
    ring = placed(ring, first.a, way(first, D0)) if align else [p.map(lambda v: add(first.a, less(v, base))) for p in ring]
    if closed and bends(path[-1], first):
        ring = cut(ring, way(first, D0), first.a, add(way(path[-1], D1), way(first, D0)))
    rings, bands = [ring], []
    for k, piece in enumerate(path):
        after = path[(k + 1) % len(path)] if closed or k + 1 < len(path) else None
        if piece.turn:
            bands += [Turning(p, piece, not align) for p in ring]
        if piece.turn and align:
            ring = [p.map(lambda v: Arc(v, piece.centre, piece.axis, piece.turn).b) for p in ring]
        else:
            last = [p.map(lambda v: add(v, less(piece.b, piece.a))) for p in ring]
            if not piece.turn:
                if align:
                    here = way(piece, D0)
                    last = cut(last, here, piece.b, add(here, way(after, D0)) if after and bends(piece, after) else here)
                bands += [Moving(p, q) for p, q in zip(ring, last)]
            ring = last
        rings.append(ring)
    return solid(rings, bands, closed)


def lofted(rings):
    return solid(rings, [Moving(p, q) for a, b in zip(rings, rings[1:]) for p, q in zip(a, b)])


# ---- walls ----------------------------------------------------------------------------------------

def beside(piece, t):
    """A leg moved to its left."""
    a, b = (add(piece.at(u)[0], cross(UP, way(piece, u)), t) for u in (D0, D1))
    return Arc(a, piece.centre, UP, piece.turn) if piece.turn else Line(a, b)


def meet(p, q, close):
    """Where two rails cross, nearest a place."""
    if not p.turn and not q.turn:
        d, e = less(p.b, p.a), less(q.b, q.a)
        return add(p.a, d, cross(less(q.a, p.a), e)[2] / cross(d, e)[2])
    if p.turn and q.turn:
        r, s = (size(less(c.a, c.centre)) for c in (p, q))
        d = less(q.centre, p.centre)
        far = size(d)
        k = (r * r - s * s + far * far) / (2 * far)
        base, along, h = add(p.centre, d, k / far), cross(UP, unit(d)), (r * r - k * k).sqrt()
    else:
        line, arc = (q, p) if p.turn else (p, q)
        along = way(line, D0)
        base = add(line.a, along, dot(less(arc.centre, line.a), along))
        h = (size(less(arc.a, arc.centre)) ** 2 - size(less(base, arc.centre)) ** 2).sqrt()
    return min((add(base, along, k) for k in (h, -h)), key=lambda v: size(less(v, close)))


def rails(path, width, side, closed):
    """The wall's left and right edges in plan."""
    width, both = D(width) / 1000, []
    for t in {"L": (0, -1), "C": (D("0.5"), D("-0.5")), "R": (1, 0)}[side]:
        moved = [beside(piece, t * width) for piece in path]
        ends = [r.a for r in moved] + [moved[-1].b]
        for k in range(len(ends)):
            p, q = k - 1 if k else len(path) - 1, k % len(path)
            if (closed or 0 < k < len(path)) and size(cross(way(path[p], D1), way(path[q], D0))) > D("1e-9"):
                ends[k] = meet(moved[p], moved[q], path[q].a)
        rail = []
        for r, a, b in zip(moved, ends, ends[1:]):
            if not r.turn:
                rail.append(Line(a, b))
                continue
            u, v = less(a, r.centre), less(b, r.centre)
            turn = atan2(cross(u, v)[2], dot(u, v))
            while (turn <= 0) if r.turn > 0 else (turn >= 0):
                turn += 2 * PI if r.turn > 0 else -2 * PI
            rail.append(Arc(a, r.centre, UP, turn))
        both.append(rail)
    return both


def wall(path, width, height, side, closed=False):
    left_right, up = rails(path, width, side, closed), [D0, D0, D(height) / 1000]
    body = Body()
    raised = lambda c: Arc(add(c.a, up), add(c.centre, up), UP, c.turn) if c.turn else Line(add(c.a, up), add(c.b, up))
    for left, right in zip(*left_right):
        skin(body, Moving(raised(left), raised(right)).spots(), UP, -1)
        skin(body, Moving(left, right).spots(), times(UP, -1))
        skin(body, Moving(left, raised(left)).spots(), None, -1)
        skin(body, Moving(right, raised(right)).spots())
    if not closed:
        for left, right in ((left_right[0][0].a, left_right[1][0].a), (left_right[1][-1].b, left_right[0][-1].b)):
            join(body, flat([[left, right, add(right, up), add(left, up)]]))
    return body


def tangent(before, end):
    """The arc that leaves a leg straight on and ends at a point."""
    on = way(before, D1)
    left, d = cross(UP, on), less(end, before.b)
    return Arc(before.b, add(before.b, left, dot(d, d) / (2 * dot(d, left))), UP, 2 * atan2(dot(d, left), dot(d, on)))


# ---- the same in AutoCAD --------------------------------------------------------------------------

def text(v):
    return format(D(v).quantize(D("1e-13")), "f")


def spot(p):
    return '"_non" "*%s"' % ",".join(map(text, p))


def draw_ring(ring, name):
    """AutoLISP that draws a flat outline standing where it is."""
    n, base = normal(ring), middle(ring)
    x = unit(less(ring[0].a, base))
    y = cross(n, x)
    local = lambda v: '"_non" "%s,%s"' % (text(dot(less(v, base), x)), text(dot(less(v, base), y)))
    lines = ['(command "_.UCS" "_W")(command "_.UCS" "_3" %s %s %s)' % (spot(base), spot(add(base, x)), spot(add(base, y)))]
    if is_circle(ring):
        lines.append('(command "_.CIRCLE" "_non" "0,0" "%s")' % text(size(less(ring[0].a, base))))
    else:
        words = [local(ring[0].a)]
        for p in ring[:-1]:
            words.append('"_A" "_S" %s %s "_L"' % (local(p.at(D("0.5"))[0]), local(p.b)) if p.turn else local(p.b))
        last = ring[-1]
        words.append('"_A" "_S" %s %s ""' % (local(last.at(D("0.5"))[0]), local(last.b)) if last.turn else '"_C"')
        lines.append('(command "_.PLINE" %s)' % " ".join(words))
    return lines + ['(setq %s (entlast))(command "_.UCS" "_W")' % name]


def draw_path(shape):
    if shape[0] == "CIRCLE":
        x, y, z, r = (D(v) / 1000 for v in shape[1:])
        return ['(command "_.CIRCLE" %s "%s")(setq P (entlast))' % (spot([x, y, z]), text(r))]
    closed, corners = shape[1], [([D(v) / 1000 for v in c[:3]], c[3]) for c in shape[2]]
    if any(b for _, b in corners):
        return ["(entmake '((0 . \"LWPOLYLINE\") (100 . \"AcDbEntity\") (100 . \"AcDbPolyline\") (90 . %d) (70 . %d) (38 . %s) %s))(setq P (entlast))" % (
            len(corners), closed, text(corners[0][0][2]), " ".join("(10 %s %s) (42 . %s)" % (text(p[0]), text(p[1]), text(b)) for p, b in corners))]
    if len(corners) == 2:
        return ['(command "_.LINE" %s %s "")(setq P (entlast))' % tuple(spot(p) for p, _ in corners)]
    return ['(command "_.3DPOLY" %s "%s")(setq P (entlast))' % (" ".join(spot(p) for p, _ in corners), "_C" if closed else "")]


# ---- cases ----------------------------------------------------------------------------------------

class Case(solids.Case):
    """draw: the shapes; lines: the command line; lisp: the same solid in AutoCAD."""

    def __init__(self, origin, draw=()):
        super().__init__(origin)
        self.draw, self.lisp = list(draw), []


def polygon(rng, scale=1000):
    n, start, spots = rng.randint(3, 7), rng.random(), []
    for k in range(n):
        s, c = sincos(2 * PI * D(str(round((k + start + 0.4 * rng.random()) / n, 6))))
        r = D(rng.randint(scale, 4 * scale))
        spots.append((10 * round(r * c / 10), 10 * round(r * s / 10), 0))
    return spots


def shape(corners, dx, dy, z=0):
    return ("PATH", 1, [(x + dx, y + dy, z, b) for x, y, b in corners])


def sweep(origin, ring, path, align=True):
    """ring and path: the shapes as drawn."""
    case, closed = Case(origin, [ring, path]), path[0] == "CIRCLE" or bool(path[1])
    case.do(*(["*PICK 0 1", "SWEEP"] if align else ["*PICK", "SWEEP", "A N", "*PICK 0 1", ""]))
    legs, flat_ring = legs_of(path), legs_of(ring)
    case.bodies = [swept(flat_ring, legs, align, closed)]
    base, start = middle(flat_ring), legs[0].a
    there = placed(flat_ring, start, way(legs[0], D0)) if align else [p.map(lambda v: add(start, less(v, base))) for p in flat_ring]
    case.lisp = draw_ring(there, "R") + draw_path(path) + ['(command "_.SWEEP" R "" %s"_B" %s P)' % ("" if align else '"_A" "_N" ', spot(start))]
    if origin[0] and closed and not any(leg.turn for leg in legs):
        case.lisp = []  # AutoCAD cannot close a ring of corners this far from 0,0
    return case


QUARTER = sincos(PI / 8)[0] / sincos(PI / 8)[1]  # the bulge of a quarter turn


def cases():
    rng = random.Random(19081)
    places = [((0, 0), (0, 0, 0)), ((0, 0), (12345, -67890, 4321)), ((3400000, 2100000), (3403776123, 2106543210, 812345)),
              ((13400000, 7100000), (13399723050, 7100877844, -45678))]
    vary = lambda at, d: tuple(a + rng.randint(-d, d) for a in at)
    slot = [(-3000, -1000, 0), (3000, -1000, D(1)), (3000, 1000, 0), (-3000, 1000, D(1))]
    corners_of = lambda at: shape(polygon(rng), at[0] + 25000, at[1] - 7000)

    def ring_of(i, at):
        if i % 3 == 0:
            return corners_of(at)
        return ("CIRCLE", at[0] + 30000, at[1] - 20000, 0, rng.randint(300, 4000)) if i % 3 == 1 else shape(slot, at[0] - 9000, at[1])

    for i in range(18):  # straight: any way in space, straight up, straight down, level and nearly straight up
        origin, at = places[i % 4]
        a = vary(at, 9000)
        b = [vary(a, 60000), (a[0], a[1], a[2] + 25000), (a[0], a[1], a[2] - 25000), (a[0] + 40000, a[1], a[2]),
             (a[0] + 30, a[1] - 20, a[2] + 90000), (a[0] - 25000, a[1] - 25000, a[2])][i % 6]
        yield sweep(origin, ring_of(i // 6 + i, at), ("PATH", 0, [(*a, 0), (*b, 0)]))
    for i in range(12):  # corners in space, and level rings with corners
        origin, at = places[i % 4]
        closed = i % 3 == 2
        legs = [(0, 0, 0)]
        for k in range(rng.randint(2, 4)):
            step = (-1) ** k * rng.randint(2000, 25000), rng.randint(20000, 40000), rng.randint(-15000, 15000)
            legs.append(tuple(a + b for a, b in zip(legs[-1], step)))
        if closed:
            legs = [(0, 0, 0), (40000, 3000, 0), (47000, 38000, 0), (-6000, 31000, 0)][: 3 + i % 2]
        yield sweep(origin, corners_of(at), ("PATH", int(closed), [(*(a + b for a, b in zip(p, at)), 0) for p in legs]))
    for i, (count, bend) in enumerate([(40, 60), (40, 200), (120, 70), (40, 75), (12, 5)]):
        # a long curve staked as short straights: each bends too little to see, together a great deal (seconds of arc)
        origin, at = places[i % 4]
        legs = [at]
        for k in range(count):
            s, c = sincos(D(k * bend) / 3600 * PI / 180)
            legs.append((legs[-1][0] + round(10000 * c), legs[-1][1] + round(10000 * s), at[2]))
        yield sweep(origin, corners_of(at), ("PATH", 0, [(*p, 0) for p in legs]))
    for i in range(18):  # arcs, full circles, and arcs between straights
        origin, at = places[i % 4]
        ring, r, side = ring_of(i // 6 + i, at), rng.randint(9000, 60000), 1 if i % 4 < 2 else -1
        x, y, z = at
        path = [
            ("PATH", 0, [(x, y, z, D(rng.randint(200000, 900000)) / 1000000 * side), (x + rng.randint(20000, 50000), y + rng.randint(-9000, 9000), z, 0)]),
            ("PATH", 0, [(x, y, z, QUARTER), (x + r, y + r, z, 0), (x + r, y + r + 20000, z, 0)]),
            ("PATH", 0, [(x, y, z, 0), (x + 30000, y, z, side * QUARTER), (x + 30000 + r, y + side * r, z, 0), (x + 30000 + r, y + side * (r + 12000), z, 0)]),
            ("PATH", 1, [(x, y, z, 0), (x + 30000, y, z, D(1)), (x + 30000, y + 2 * r, z, 0), (x, y + 2 * r, z, D(1))]),
            ("CIRCLE", x, y, z, r),
            ("PATH", 0, [(x, y, z, D(1)), (x + 2 * r, y, z, D(-1)), (x + 5 * r, y, z, 0)]),
        ][i % 6]
        yield sweep(origin, ring, path)
    for i in range(8):  # A N: the outline is carried without turning
        origin, at = places[i % 4]
        yield sweep(origin, ring_of(i, at), ("PATH", 0, [(*at, 0), (*vary((at[0], at[1], at[2] + 40000), 20000), 0)]), False)
    for i in range(24):  # lofts through two, three and four outlines
        origin, at = places[i % 4]
        case, base, z = Case(origin), polygon(rng, 6000), at[2]
        for k in range(2 + i % 3):
            apart = 0 if i % 12 == 0 else 5000
            dx, dy = at[0] + rng.randint(-apart, apart), at[1] + rng.randint(-apart, apart)
            if i % 4 == 0:
                case.draw.append(("CIRCLE", dx, dy, z, rng.randint(2000, 20000)))
            elif i % 4 == 1:  # the same outline, larger or smaller: flat sides
                f = rng.randint(4, 15)
                case.draw.append(shape([(x * f // 10, y * f // 10, 0) for x, y, _ in base], dx, dy, z))
            elif i % 4 == 2:  # corners pulled about: the sides twist
                case.draw.append(shape([(x + rng.randint(-1500, 1500), y + rng.randint(-1500, 1500), 0) for x, y, _ in base], dx, dy, z))
            else:
                l, w = rng.randint(3000, 12000), rng.randint(1000, 6000)
                case.draw.append(shape([(-l, -w, 0), (l, -w, D(1)), (l, w, 0), (-l, w, D(1))], dx, dy, z))
            z += rng.randint(4000, 20000)
        rings = [legs_of(s) for s in case.draw]
        case.do("*PICK " + " ".join(str(k) for k in range(len(rings))), "LOFT").bodies = [lofted(rings)]
        case.lisp = [line for k, ring in enumerate(rings) for line in draw_ring(ring, "R%d" % k)]
        case.lisp.append('(setvar "LOFTNORMALS" 0)(command "_.LOFT" %s "" "_C")(while (> (getvar "CMDACTIVE") 0) (command ""))' % " ".join("R%d" % k for k in range(len(rings))))
        yield case
    settings = lambda i: ("LCR"[i % 3], rng.randint(200, 3000), rng.randint(2000, 12000))
    for i in range(24):  # walls, typed: straight runs, arcs that leave a run straight on, and rings
        origin, at = places[i % 4]
        side, w, h = settings(i)
        kind = i // 3 % 4
        spots, path, words = [at], [], [solids.point(at)]
        for k in range(1 if i < 3 else 3):
            step = [(rng.randint(15000, 30000), rng.randint(-6000, 6000)), (rng.randint(5000, 9000), rng.randint(15000, 30000)),
                    (-rng.randint(15000, 24000), rng.randint(3000, 6000))][k]
            spots.append((spots[-1][0] + step[0], spots[-1][1] + step[1], at[2]))
            a, b = ([D(v) / 1000 for v in p] for p in spots[-2:])
            curved = kind == 1 and k == 1 or kind == 2 and k > 0
            if k and curved != bool(path[-1].turn):
                words.append("A" if curved else "L")
            words.append(solids.point(spots[-1]))
            path.append(tangent(path[-1], b) if curved else Line(a, b))
        closed = kind == 3
        if closed:
            path.append(Line(path[-1].b, path[0].a))
        case = Case(origin)
        case.do("POLYSOLID", "H " + solids.typed(h), "W " + solids.typed(w), "J " + side, *words, "C" if closed else "")
        case.wall = path, w, h, side, closed
        case.bodies = [wall(*case.wall)]
        flat_words = ['"_%s"' % v if v in "AL" else '"_non" "%s,%s"' % tuple(text(D(a) - D(b) / 1000) for a, b in zip(v.split(","), at[:2])) for v in words]
        case.lisp = ['(command "_.UCS" "_W")(command "_.UCS" "_O" %s)' % spot([D(v) / 1000 for v in at]), '(command "_.POLYSOLID" "_H" "%s" "_W" "%s" "_J" "_%s" %s "%s")' % (solids.typed(h), solids.typed(w), side, " ".join(flat_words), "_C" if closed else ""), '(command "_.UCS" "_W")'] if not (closed and origin[0]) else []
        yield case
    for i in range(18):  # walls along something drawn
        origin, (x, y, z) = places[i % 4]
        side, w, h = settings(i // 6)
        path = [
            ("PATH", 0, [(x, y, z, D(rng.randint(-600000, 600000)) / 1000000), (x + 30000, y + 9000, z, D(rng.randint(100000, 600000)) / 1000000), (x + 26000, y + 40000, z, 0)]),
            ("PATH", 1, [(x, y, z, D("0.2")), (x + 40000, y - 3000, z, 0), (x + 37000, y + 30000, z, D("-0.1")), (x - 4000, y + 28000, z, 0)]),
            ("PATH", 0, [(x, y, z, 0), (x + 31000, y + 12000, z, 0)]),
            ("CIRCLE", x, y, z, rng.randint(9000, 30000)),
            ("PATH", 0, [(x, y, z, D("0.7")), (x + 31000, y + 12000, z, 0)]),
            ("PATH", 0, [(x, y, z, 0), (x + 31000, y + 12000, z, D("-0.3")), (x + 60000, y - 12000, z, 0)]),
        ][i % 6]
        touch = (x + path[4], y) if path[0] == "CIRCLE" else path[2][1][:2]
        closed = path[0] == "CIRCLE" or bool(path[1])
        case = Case(origin, [path])
        case.do("POLYSOLID", "H " + solids.typed(h), "W " + solids.typed(w), "J " + side, "O", "*TOUCH %d %d" % touch)
        case.wall = legs_of(path), w, h, side, closed
        case.bodies = [wall(*case.wall)]
        case.lisp = draw_path(path) + ['(command "_.POLYSOLID" "_H" "%s" "_W" "%s" "_J" "_%s" "_O" P)' % (solids.typed(h), solids.typed(w), side)]
        if origin[0] and path[1] == 1:
            case.lisp = []
        yield case
    for i in range(8):  # A N along arcs: an outline standing up, carried round without turning
        origin, (x, y, z) = places[i % 4]
        ring = [(x + 5000, y + e, z + h, 0) for e, h, _ in polygon(rng)]  # counter-clockwise seen from +X
        legs = [(x, y, z, D(rng.randint(-250000, 250000)) / 1000000), (x + 40000, y + rng.randint(-8000, 8000), z, 0)]
        if i % 2:
            legs[1:] = [(x + 30000, y, z, 0), (x + 45000, y + 3000, z, D("0.15")), (x + 70000, y + 9000, z, 0)]
            legs[0] = (*legs[0][:3], D(0))
        yield sweep(origin, ("PATH", 1, ring), ("PATH", 0, legs), False)


def lisp():
    print('(setvar "CMDECHO" 0)(setvar "FILEDIA" 0)(setvar "LUNITS" 2)(setvar "LUPREC" 8)(setvar "OSMODE" 0)(setvar "DELOBJ" 0)')
    print("(defun say (n / s i) (setq s (ssget \"_X\" '((0 . \"3DSOLID\"))) i 0) (princ (strcat \"\nCASE \" (itoa n) \"\n\"))"
          ' (if s (repeat (sslength s) (command "_.MASSPROP" (ssname s i) "") (while (> (getvar "CMDACTIVE") 0) (command "_N"))'
          ' (command "_.AREA" "_O" (ssname s i)) (princ (strcat "\nSkin: " (rtos (getvar "AREA") 2 12) "\n")) (setq i (1+ i)))))')
    for number, case in enumerate(cases()):
        print('(if (setq s (ssget "_X")) (command "_.ERASE" s ""))')
        for line in case.lisp:
            print(line)
        print('(repeat 3 (if (> (getvar "CMDACTIVE") 0) (command "")))(say %d)' % number)


if __name__ == "__main__":
    if sys.argv[1:] == ["lisp"]:
        lisp()
        sys.exit()
    every = list(cases())
    print("// Written by HandMathSweeps.py. Do not edit.")
    for case in every:
        print("CASE(%d, %d)" % case.origin)
        for drawn in case.draw:
            if drawn[0] == "CIRCLE":
                print("ROUND(%d, %d, %d, %d)" % drawn[1:])
                continue
            print("SHAPE(%d)" % drawn[1])
            for x, y, z, b in drawn[2]:
                print("POINT(%d, %d, %d, %s)" % (x, y, z, out(D(b))))
        for line in case.lines:
            print('TYPE("%s")' % line)
        for body in case.bodies:
            c = body.centroid()
            print("SOLID(%s, %s, %s)" % (out(body.v), out(body.area), ", ".join(map(out, c))))
            print("MOMENTS(%s)" % ", ".join(map(out, body.moved([-v for v in c]).inertia())))
            print("MOMENTS(%s)" % ", ".join(map(out, body.inertia())))
    solids.referee(every)
