"""Writes HandMathTrims.inc: the answer key for TRIM and EXTEND (issue #1908).

Random lines, arcs, circles, ellipses and polylines (with arcs in them), cut or carried on at random spots. Every
crossing is found by walking the object in 3600 steps for a change of side, then closing in on it in 60-digit decimals.
The referee is HandMathTrimsAutoCAD.txt: what AutoCAD 2025 (accoreconsole) left of the same objects and picks. This
script compares every case with it and prints the tally to stderr.
Run: python tests/HandMathTrims.py > tests/HandMathTrims.inc
     python tests/HandMathTrims.py lisp > trims.lsp   (the AutoCAD run, which prints HandMathTrimsAutoCAD.txt)
"""
import math
import pathlib
import random
import sys
from collections import Counter
from decimal import Decimal as D

from HandMathCourses import PI
from HandMathTraverses import atan2, sincos

TURN = 2 * PI
STEPS = 3600
TINY = D("1e-9")


def cases():
    rnd = random.Random(19080)

    def num(lo, hi):
        return round(rnd.uniform(lo, hi), 3)

    def line():
        while True:
            c = (num(-50, 50), num(-50, 50), num(-50, 50), num(-50, 50))
            if math.hypot(c[2] - c[0], c[3] - c[1]) > 25:
                return ("L",) + c

    def arc():
        return ("A", num(-30, 30), num(-30, 30), num(10, 45), num(0, 6.28), num(1, 5.5))

    def circle():
        return ("C", num(-30, 30), num(-30, 30), num(10, 40))

    def ellipse(whole=True):
        while True:
            mx, my = num(-45, 45), num(-45, 45)
            if math.hypot(mx, my) > 15:
                return ("E", num(-25, 25), num(-25, 25), mx, my, num(0.2, 0.9)) + (
                    (0.0, 0.0) if whole else (num(0, 6.28), num(1, 5.5)))

    def poly(closed):
        n = rnd.choice([3, 4, 5])
        order = list(range(n))
        if rnd.random() < 0.4:
            rnd.shuffle(order)
        pts = []
        for k in order:
            t, far = math.tau * k / n + rnd.uniform(-0.4, 0.4), rnd.uniform(15, 50)
            pts.append((round(far * math.cos(t), 3), round(far * math.sin(t), 3), rnd.choice([0.0, 0.0, num(-1.2, 1.2)])))
        return ("P", closed, tuple(pts))

    makers = [line, arc, circle, ellipse, lambda: ellipse(False), lambda: poly(0), lambda: poly(1)]
    ends = [line, arc, lambda: poly(0)]
    out = []
    for i in range(420):
        shape = makers[i % 7]()
        cut = [rnd.choice(makers)() for _ in range(rnd.choice([1, 2, 3]))]
        piece = rnd.randrange(count(shape))
        out.append(dict(op="T", shape=shape, cut=cut, at=piece + rnd.uniform(0.03, 0.97)))
    for i in range(240):
        shape = ends[i % 3]()
        cut = [rnd.choice(makers)() for _ in range(rnd.choice([1, 2, 3]))]
        f = rnd.uniform(0.02, 0.35)
        out.append(dict(op="X", shape=shape, cut=cut, at=f if i % 2 else count(shape) - f))
    for c in out:
        c["pick"] = tuple(round(float(v), 9) for v in spot(pieces(c["shape"]), D(c["at"])))
    return out


def count(shape):
    return 1 if shape[0] != "P" else len(shape[2]) if shape[1] else len(shape[2]) - 1


def dec(v):
    return D(repr(v))


