"""Writes HandMathBlocks.inc: the answer key for blocks (issue #1908).

A drawing's lines, circles, arcs, ellipses and polylines made into a block at a typed base point, then inserted at typed
points, scales and angles, stretched unevenly, mirrored, tilted, put inside a second block, and turned, scaled or mirrored
afterwards. Each object is carried by its insert's own 3 x 3 table in 60-digit decimals, and the key says where its ends
land, what its radius or axes become, and how long and how large it is.
The referee is HandMathBlocksAutoCAD.txt: what AutoCAD 2025 (accoreconsole) left of the same inserts after EXPLODE. The
tally goes to stderr. AutoCAD's INSERT takes one angle, so the tilted ones have no referee.
Run: python tests/HandMathBlocks.py > tests/HandMathBlocks.inc
     python tests/HandMathBlocks.py lisp > blocks.lsp   (the AutoCAD run, which prints HandMathBlocksAutoCAD.txt)
"""
import math
import pathlib
import random
import sys
from collections import Counter
from decimal import Decimal as D

from HandMathCourses import PI
from HandMathShapes import ellipse_length
from HandMathTraverses import atan2, sincos

TEXT = pathlib.Path(__file__).with_name("HandMathBlocksAutoCAD.txt")
K = D(1000)

# What the blocks are made of, in thousandths from the base point. Angles in degrees, bulges in thousandths.
CONTENT = [
    ("L", (-4250, 1375, 2500), (7125, -3625, -1750)),
    ("L", (0, 0, 0), (10000, 0, 0)),
    ("A", (2000, 3000, 1250), 5500, 0, 360),
    ("A", (-6000, 4125, 0), 3375, 30, 200),
    ("A", (8000, -2000, 750), 7250, 300, -110),
    ("E", (1000, -7000, 0), (6000, 2500), 400, 0, 360),
    ("E", (-3000, -5000, 500), (-1500, 4000), 625, 40, 170),
    ("P", True, 0, ((0, 0, 0), (12000, 1000, 414), (11000, 9000, 0), (5000, 11000, -250), (-1000, 8000, 1200))),
    ("P", False, 1500, ((-9000, -9000, 0), (-2000, -11000, 0), (3000, -8500, 333), (9000, -9500, 0))),
    ("P", True, 0, ((20000, 0, 0), (26000, 0, 0), (26000, 4000, 0), (20000, 4000, 0))),
]
PLAIN = CONTENT[:1] + CONTENT[2:4] + CONTENT[6:8]  # the inner block of the nested ones


def out(v):
    return format(v.quantize(D("1e-13")), "f")


def mul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]


def act(m, v):
    return tuple(sum(m[i][k] * v[k] for k in range(3)) for i in range(3))


def add(a, b):
    return tuple(p + q for p, q in zip(a, b))


def spin(axis, degrees):
    s, c = sincos(D(degrees) * PI / 180) if degrees else (D(0), D(1))
    i, j = [(1, 2), (2, 0), (0, 1)][axis]
    m = [[D(int(a == b)) for b in range(3)] for a in range(3)]
    m[i][i], m[i][j], m[j][i], m[j][j] = c, -s, s, c
    return m


def insert(c):
    """An insert's table and place: scaled, then turned about Z (clockwise, as INSERT asks for it), then Y, then X."""
    at, scale, cw, ry, rx = c
    m = [[D(0)] * 3 for _ in range(3)]
    for i in range(3):
        m[i][i] = D(scale[i]) / K
    m = mul(spin(0, rx), mul(spin(1, ry), mul(spin(2, -D(cw)), m)))
    return m, tuple(D(v) / K for v in at)


def changed(op, m, t):
    """The insert after ROTATESEL, SCALESEL or MIRRORSEL. SCALE scales heights too, about zero."""
    if op[0] == "R":
        o, about = spin(2, op[3]), (D(op[1]) / K, D(op[2]) / K, D(0))
    elif op[0] == "S":
        f = D(op[3]) / K
        o, about = [[f if i == j else D(0) for j in range(3)] for i in range(3)], (D(op[1]) / K, D(op[2]) / K, D(0))
    else:
        dx, dy = D(op[3] - op[1]), D(op[4] - op[2])
        d2 = dx * dx + dy * dy
        o = [[(dx * dx - dy * dy) / d2, 2 * dx * dy / d2, D(0)], [2 * dx * dy / d2, (dy * dy - dx * dx) / d2, D(0)], [D(0), D(0), D(1)]]
        about = (D(op[1]) / K, D(op[2]) / K, D(0))
    return mul(o, m), add(about, act(o, tuple(p - q for p, q in zip(t, about))))


