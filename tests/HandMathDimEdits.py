"""Writes HandMathDimEdits.inc: what a dimension reads after it is moved, turned, scaled, mirrored and stretched (issue #1908).

Worked in 60-digit decimals from the measured points alone. STRETCH follows AutoCAD 2025: each measured point in the
box moves, and the dimension line goes on through the spot it went through, which moves too when either end of the
line is in the box. `lisp` prints the same edits for AutoCAD; its answers are kept in HandMathDimEditsAutoCAD.txt and
every run is held to them.
Run: python tests/HandMathDimEdits.py > tests/HandMathDimEdits.inc
"""
import pathlib
import random
import sys
from decimal import Decimal as D

from HandMathAreas import out
from HandMathCourses import PI
from HandMathTraverses import atan2, sincos

K = D(1000)


def typed(v):
    return "%s%d.%03d" % ("-" if v < 0 else "", abs(v) // 1000, abs(v) % 1000)


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1]


def less(a, b):
    return (a[0] - b[0], a[1] - b[1])


def unit(v):
    size = dot(v, v).sqrt()
    return (v[0] / size, v[1] / size)


class Dim:
    """kind A (aligned), L (linear, along `axis`) or V (angular at `vertex`); `spot` is on the dimension line."""

    def __init__(self, kind, a, b, spot, axis=None, vertex=None):
        self.kind, self.a, self.b, self.axis, self.vertex = kind, a, b, axis, vertex
        self.spot = spot
        self.wide = self.bent = self.unsure = False
        if kind != "V":
            self.spot = self.feet()[1]
        else:
            self.take_side()

    def along(self):
        return self.axis if self.kind == "L" else unit(less(self.b, self.a))

    def feet(self):
        """Where the lines up from the two points meet the dimension line."""
        x, y = self.along()
        n = (-y, x)
        return [(p[0] + n[0] * dot(less(self.spot, p), n), p[1] + n[1] * dot(less(self.spot, p), n)) for p in (self.a, self.b)]

    def turn(self, p, q):
        """Counterclockwise from one spot to another about the vertex, 0 to 360."""
        p, q = less(p, self.vertex), less(q, self.vertex)
        return atan2(p[0] * q[1] - p[1] * q[0], dot(p, q)) * 180 / PI % 360

    def arms(self):
        """The two arms so that counterclockwise from the first to the second is under 180, and that angle."""
        whole = self.turn(self.a, self.b)
        whole += 360 if whole < 0 else 0
        return (self.a, self.b, whole) if whole < 180 else (self.b, self.a, 360 - whole)

    def take_side(self):
        """An angle is measured on the side of its arms that the arc's spot is on, so it can be over 180."""
        first, _, size = self.arms()
        at = self.turn(first, self.spot)
        self.wide = (at + 360 if at < 0 else at) > size

    def on_arc(self, share):
        """A spot on an angular dimension's arc, this share of the way round counterclockwise."""
        p = less(self.arms()[1 if self.wide else 0], self.vertex)
        s, co = sincos(self.reads() * share * PI / 180)
        p, r = unit(p), self.radius()
        return (self.vertex[0] + r * (p[0] * co - p[1] * s), self.vertex[1] + r * (p[0] * s + p[1] * co))

    def reads(self):
        if self.kind == "V":
            size = self.arms()[2]
            return 360 - size if self.wide else size
        return abs(dot(less(self.b, self.a), self.along()))

    def radius(self):
        out_to = less(self.spot, self.vertex)
        return dot(out_to, out_to).sqrt()

    def carry(self, point, way):
        self.a, self.b, self.spot = point(self.a), point(self.b), point(self.spot)
        if self.axis:
            self.axis = way(self.axis)
        if self.vertex:
            self.vertex = point(self.vertex)

    def stretch(self, box, d):
        inside = lambda p: box[0] <= p[0] <= box[1] and box[2] <= p[1] <= box[3]
        go = lambda p: (p[0] + d[0], p[1] + d[1]) if inside(p) else p
        if self.kind == "V":
            # AutoCAD holds the arc by a spot a third or two thirds of the way round, without saying which; GoSurvey
            # holds it by the middle. Only stretches that read the same whichever is held are in the key.
            held = [go(self.on_arc(D(k) / 6)) for k in (2, 4, 3)]
            self.a, self.b, self.vertex = go(self.a), go(self.b), go(self.vertex)
            sides = set()
            for self.spot in held:
                self.take_side()
                sides.add(self.wide)
            self.unsure = self.unsure or len(sides) > 1
            self.bent = True
            return
        feet = self.feet()
        self.spot = (feet[1][0] + d[0], feet[1][1] + d[1]) if any(map(inside, feet)) else feet[1]
        self.a, self.b = go(self.a), go(self.b)
        self.spot = self.feet()[1]