def pieces(shape):
    """The shape as lines ('L', a, b) and curves ('K', centre, u, v, start, sweep): centre + u cos t + v sin t."""
    kind, v = shape[0], shape[1:]
    if kind == "P":
        pts, out = [tuple(dec(x) for x in p) for p in v[1]], []
        for i in range(count(shape)):
            a, b = pts[i], pts[(i + 1) % len(pts)]
            out.append(bulged(a, b, a[2]) if a[2] else ("L", a[:2], b[:2]))
        return out
    v = [dec(x) for x in v]
    if kind == "L":
        return [("L", (v[0], v[1]), (v[2], v[3]))]
    if kind == "E":
        u = (v[2], v[3])
        return [("K", (v[0], v[1]), u, (-u[1] * v[4], u[0] * v[4]), v[5], v[6] or TURN)]
    start, sweep = (v[3], v[4]) if kind == "A" else (D(0), TURN)
    return [("K", (v[0], v[1]), (v[2], D(0)), (D(0), v[2]), start, sweep)]


def bulged(a, b, size):
    """The arc from a to b whose tangent of a quarter of the sweep is size."""
    dx, dy = b[0] - a[0], b[1] - a[1]
    up = (1 - size * size) / (4 * size)  # centre above the middle of the chord, in chords
    cx, cy = (a[0] + b[0]) / 2 - dy * up, (a[1] + b[1]) / 2 + dx * up
    r = ((a[0] - cx) ** 2 + (a[1] - cy) ** 2).sqrt()
    sweep = 4 * atan2(abs(size), D(1)) * (1 if size > 0 else -1)
    return ("K", (cx, cy), (r, D(0)), (D(0), r), atan2(a[1] - cy, a[0] - cx), sweep)


def on(p, f):
    if p[0] == "L":
        return tuple(a + (b - a) * f for a, b in zip(p[1], p[2]))
    sn, cs = sincos(p[4] + p[5] * f)
    return tuple(c + u * cs + v * sn for c, u, v in zip(p[1], p[2], p[3]))


def spot(ps, at):
    i = min(int(at), len(ps) - 1)
    return on(ps[i], at - i)


def plain(p):
    """on() for quick looking, in ordinary numbers."""
    q = [[float(x) for x in e] if isinstance(e, tuple) else e for e in p]
    if p[0] == "L":
        return lambda f: (q[1][0] + (q[2][0] - q[1][0]) * f, q[1][1] + (q[2][1] - q[1][1]) * f)
    start, sweep = float(p[4]), float(p[5])

    def at(f):
        c, s = math.cos(start + sweep * f), math.sin(start + sweep * f)
        return q[1][0] + q[2][0] * c + q[3][0] * s, q[1][1] + q[2][1] * c + q[3][1] * s
    return at


def side(q, x, y, num=D):
    """Which side of cutter q the point is on: zero on it."""
    if q[0] == "L":
        (ax, ay), (bx, by) = [tuple(map(num, e)) for e in q[1:3]]
        return (bx - ax) * (y - ay) - (by - ay) * (x - ax)
    (cx, cy), (ux, uy), (vx, vy) = [tuple(map(num, e)) for e in q[1:4]]
    det = ux * vy - uy * vx
    c, s = ((x - cx) * vy - (y - cy) * vx) / det, (ux * (y - cy) - uy * (x - cx)) / det
    return c * c + s * s - 1


def drawn(q, x, y):
    """Is the point, known to be on q's line or full curve, on the part that is drawn?"""
    if q[0] == "L":
        dx, dy = q[2][0] - q[1][0], q[2][1] - q[1][1]
        return -TINY <= ((x - q[1][0]) * dx + (y - q[1][1]) * dy) / (dx * dx + dy * dy) <= 1 + TINY
    (cx, cy), (ux, uy), (vx, vy) = q[1:4]
    det = ux * vy - uy * vx
    t = atan2((ux * (y - cy) - uy * (x - cx)) / det, ((x - cx) * vy - (y - cy) * vx) / det)
    way = (t - q[4]) if q[5] > 0 else (q[4] - t)
    return turn(way) <= abs(q[5]) + TINY or turn(way) >= TURN - TINY


def turn(t):
    """An angle from nothing up to a full turn (Decimal's % keeps the sign)."""
    t %= TURN
    return t + TURN if t < 0 else t