def bulge_arc(a, b, thousandths):
    """Centre, radius, start and turn (radians) of a polyline's arc from a to b."""
    g = D(thousandths) / K
    dx, dy = b[0] - a[0], b[1] - a[1]
    chord = (dx * dx + dy * dy).sqrt()
    r = chord * (1 + g * g) / (4 * abs(g))
    up = (1 - g * g) / (4 * g)  # to the left of the chord
    cx, cy = (a[0] + b[0]) / 2 - dy * up, (a[1] + b[1]) / 2 + dx * up
    return (cx, cy), r, atan2(a[1] - cy, a[0] - cx), 4 * atan2(g, D(1))


def curve(m, t, centre, u, v, start, turn):
    """The curve centre + u cos + v sin after the table: centre, axes, ends, a point between, length and area."""
    c, u, v = add(act(m, centre), t), act(m, u), act(m, v)
    uu, vv, uv = (sum(p * q for p, q in zip(a, b)) for a, b in ((u, u), (v, v), (u, v)))
    half = (((uu - vv) / 2) ** 2 + uv * uv).sqrt()
    major, minor = ((uu + vv) / 2 + half).sqrt(), ((uu + vv) / 2 - half).sqrt()
    round_ = half <= uu * D("1e-40")
    whole = abs(turn) >= 2 * PI * (1 - D("1e-40"))
    lean = D(0) if round_ else atan2(2 * uv, uu - vv) / 2
    length = major * abs(turn) if round_ else ellipse_length(major, minor, start - lean, turn)

    def at(a):
        s, k = sincos(a % (2 * PI))
        return add(c, tuple(p * k + q * s for p, q in zip(u, v)))
    return ("C", whole, round_, c, major, minor, at(start), at(start + turn), at(start + turn * D("0.37")), length,
            PI * major * minor if whole else None)


def carried(content, m, t):
    """What EXPLODE leaves of the content under a table and a place."""
    def mils(p):
        return tuple(D(v) / K for v in p)
    columns = [act(m, e) for e in ((1, 0, 0), (0, 1, 0), (0, 0, 1))]
    xx, yy, xy = (sum(p * q for p, q in zip(a, b)) for a, b in ((columns[0], columns[0]), (columns[1], columns[1]), (columns[0], columns[1])))
    alike = abs(xx - yy) <= xx * D("1e-40") and abs(xy) <= xx * D("1e-40")
    flat = abs(columns[0][2]) + abs(columns[1][2]) == 0
    for what in content:
        if what[0] == "L":
            yield ("L", add(act(m, mils(what[1])), t), add(act(m, mils(what[2])), t))
        elif what[0] == "A":
            r = D(what[2]) / K
            yield curve(m, t, mils(what[1]), (r, D(0), D(0)), (D(0), r, D(0)), D(what[3]) * PI / 180, D(what[4]) * PI / 180)
        elif what[0] == "E":
            x, y = mils(what[2])
            share = D(what[3]) / K
            yield curve(m, t, mils(what[1]), (x, y, D(0)), (-y * share, x * share, D(0)), D(what[4]) * PI / 180, D(what[5]) * PI / 180)
        else:
            z = D(what[2]) / K
            at = [(D(x) / K, D(y) / K, z) for x, y, _ in what[3]]
            edges = list(zip(at, at[1:] + at[:1], [b for _, _, b in what[3]]))[:len(at) - (not what[1])]
            parts = []
            for a, b, g in edges:
                if g:
                    (cx, cy), r, start, turn = bulge_arc(a, b, g)
                    parts.append(curve(m, t, (cx, cy, z), (r, D(0), D(0)), (D(0), r, D(0)), start, turn))
                else:
                    parts.append(("L", add(act(m, a), t), add(act(m, b), t)))
            if (alike and flat) or not any(g for _, _, g in edges):
                length = sum(p[9] if p[0] == "C" else sum((q - s) ** 2 for q, s in zip(p[1], p[2])).sqrt() for p in parts)
                corners = [add(act(m, a), t) for a in at]
                area = None
                if what[1] and flat:
                    area = sum(p[0] * q[1] - q[0] * p[1] for p, q in zip(corners, corners[1:] + corners[:1])) / 2
                    side = D(1) if columns[0][0] * columns[1][1] > columns[0][1] * columns[1][0] else D(-1)
                    for a, b, g in edges:  # each arc adds the slice between it and its chord
                        if g:
                            _, r, _, turn = bulge_arc(a, b, g)
                            r *= xx.sqrt()
                            area += side * r * r * (turn - sincos(turn % (2 * PI))[0]) / 2
                    area = abs(area)
                yield ("P", what[1], corners, length, area)
            else:
                yield from parts


