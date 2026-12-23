"""Writes HandMathJoins.inc: the answer key for EXPLODE, JOIN and STRETCH (issue #1908).

Random polylines with arcs in them: the lines and arcs each one comes apart into, and must go back together from. Random
arcs with one end moved: GoSurvey's STRETCH keeps the angle the arc turns through. All worked in 60-digit decimals.
The referee is HandMathJoinsAutoCAD.txt: what AutoCAD 2025 (accoreconsole) made of the same objects. The tally goes to
stderr. AutoCAD's STRETCH moves the same ends but keeps the height of the arc over its chord, so only its ends compare.
Run: python tests/HandMathJoins.py > tests/HandMathJoins.inc
     python tests/HandMathJoins.py lisp > joins.lsp   (the AutoCAD run, which prints HandMathJoinsAutoCAD.txt)
"""
import math
import pathlib
import random
import sys
from collections import Counter
from decimal import Decimal as D

import HandMathTrims as trims
from HandMathTraverses import atan2, sincos

TEXT = pathlib.Path(__file__).with_name("HandMathJoinsAutoCAD.txt")


def cases():
    rnd = random.Random(4)

    def num(lo, hi):
        return round(rnd.uniform(lo, hi), 3)
    paths, arcs = [], []
    for i in range(60):
        n = rnd.choice([2, 3, 4, 6])
        paths.append(("P", i % 2, tuple((num(-500, 500), num(-500, 500), rnd.choice([0.0, num(-1.5, 1.5), num(-0.01, 0.01)]))
                                        for _ in range(n))))
        if n == 2 and i % 2:  # two arcs that close; two lines there and back would not
            paths[-1] = ("P", 1, tuple((*p[:2], num(0.2, 1.4)) for p in paths[-1][2]))
    while len(arcs) < 60:
        c = ("A", num(-30, 30), num(-30, 30), num(5, 45), num(0, 6.28), num(0.3, 5.8))
        ends = [trims.on(trims.pieces(c)[0], D(k)) for k in (0, 1)]
        if math.dist(*ends) > 3:
            arcs.append((c, rnd.randrange(2), num(-25, 25), num(-25, 25)))
    return paths, arcs


def stretch(c, end, dx, dy):
    """Centre, radius, start and sweep after one end moves: half the new chord over the sine of half the turn."""
    p = trims.pieces(c)[0]
    ends = [list(trims.on(p, D(k))) for k in (0, 1)]
    ends[end][0] += trims.dec(dx)
    ends[end][1] += trims.dec(dy)
    (ax, ay), (bx, by) = ends
    sn, cs = sincos(p[5] / 2)
    chord = ((bx - ax) ** 2 + (by - ay) ** 2).sqrt()
    r = chord / (2 * sn)
    # From the middle of the chord to the centre, to the left of the way from a to b.
    up = r * cs / chord
    cx, cy = (ax + bx) / 2 - (by - ay) * up, (ay + by) / 2 + (bx - ax) * up
    return cx, cy, r, atan2(ay - cy, ax - cx), p[5]


def parts(path):
    out = []
    for p in trims.pieces(path):
        if p[0] == "L":
            out.append(("L", (*p[1], *p[2])))
        else:
            out.append(("A", (*p[1], p[2][0], p[4], p[5])))
    return out


def points(kind, v):
    """Start, middle and end."""
    if kind == "L":
        return [v[:2], tuple((v[k] + v[k + 2]) / 2 for k in (0, 1)), v[2:4]]
    k = ("K", v[:2], (v[2], D(0)), (D(0), v[2]), v[3], v[4])
    return [trims.on(k, D(f) / 2) for f in range(3)]


def lisp(paths, arcs):
    trims.lisp([])
    for i, p in enumerate(paths):
        print('(princ "\\n@@%d") (setq a %s)' % (i, lisp_shape(p)))
        print('(vl-catch-all-apply (quote (lambda () (command-s "_.EXPLODE" a)))) (setq s (ssget "_X") i 0)')
        print('(repeat (sslength s) (sh (ssname s i)) (setq i (1+ i)))')
        print('(all)')
    for i, (c, end, dx, dy) in enumerate(arcs):
        x, y = [float(v) for v in trims.on(trims.pieces(c)[0], D(end))]
        print('(princ "\\n@@arc%d") (setq a %s)' % (i, lisp_shape(c)))
        print('(vl-catch-all-apply (quote (lambda () (command-s "_.STRETCH" "_C" \'(%.6f %.6f) \'(%.6f %.6f) "" "_non" \'(0 0) "_non" \'(%s %s))))) (all)'
              % (x + .5, y + .5, x - .5, y - .5, dx, dy))


def lisp_shape(s):
    import contextlib
    import io
    text = io.StringIO()
    with contextlib.redirect_stdout(text):
        trims.lisp([dict(shape=s, cut=[], op="T", pick=(0, 0))])
    line = [t for t in text.getvalue().split("\n") if t.startswith('(princ "\\n@@0")')][0]
    return line.split("(setq a ", 1)[1].rsplit(" s (ssadd))", 1)[0]


def referee():
    out = []
    for text in TEXT.read_text().split("\n"):
        if text.startswith("@@"):
            out.append((text[2:], []))
        elif text.startswith("@") and out:
            out[-1][1].append(trims.read(text))
    return dict(out)


def main():
    paths, arcs = cases()
    if sys.argv[1:] == ["lisp"]:
        return lisp(paths, arcs)
    theirs, tally = referee(), Counter()
    print("// Written by HandMathJoins.py. Do not edit.")

    def same(want, got):
        return len(want) == len(got) and all(min(trims.apart(w, g[:2]) for g in got) < D("1e-7") for w in want)
    for i, p in enumerate(paths):
        print("PATH(%d) %s" % (p[1], " ".join("AT(%s, %s, %s)" % v for v in p[2])))
        mine = parts(p)
        for kind, v in mine:
            print("PIECE('%s', %s)" % (kind, ", ".join("%.17f" % x for x in v)))
        tally["explode", "same" if same([(k, points(k, v)) for k, v in mine], theirs[str(i)]) else "DIFFERENT"] += 1
        length = sum((abs(v[2] * v[4]) if k == "A" else ((v[2] - v[0]) ** 2 + (v[3] - v[1]) ** 2).sqrt()) for k, v in mine)
        print("LENGTH(%.12f)" % length)
    for i, (c, end, dx, dy) in enumerate(arcs):
        v = stretch(c, end, dx, dy)
        print("STRETCHED(%s, %d, %s, %s, %s)" % (", ".join(map(str, c[1:])), end, dx, dy, ", ".join("%.17f" % x for x in v)))
        got = theirs["arc%d" % i]
        mine, made = points("A", v), got[0][1]
        chord = [((a[0] + b[0]) / 2, (a[1] + b[1]) / 2) for a, b in (made[::2],)][0]
        p = trims.pieces(c)[0]
        height = p[2][0] * (1 - sincos(p[5] / 2)[1])
        tally["stretch", "same ends" if trims.apart(("A", mine[::2]), ("A", made[::2])) < D("1e-7") else "DIFFERENT"] += 1
        kept = abs(((made[1][0] - chord[0]) ** 2 + (made[1][1] - chord[1]) ** 2).sqrt() - height) < D("1e-7")
        tally["stretch", "AutoCAD kept the height" if kept else "AutoCAD kept something else"] += 1
    for (what, how), n in sorted(tally.items()):
        print("%-10s %-28s %d" % (what, how, n), file=sys.stderr)


if __name__ == "__main__":
    main()