def crossings(p, q):
    """The fractions along piece p (it may run past 1) where q's drawn part crosses it."""
    at, out = plain(p), []
    was = side(q, *at(0.0), float)
    for i in range(1, STEPS + 1):
        now = side(q, *at(i / STEPS), float)
        if (was < 0) != (now < 0):
            a, b = D(i - 1) / STEPS, D(i) / STEPS
            fa, fb = side(q, *on(p, a)), side(q, *on(p, b))
            for _ in range(14):  # false position with halving (Illinois), then the last digits by secant
                if fa == fb or not fb:
                    break
                c = b - fb * (b - a) / (fb - fa)
                fc = side(q, *on(p, c))
                if (fc < 0) != (fb < 0):
                    a, fa = b, fb
                else:
                    fa /= 2
                b, fb = c, fc
            if drawn(q, *on(p, b)):
                out.append(b)
        was = now
    return out


def solve(c, own=False):
    """What is left: a list of (from, to) along the object, or None when nothing changes. own: a polyline also cuts itself."""
    ps, cut = pieces(c["shape"]), [p for s in c["cut"] for p in pieces(s)]
    at, n = D(c["at"]), len(ps)
    if c["op"] == "X":
        first = at < D(n) / 2
        end = ps[0] if first else ps[-1]
        if own:
            cut += ps[1:] if first else ps[:-1]
        if end[0] == "L":
            a, b = (end[2], end[1]) if first else end[1:3]
            long = ("L", a, tuple(x + (y - x) * 40 for x, y in zip(a, b)))
            size, start = D(40), D(1) / 40
        else:
            way = 1 if end[5] > 0 else -1
            long = ("K", *end[1:4], end[4] + end[5] if first else end[4], -way * TURN if first else way * TURN)
            size, start = TURN / abs(end[5]), abs(end[5]) / TURN
        hits = [h * size for q in cut for h in crossings(long, q) if start + TINY < h < 1 - TINY]  # an arc never closes on itself
        if not hits:
            return None
        far = min(hits)
        return [(D(1) - far, D(n))] if first else [(D(0), n - 1 + far)]
    hits = sorted(i + h for i, p in enumerate(ps) for q in cut for h in crossings(p, q))
    closed = c["shape"][0] == "C" or (c["shape"][0] == "E" and not c["shape"][7]) or (c["shape"][0] == "P" and c["shape"][1])
    if own:
        for i in range(n):
            for j in range(n):
                if 1 < abs(i - j) < (n - 1 if closed else n):
                    hits += [i + h for h in crossings(ps[i], ps[j])]
        hits.sort()
    if not hits or (closed and len(hits) < 2):
        return None
    after = [h for h in hits if h > at]
    before = [h for h in hits if h <= at]
    if closed:
        hi = after[0] if after else hits[0] + n
        lo = before[-1] if before else hits[-1] - n
        return [(hi, lo + n)]
    out = []
    if before:
        out.append((D(0), before[-1]))
    if after:
        out.append((after[0], D(n)))
    return out


def corners(c, lo, hi):
    """The corners of a polyline's kept part, with the size of the arc after each."""
    ps, out, u = pieces(c["shape"]), [], lo
    n = len(ps)
    while u < hi:
        i = int(u) if u >= 0 else -1
        edge = D(max(i, 0)) if c["op"] == "X" else D(i)
        if c["op"] == "X":
            edge = min(edge, D(n - 1))
        stop = min(hi, edge + 1) if not (c["op"] == "X" and edge == n - 1) else hi
        p = ps[int(edge) % n]
        size = D(0)
        if p[0] == "K":
            sn, cs = sincos(p[5] * (stop - u) / 4)
            size = sn / cs
        out.append((*on(p, u - edge), size))
        u = stop
        last = on(p, stop - edge)
    return out + [(*last, D(0))]


def kept(c, own=False):
    """The answer as points: per part its kind, start, middle and end; for a polyline its corners."""
    parts = solve(c, own)
    if parts is None:
        return None
    kind = c["shape"][0]
    if kind == "P":
        return [("P", corners(c, *p)) for p in parts]
    p = pieces(c["shape"])[0]
    return [({"C": "A"}.get(kind, kind), [on(p, lo), on(p, (lo + hi) / 2), on(p, hi)]) for lo, hi in parts]