def cases():
    rng = random.Random(1908)
    made = 0
    while made < 240:
        origin = ((0, 0), (0, 0), (3403776123, 2106543210), (13399723050, 7100877844))[made % 4]
        kind = "ALV"[made // 4 % 3]
        near = lambda reach: tuple(o + rng.randint(-reach, reach) for o in origin)
        ft = lambda p: (D(p[0]) / K, D(p[1]) / K)
        a, b, c, v = near(90000), near(90000), near(90000), near(90000)
        axis = None
        if kind == "L":
            axis = (D(1), D(0)) if made % 8 < 4 else (D(0), D(1))
            # Well above or beside both points, so that where the third point goes picks the way it measures.
            c = (origin[0] + rng.randint(-5000, 5000), origin[1] + rng.choice((-1, 1)) * rng.randint(120000, 160000))
            if axis[1]:
                c = (origin[0] + rng.choice((-1, 1)) * rng.randint(120000, 160000), origin[1] + rng.randint(-5000, 5000))
        if kind == "V":
            c = tuple((a[i] + b[i]) // 2 for i in (0, 1))
            if made % 8 >= 4:
                c = tuple(2 * v[i] - c[i] for i in (0, 1))
        dim = Dim(kind, ft(a), ft(b), ft(c), axis, ft(v) if kind == "V" else None)
        good = lambda: not dim.unsure and 20 < (dim.arms()[2] if kind == "V" else dim.reads()) < (160 if kind == "V" else 100000) and dot(less(dim.a, dim.b), less(dim.a, dim.b)) > 400 and (
            kind != "V" or min(dot(less(p, dim.vertex), less(p, dim.vertex)) for p in (dim.a, dim.b, dim.spot)) > 400)
        if not good():
            continue
        steps, fine = [], True
        for _ in range(1 + made % 3):
            op = rng.choice(("MOVE", "ROTATE", "SCALE", "MIRROR", "STRETCH", "STRETCH", "STRETCH"))
            p, q = near(150000), near(150000)
            if op == "MOVE":
                d = less(ft(q), ft(p))
                dim.carry(lambda t: (t[0] + d[0], t[1] + d[1]), lambda t: t)
                steps.append((op, p, q))
            elif op == "ROTATE":
                turn = rng.choice((90, 45, 180, 0)) * 10000 + rng.choice((0, rng.randint(1, 1790000)))
                s, co = sincos(-D(turn) / 10000 * PI / 180)
                way = lambda t: (t[0] * co - t[1] * s, t[0] * s + t[1] * co)
                b0 = ft(p)
                dim.carry(lambda t: tuple(x + y for x, y in zip(way(less(t, b0)), b0)), way)
                steps.append((op, p, turn))
            elif op == "SCALE":
                f = rng.choice((500, 2000, rng.randint(200, 3000)))
                b0 = ft(p)
                dim.carry(lambda t: tuple(b0[i] + (t[i] - b0[i]) * f / K for i in (0, 1)), lambda t: t)
                steps.append((op, p, f))
            elif op == "MIRROR":
                if max(abs(p[i] - q[i]) for i in (0, 1)) < 50000:
                    fine = False
                    break
                u, b0 = unit(less(ft(q), ft(p))), ft(p)
                way = lambda t: tuple(2 * u[i] * dot(t, u) - t[i] for i in (0, 1))
                dim.carry(lambda t: tuple(x + y for x, y in zip(way(less(t, b0)), b0)), way)
                steps.append((op, p, q))
            else:
                feet = dim.feet() if kind != "V" else []
                ends = [dim.a, dim.b] + feet + ([dim.vertex] if kind == "V" else [])
                about = [rng.choice(ends)]
                if rng.random() < 0.3:
                    about.append(rng.choice(ends))
                edge = lambda side, i: int(side(t[i] for t in about) * K) + (1 if side is max else -1) * rng.randint(700, 4000)
                box = (edge(min, 0), edge(max, 0), edge(min, 1), edge(max, 1))
                exact = tuple(D(t) / K for t in box)
                # The text is put a little differently in each program, so no box comes near it.
                middle = tuple((x + y) / 2 for x, y in zip(*feet)) if feet else None
                everything = all(exact[0] <= t[0] <= exact[1] and exact[2] <= t[1] <= exact[3] for t in ends)
                if middle and not everything and exact[0] - 12 < middle[0] < exact[1] + 12 and exact[2] - 12 < middle[1] < exact[3] + 12:
                    fine = False
                    break
                d = (rng.randint(-40000, 40000), rng.randint(-40000, 40000))
                dim.stretch(exact, ft(d))
                steps.append((op, box, d))
            if not good():
                fine = False
                break
        if fine:
            made += 1
            yield kind, a, b, c, v, steps, dim


def lisp():
    print("""(setvar "OSMODE" 0)(setvar "CMDECHO" 0)(setvar "DIMASSOC" 1)(setvar "ANGDIR" 0)
(defun f (e c) (cdr (assoc c (entget e))))
(defun wipe ( / x) (while (setq x (entlast)) (entdel x)) (princ))""")
    pt = lambda p: '"%s,%s"' % (typed(p[0]), typed(p[1]))
    for i, (kind, a, b, c, v, steps, dim) in enumerate(cases()):
        print('(command "_.ZOOM" "_C" %s "900")' % pt(a))
        if kind == "V":
            print('(command "_.DIMANGULAR" "" %s %s %s %s)' % (pt(v), pt(a), pt(b), pt(c)))
        elif kind == "A":
            print('(command "_.DIMALIGNED" %s %s %s)' % (pt(a), pt(b), pt(c)))
        else:
            print('(command "_.DIMLINEAR" %s %s "%s" %s)' % (pt(a), pt(b), "_V" if i % 8 >= 4 else "_H", pt(c)))
        print("(setq e (entlast))")
        for op, p, q in steps:
            if op == "MOVE":
                print('(command "_.MOVE" e "" %s %s)' % (pt(p), pt(q)))
            elif op == "ROTATE":
                print('(command "_.ROTATE" e "" %s "%s")' % (pt(p), D(-q) / 10000))
            elif op == "SCALE":
                print('(command "_.SCALE" e "" %s "%s")' % (pt(p), D(q) / K))
            elif op == "MIRROR":
                print('(command "_.MIRROR" e "" %s %s "_Y")(setq e (entlast))' % (pt(p), pt(q)))
            else:
                # AutoCAD's box snaps to the pixels of the screen, so the box has to fill it.
                size = max(p[1] - p[0], p[3] - p[2])
                print('(command "_.ZOOM" "_C" %s "%s")' % (pt(((p[0] + p[1]) // 2, (p[2] + p[3]) // 2)), typed(2 * size)))
                print('(command "_.STRETCH" "_C" %s %s "" "0,0" %s)' % (pt((p[0], p[2])), pt((p[1], p[3])), pt(q)))
        print('(princ (strcat "\\nROW %d " (rtos (f e 42) 2 12) " " %s "\\n"))' % (
            i, "(rtos (distance (f e 10) (f e 15)) 2 8)" if kind == "V" else '(rtos (car (f e 10)) 2 8) " " (rtos (cadr (f e 10)) 2 8)'))
        print("(wipe)")
    print("_.QUIT\n_Y")


def referee(every):
    path = pathlib.Path(__file__).with_name("HandMathDimEditsAutoCAD.txt")
    rows = [line.split() for line in path.read_text().splitlines() if line and line[0] != "#"]
    assert len(rows) == len(every)
    for row, case in zip(rows, every):
        kind, dim, value = case[0], case[6], D(row[1])
        if kind == "V":
            assert abs(value * 180 / PI - dim.reads()) < D("2e-7"), row
            assert dim.bent or abs(D(row[2]) - dim.radius()) < D("2e-6"), (row, dim.radius())
        else:
            assert abs(value - dim.reads()) < D("2e-7"), (row, dim.reads())
            assert max(abs(D(row[2 + i]) - dim.spot[i]) for i in (0, 1)) < D("2e-6"), (row, dim.spot)


if __name__ == "__main__":
    if sys.argv[1:] == ["lisp"]:
        lisp()
        sys.exit()
    every = list(cases())
    referee(every)
    print("// Written by HandMathDimEdits.py. Do not edit.")
    for i, (kind, a, b, c, v, steps, dim) in enumerate(every):
        if kind == "L":
            kind = "U" if i % 8 >= 4 else "H"  # measured up the page, or across
        print("DIM('%s', %d, %d, %d, %d, %d, %d, %d, %d)" % ((kind,) + a + b + c + v))
        for op, p, q in steps:
            if op == "STRETCH":
                print("STRETCH(%d, %d, %d, %d, %d, %d)" % (p + q))
            else:
                last = typed(q[0]) + "," + typed(q[1]) if isinstance(q, tuple) else str(D(q) / (10000 if op == "ROTATE" else 1000))
                print('EDIT("%s", "%s,%s", "%s")' % (op, typed(p[0]), typed(p[1]), last))
        spot = dim.spot
        if kind == "V":
            spot = (dim.radius(), D(0))
        print('READS("%.20f", %s)' % (dim.reads(), ", ".join(map(out, dim.a + dim.b + spot))))