def cases():
    """(base point, the outer insert, the inner insert or None, what is done to it afterwards or None)"""
    rnd = random.Random(1908)

    def place(far):
        x, y = (13400000000, 7100000000) if far else (0, 0)
        return (x + rnd.randrange(-900000, 900000), y + rnd.randrange(-900000, 900000), rnd.choice([0, rnd.randrange(-50000, 50000)]))
    even = [(1000, 1000, 1000), (2500, 2500, 2500), (304, 304, 304), (-1000, 1000, 1000), (1500, -1500, 1500), (-2000, -2000, 2000)]
    uneven = [(2000, 1000, 1000), (1000, 750, 3000), (-3000, 1250, 1000), (120, 4000, 500)]
    turns = ["0", "90", "180", "270", "45", "30.5", "123.4567", "359.9999", "0.0001", "217.25"]
    made = []
    for i in range(30):
        scale = (even + uneven)[i % 10]
        op = None
        if i % 3 == 1:
            base = place(i % 2)[:2]
            op = [("R", *base, rnd.choice(["15", "90", "-37.1234", "200.5"])), ("S", *base, rnd.choice([1500, 304, 2000])),
                  ("M", *base, base[0] + rnd.randrange(-9000, 9000), base[1] + rnd.randrange(-9000, 9000))][i // 3 % 3]
        made.append((place(i % 2), (place(i % 2), scale, turns[(i * 7 + i // 10) % 10], 0, 0), None, op))
    for i in range(10):
        made.append((place(i % 2), (place(i % 2), (even + uneven)[i * 3 % 10], turns[i], rnd.choice([90, 30, -57]), rnd.choice([0, 90, 25])), None, None))
    for i in range(20):  # inside another block, itself turned: under an uneven outer scale it leans
        inner = ((rnd.randrange(-20000, 20000), rnd.randrange(-20000, 20000), rnd.choice([0, 1500])), (even + uneven)[(i * 3 + 1) % 10],
                 turns[(i * 3) % 10], 0, 0)
        made.append((place(i % 2), (place(i % 2), (even + uneven)[i % 10], turns[(i * 7 + 2) % 10], 0, 0), inner, None))
    return made


def stepwise(c, p):
    """The same place worked one step at a time in ordinary arithmetic, as on a calculator: no table."""
    _, outer, inner, op = c
    x, y, z = (float(v) / 1000 for v in p)
    for at, (sx, sy, sz), cw, ry, rx in filter(None, (inner, outer)):
        x, y, z = x * sx / 1000, y * sy / 1000, z * sz / 1000
        for turn, axis in ((-float(cw), 2), (ry, 1), (rx, 0)):
            s, k = math.sin(math.radians(turn)), math.cos(math.radians(turn))
            if axis == 2:
                x, y = x * k - y * s, x * s + y * k
            elif axis == 1:
                z, x = z * k - x * s, z * s + x * k
            else:
                y, z = y * k - z * s, y * s + z * k
        x, y, z = x + at[0] / 1000, y + at[1] / 1000, z + at[2] / 1000
    if op:
        bx, by = op[1] / 1000, op[2] / 1000
        x, y = x - bx, y - by
        if op[0] == "R":
            s, k = math.sin(math.radians(float(op[3]))), math.cos(math.radians(float(op[3])))
            x, y = x * k - y * s, x * s + y * k
        elif op[0] == "S":
            x, y, z = x * op[3] / 1000, y * op[3] / 1000, z * op[3] / 1000
        else:
            line = math.atan2(op[4] - op[2], op[3] - op[1])
            far, way = math.hypot(x, y), 2 * line - math.atan2(y, x)
            x, y = far * math.cos(way), far * math.sin(way)
        x, y = x + bx, y + by
    return x, y, z


def solve(c):
    base, outer, inner, op = c
    m, t = insert(outer)
    if op:
        m, t = changed(op, m, t)
    if inner:
        n, s = insert(inner)
        m, t = mul(m, n), add(act(m, s), t)
    pieces = list(carried(PLAIN if inner else CONTENT, m, t))
    for p in CONTENT[0][1:]:
        assert min(max(abs(float(a) - b) for a, b in zip(q, stepwise(c, p))) for q in pieces[0][1:]) < 3e-8
    return pieces


def number(v):
    return repr(float(D(v)))


def lisp(all_cases):
    """An AutoLISP file that draws each case in AutoCAD, explodes it and prints what is left, 17 digits a number."""
    def point(p, code=10):
        return "'(%d %s)" % (code, " ".join(number(D(v) / K) for v in p))

    def makes(content, name):
        print('(entmake (list \'(0 . "BLOCK") (cons 2 "%s") \'(10 0.0 0.0 0.0) \'(70 . 0)))' % name)
        for w in content:
            if w[0] == "L":
                print("(entmake (list '(0 . \"LINE\") %s %s))" % (point(w[1]), point(w[2], 11)))
            elif w[0] == "A":
                lo, hi = sorted((w[3], w[3] + w[4]))
                ends = "" if abs(w[4]) == 360 else " (cons 50 (/ (* pi %s) 180.0)) (cons 51 (/ (* pi %s) 180.0))" % (number(lo), number(hi))
                print("(entmake (list '(0 . \"%s\") %s (cons 40 %s)%s))" % ("ARC" if ends else "CIRCLE", point(w[1]), number(D(w[2]) / K), ends))
            elif w[0] == "E":
                print("(entmake (list '(0 . \"ELLIPSE\") '(100 . \"AcDbEntity\") '(100 . \"AcDbEllipse\") %s %s (cons 40 %s) (cons 41 (/ (* pi %s) 180.0)) (cons 42 (/ (* pi %s) 180.0))))"
                      % (point(w[1]), point((*w[2], 0), 11), number(D(w[3]) / K), number(w[4]), number(w[4] + w[5])))
            else:
                corners = " ".join("%s (cons 42 %s)" % (point((x, y)), number(D(g) / K)) for x, y, g in w[3])
                print("(entmake (list '(0 . \"LWPOLYLINE\") '(100 . \"AcDbEntity\") '(100 . \"AcDbPolyline\") (cons 90 %d) (cons 70 %d) (cons 38 %s) %s))"
                      % (len(w[3]), w[1], number(D(w[2]) / K), corners))

    def insertion(name, c):
        at, scale, cw, _, _ = c
        return ("(entmake (list '(0 . \"INSERT\") (cons 2 \"%s\") %s (cons 41 %s) (cons 42 %s) (cons 43 %s) (cons 50 (/ (* pi %s) -180.0))))"
                % (name, point(at), *(number(D(v) / K) for v in scale), number(cw)))
    print("""(setvar "CMDECHO" 0) (setvar "OSMODE" 0) (setq F (open OUTFILE "w"))
(defun n (v) (rtos v 2 16))
(defun say (tag e / d c) (setq d (entget e))
  (write-line (strcat tag " " (cdr (assoc 0 d)) (apply 'strcat (mapcar '(lambda (g) (cond
    ((member (car g) '(10 11 210)) (strcat " " (itoa (car g)) "=" (n (cadr g)) "," (n (caddr g)) "," (if (cadddr g) (n (cadddr g)) "0")))
    ((member (car g) '(38 40 41 42 50 51 70)) (strcat " " (itoa (car g)) "=" (n (cdr g)))) (T ""))) d))) F))
(defun leave (tag times / last new e) (setq last nil)
  (repeat times (setq new (ssadd) e LASTENT) (while (setq e (entnext e)) (if (= (cdr (assoc 0 (entget e))) "INSERT") (ssadd e new)))
    (setq i 0) (repeat (sslength new) (command "_.EXPLODE" (ssname new i)) (setq i (1+ i))))
  (setq e LASTENT) (while (setq e (entnext e)) (say tag e)))""")
    makes(CONTENT, "ALL")
    print("(entmake '((0 . \"ENDBLK\")))")
    makes(PLAIN, "SOME")
    print("(entmake '((0 . \"ENDBLK\")))")
    for k, (_, outer, inner, op) in enumerate(all_cases):
        if outer[3] or outer[4]:
            continue
        name = "ALL"
        if inner:
            name = "OUT%d" % k
            print("(entmake (list '(0 . \"BLOCK\") (cons 2 \"%s\") '(10 0.0 0.0 0.0) '(70 . 0)))" % name)
            print(insertion("SOME", inner))
            print("(entmake '((0 . \"ENDBLK\")))")
        print("(entmake '((0 . \"POINT\") (10 0.0 0.0 0.0))) (setq LASTENT (entlast))")
        print(insertion(name, outer))
        if op:
            a = '"_non" (list %s %s 0.0)' % (number(D(op[1]) / K), number(D(op[2]) / K))
            if op[0] == "R":
                print('(command "_.ROTATE" (entlast) "" %s "%s")' % (a, op[3]))
            elif op[0] == "S":
                print('(command "_.SCALE" (entlast) "" %s "%s")' % (a, number(D(op[3]) / K)))
            else:
                print('(command "_.MIRROR" (entlast) "" %s "_non" (list %s %s 0.0) "_Y")' % (a, number(D(op[3]) / K), number(D(op[4]) / K)))
        print('(leave "%d" %d)' % (k, 2 if inner else 1))
    print("(close F) (princ)")


def axes(normal):
    """AutoCAD's own X and Y in the plane square to a normal."""
    def cross(a, b):
        return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])

    def unit(a):
        s = sum(v * v for v in a).sqrt()
        return tuple(v / s for v in a)
    n = unit(normal)
    small = abs(n[0]) < D(1) / 64 and abs(n[1]) < D(1) / 64
    x = unit(cross((D(0), D(1), D(0)) if small else (D(0), D(0), D(1)), n))
    return x, unit(cross(n, x)), n


def referee(all_cases, solved):
    """How far AutoCAD's pieces are from the key's: the worst place, and how many objects."""
    lines = {}
    for text in TEXT.read_text().split("\n"):
        if text.strip():
            tag, kind, *rest = text.split()
            lines.setdefault(int(tag), []).append((kind, [(int(r.split("=")[0]), [D(v) for v in r.split("=")[1].split(",")]) for r in rest]))
    tally, worst = Counter(), Counter()

    def off(p, q):
        return max(abs(a - b) for a, b in zip(p, q))
    for k, got in lines.items():
        mine = solved[k]
        theirs = []
        for kind, groups in got:
            g = {}
            for code, v in groups:
                g.setdefault(code, []).append(v)
            x, y, n = axes(g.get(210, [[D(0), D(0), D(1)]])[0])

            def world(p, plane=(x, y, n)):
                return tuple(sum(p[i] * plane[i][j] for i in range(3)) for j in range(3))
            if kind == "LINE":
                theirs.append(("L", tuple(g[10][0]), tuple(g[11][0])))
            elif kind in ("ARC", "CIRCLE", "ELLIPSE"):
                if kind == "ELLIPSE":
                    c, u = tuple(g[10][0]), tuple(g[11][0])
                    v = tuple(g[40][0][0] * w for w in (n[1] * u[2] - n[2] * u[1], n[2] * u[0] - n[0] * u[2], n[0] * u[1] - n[1] * u[0]))
                    lo, hi = g[41][0][0], g[42][0][0]
                else:
                    c, r = world(g[10][0]), g[40][0][0]
                    u, v = tuple(r * w for w in x), tuple(r * w for w in y)
                    lo, hi = (g[50][0][0], g[51][0][0]) if kind == "ARC" else (D(0), 2 * PI)

                def at(a, c=c, u=u, v=v):
                    s, q = sincos(a % (2 * PI))
                    return tuple(c[i] + u[i] * q + v[i] * s for i in range(3))
                theirs.append(("C", c, sum(w * w for w in u).sqrt(), sum(w * w for w in v).sqrt(), at(lo), at(hi)))
            elif kind == "LWPOLYLINE":
                z = g.get(38, [[D(0)]])[0][0]
                theirs.append(("P", [world((p[0], p[1], z)) for p in g[10]]))
            else:
                theirs.append((kind,))
        for want in mine:
            best = None
            for have in theirs:
                if have[0] != want[0]:
                    continue
                if want[0] == "L":
                    d = min(max(off(want[1], have[1]), off(want[2], have[2])), max(off(want[1], have[2]), off(want[2], have[1])))
                elif want[0] == "P":
                    if len(want[2]) != len(have[1]):
                        continue
                    d = max(off(p, q) for p, q in zip(want[2], have[1]))
                else:
                    d = max(off(want[3], have[1]), abs(want[4] - have[2]), abs(want[5] - have[3]))
                    if not want[1]:
                        d = max(d, min(max(off(want[6], have[4]), off(want[7], have[5])), max(off(want[6], have[5]), off(want[7], have[4]))))
                if best is None or d < best:
                    best = d
            if want[0] == "P" and best is None:  # AutoCAD lets an unevenly stretched outline go as its lines
                best = max(min(min(max(off(p, h[1]), off(q, h[2])), max(off(p, h[2]), off(q, h[1]))) for h in theirs if h[0] == "L")
                           for p, q in zip(want[2], want[2][1:] + want[2][:1]))
            if [t[0] for t in theirs] == ["INSERT"]:
                tally["refused"] += 1  # AutoCAD does not explode a leaning block
                continue
            group = "nested" if all_cases[k][2] else "single"
            size = "far" if k % 2 else "near"
            tally[group, size, "same" if best is not None and best < D("1e-5") else "DIFFERENT"] += 1
            if best is None or best >= D("1e-5"):
                print("  case", k, all_cases[k], want[0], None if best is None else float(best), sorted(Counter(t[0] for t in theirs).items()), file=sys.stderr)
            else:
                worst[group, size] = max(worst[group, size], best)
    for key in sorted(tally, key=str):
        print(*(key if isinstance(key, tuple) else (key,)), tally[key], file=sys.stderr)
    for key in sorted(worst):
        print("worst", *key, "%.2g ft" % worst[key], file=sys.stderr)


def main():
    all_cases = cases()
    if sys.argv[1:] == ["lisp"]:
        lisp(all_cases)
        return
    solved = [solve(c) for c in all_cases]
    if TEXT.exists():
        referee(all_cases, solved)
    print("// Written by HandMathBlocks.py. Places in feet; what was typed in thousandths and degrees.")

    def three(p):
        return ", ".join(out(v) for v in p)
    for c, pieces in zip(all_cases, solved):
        base, outer, inner, op = c

        def typed(i):
            return "%d, %d, %d, %d, %d, %d, %s, %d, %d" % (*i[0], *i[1], i[2], i[3], i[4])
        print("PLACED(%d, %d, %d, %s)" % (*base, typed(outer)))
        if inner:
            print("INSIDE(%s)" % typed(inner))
        if op:
            print({"R": "TURNED(%d, %d, %s)", "S": "SCALED(%d, %d, %d)", "M": "MIRRORED(%d, %d, %d, %d)"}[op[0]] % op[1:])
        for p in pieces:
            if p[0] == "L":
                print("LINE(%s, %s)" % (three(p[1]), three(p[2])))
            elif p[0] == "C":
                print("CURVE(%s, %s, %s, %s, %s, %s, %s, %s, %s, %s)" % (str(p[1]).lower(), str(p[2]).lower(), three(p[3]), out(p[4]), out(p[5]),
                                                                       three(p[6]), three(p[7]), three(p[8]), out(p[9]), out(p[10]) if p[10] else -1))
            else:
                print("PATH(%s, %s, %s)" % (str(p[1]).lower(), out(p[3]), out(p[4]) if p[4] else -1))
                for q in p[2]:
                    print("CORNER(%s)" % three(q))


if __name__ == "__main__":
    main()