def autocad():
    """What AutoCAD left of the object, in the same form. Cutters are erased before it is listed."""
    out = []
    for text in pathlib.Path(__file__).with_name("HandMathTrimsAutoCAD.txt").read_text().split("\n"):
        if text.startswith("@@"):
            out.append([])
        elif text.startswith("@"):
            kind, *rest = text.split()
            v = [(p.partition("=")[0], [D(x) for x in p.partition("=")[2].split(",") if x]) for p in rest]
            one = dict(v)
            if kind == "@LINE":
                a, b = one["10"], one["11"]
                out[-1].append(("L", [a[:2], [(x + y) / 2 for x, y in zip(a, b)][:2], b[:2]]))
            elif kind == "@LWPOLYLINE":
                at, sizes = [x for k, x in v if k == "10"], [x[0] for k, x in v if k == "42"]
                out[-1].append(("P", [(*a, s) for a, s in zip(at, sizes)], one["70"][0]))
            else:
                if kind == "@ELLIPSE":
                    u, ratio, (t0,), (t1,) = one["11"], one["40"][0], one["41"], one["42"]
                    w = (-u[1] * ratio, u[0] * ratio)
                else:
                    r = one["40"][0]
                    u, w, t0, t1 = (r, D(0)), (D(0), r), one.get("50", [D(0)])[0], one.get("51", [TURN - D("1e-40")])[0]
                k = ("K", one["10"][:2], u[:2], w, t0, turn(t1 - t0 - TINY) + TINY)
                out[-1].append(({"@ELLIPSE": "E"}.get(kind, "A"), [on(k, D(f) / 2) for f in range(3)]))
    return out


def apart(a, b):
    """The largest gap between two parts, drawn in either direction."""
    if a[0] != b[0] or len(a[1]) != len(b[1]):
        return D(1000)
    back = list(reversed(b[1]))
    if b[0] == "P":
        back = [(*p[:2], -q[2]) for p, q in zip(back, back[1:] + [(0, 0, D(0))])]
    return min(max(abs(x - y) for p, q in zip(a[1], way) for x, y in zip(p, q)) for way in (b[1], back))


def lisp(all_cases):
    print('''(setvar "CMDECHO" 0) (setvar "FILEDIA" 0) (setvar "TRIMEXTENDMODE" 0) (setvar "OSMODE" 0)
(setvar "PROJMODE" 1) (setvar "EDGEMODE" 0)
(defun num (v) (rtos (float v) 2 12))
(defun sh (e / d) (setq d (entget e)) (princ (strcat "\\n@" (cdr (assoc 0 d))))
  (foreach p d (if (member (car p) '(10 11 40 41 42 50 51 70)) (progn (princ " ") (princ (car p)) (princ "=")
    (if (listp (cdr p)) (foreach v (cdr p) (princ (num v)) (princ ",")) (princ (num (cdr p))))))))
(defun all (/ s i) (setq s (ssget "_X") i 0) (if s (progn (repeat (sslength s) (sh (ssname s i)) (setq i (1+ i))) (command "_.ERASE" s ""))))
(command "_.ZOOM" "_W" '(-200 -200) '(200 200))''')

    def make(s):
        f = lambda *v: " ".join("%.12f" % x for x in v)
        if s[0] == "L":
            return "(entmakex (list '(0 . \"LINE\") '(10 %s 0) '(11 %s 0)))" % (f(*s[1:3]), f(*s[3:5]))
        if s[0] == "C":
            return "(entmakex (list '(0 . \"CIRCLE\") '(10 %s 0) '(40 . %s)))" % (f(*s[1:3]), f(s[3]))
        if s[0] == "A":
            return "(entmakex (list '(0 . \"ARC\") '(10 %s 0) '(40 . %s) '(50 . %s) '(51 . %s)))" % (
                f(*s[1:3]), f(s[3]), f(s[4]), "%.12f" % ((s[4] + s[5]) % math.tau))
        if s[0] == "E":
            return ("(entmakex (list '(0 . \"ELLIPSE\") '(100 . \"AcDbEntity\") '(100 . \"AcDbEllipse\") '(10 %s 0) '(11 %s 0) "
                    "'(40 . %s) '(41 . %s) '(42 . %.15f)))" % (f(*s[1:3]), f(*s[3:5]), f(s[5]), f(s[6]), s[6] + (s[7] or math.tau)))
        return ("(entmakex '((0 . \"LWPOLYLINE\") (100 . \"AcDbEntity\") (100 . \"AcDbPolyline\") (90 . %d) (70 . %d) %s))"
                % (len(s[2]), s[1], " ".join("(10 %s) (42 . %s)" % (f(*p[:2]), f(p[2])) for p in s[2])))
    for i, c in enumerate(all_cases):
        print('(princ "\\n@@%d") (setq a %s s (ssadd))' % (i, make(c["shape"])))
        for q in c["cut"]:
            print("(ssadd %s s)" % make(q))
        print('(vl-catch-all-apply (quote (lambda () (command-s "%s" s "" (list a \'(%.9f %.9f 0)) ""))))'
              % ("_.TRIM" if c["op"] == "T" else "_.EXTEND", *c["pick"]))
        print('(command "_.ERASE" s "") (all)')


def report(parts):
    for kind, pts in parts or []:
        if kind == "P":
            print("KEPT_PATH() " + " ".join("AT(%.12f, %.12f, %.15f)" % p for p in pts))
        else:
            print("KEPT('%s', %s)" % (kind, ", ".join("%.12f" % v for p in pts for v in p)))


def main():
    every = cases()
    if sys.argv[1:] == ["lisp"]:
        return lisp(every)
    theirs, tally = autocad(), Counter()
    print("// Written by HandMathTrims.py. Do not edit.")
    names = {"L": "line", "A": "arc", "C": "circle", "E": "ellipse", "P": "polyline"}

    def show(name, s):
        if s[0] == "P":
            return "%s_PATH(%d) %s" % (name, s[1], " ".join("AT(%s, %s, %s)" % p for p in s[2]))
        return "%s('%s', %s)" % (name, s[0], ", ".join(map(str, s[1:] + (0,) * (8 - len(s)))))
    for i, c in enumerate(every):
        got, made = kept(c), theirs[i] if i < len(theirs) else []
        print('CASE(%d, "%s", %.9f, %.9f, %d)' % (i, c["op"], *c["pick"], got is not None))
        print(show("GIVEN", c["shape"]))
        for q in c["cut"]:
            print(show("CUT", q))
        report(got)
        if c["shape"][0] == "P":
            both = kept(c, True)
            print("CUTS_ITSELF(%d)" % (both is not None))
            report(both)
        what = ("trim " if c["op"] == "T" else "extend ") + names[c["shape"][0]]
        want = got
        if want is None:  # untouched
            p = pieces(c["shape"])
            want = [("P", [(*map(dec, q),) for q in c["shape"][2]])] if c["shape"][0] == "P" else [
                ({"C": "A"}.get(c["shape"][0], c["shape"][0]), [on(p[0], D(f) / 2) for f in range(3)])]
            if want[0][0] == "P" and not c["shape"][1]:
                want[0][1][-1] = (*want[0][1][-1][:2], D(0))
                if made and made[0][0] == "P":
                    made[0][1][-1] = (*made[0][1][-1][:2], D(0))
        if made and made[0][0] == "P":
            for m in made:
                if not m[2] and m[1]:
                    m[1][-1] = (*m[1][-1][:2], D(0))
        gaps = [min((apart(w, m[:2]) for m in made), default=D(1000)) for w in want]
        ok = len(want) == len(made) and max(gaps) < D("1e-7")
        tally[what, ("same" if got else "nothing to do, both") if ok else "DIFFERENT"] += 1
        if not ok and "-v" in sys.argv:
            print(i, what, [float(g) for g in gaps], len(want), len(made), "refused here" if got is None else "", file=sys.stderr)
    for (what, how), n in sorted(tally.items()):
        print("%-18s %-22s %d" % (what, how, n), file=sys.stderr)


if __name__ == "__main__":
    main()
