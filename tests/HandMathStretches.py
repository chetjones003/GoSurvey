"""Writes HandMathStretches.inc: polylines with arcs in them, some of their corners moved by STRETCH (issue #1908).

Each arc keeps its height over its chord. A bulge is the height over half the chord, so the new bulge is the old one
times the old chord over the new one. Worked in 50-digit decimals. The referee is HandMathStretchesAutoCAD.txt: the
corners and bulges AutoCAD 2025 (accoreconsole) made of the same polylines. The tally goes to stderr.
Run: python tests/HandMathStretches.py > tests/HandMathStretches.inc
     python tests/HandMathStretches.py lisp OUT.txt > stretch.lsp   (the AutoCAD run, which writes OUT.txt)
"""
import pathlib
import random
import sys
from decimal import Decimal as D, localcontext

TEXT = pathlib.Path(__file__).with_name("HandMathStretchesAutoCAD.txt")


def cases():
    rnd = random.Random(1908)
    out = []
    for i in range(80):
        n = rnd.randint(2, 6)
        corners = []
        while len(corners) < n:  # 20 ft apart, so a window round one corner holds no other
            x, y = rnd.randint(-300000, 300000), rnd.randint(-300000, 300000)
            if all(max(abs(x - a), abs(y - b)) > 20000 for a, b, _ in corners):
                corners.append((x, y, rnd.choice((0, rnd.randint(-1500000, 1500000), rnd.randint(-20000, 20000)))))
        out.append((i % 2, corners, rnd.randrange(n), rnd.randint(-90000, 90000), rnd.randint(-90000, 90000)))
    return out


def stretched(closed, corners, moved, dx, dy):
    """Corners in feet and bulges."""
    before = [(D(x) / 1000, D(y) / 1000) for x, y, _ in corners]
    after = [(x + D(dx) / 1000, y + D(dy) / 1000) if i == moved else (x, y) for i, (x, y) in enumerate(before)]
    out = []
    for i, (_, _, bulge) in enumerate(corners):
        j = (i + 1) % len(corners)
        chord = [((p[j][0] - p[i][0]) ** 2 + (p[j][1] - p[i][1]) ** 2).sqrt() for p in (before, after)]
        out.append((*after[i], D(bulge) / 1000000 * (chord[0] / chord[1] if j or closed else 1)))
    return out


def lisp(out):
    print('(setvar "CMDECHO" 0) (setvar "OSMODE" 0) (setvar "LUPREC" 8) (setq f (open "%s" "w"))' % out)
    for closed, corners, moved, dx, dy in cases():
        print("(entmake (list '(0 . \"LWPOLYLINE\") '(100 . \"AcDbEntity\") '(100 . \"AcDbPolyline\") '(90 . %d) '(70 . %d)" % (len(corners), closed), end="")
        for x, y, b in corners:
            print(" '(10 %.3f %.3f) '(42 . %.6f)" % (x / 1000, y / 1000, b / 1000000), end="")
        print('))\n(command-s "_.ZOOM" "_E")')
        x, y = corners[moved][0] / 1000, corners[moved][1] / 1000
        print('(command-s "_.STRETCH" "_C" \'(%.3f %.3f) \'(%.3f %.3f) "" "_non" \'(0 0) "_non" \'(%.3f %.3f))' % (x + 5, y + 5, x - 5, y - 5, dx / 1000, dy / 1000))
        print('(write-line "@" f) (foreach g (entget (entlast)) (cond ((= (car g) 10) (write-line (strcat (rtos (cadr g) 2 14) " " (rtos (caddr g) 2 14)) f)) ((= (car g) 42) (write-line (rtos (cdr g) 2 16) f))))')
        print("(entdel (entlast))")
    print("(close f)")


def main():
    if sys.argv[1:2] == ["lisp"]:
        return lisp(sys.argv[2])
    theirs = [[D(v) for v in block.split()] for block in TEXT.read_text().split("@")[1:]]
    worst, straight = D(0), 0
    print("// Written by HandMathStretches.py. Do not edit.")
    for (closed, corners, moved, dx, dy), autocad in zip(cases(), theirs, strict=True):
        after = stretched(closed, corners, moved, dx, dy)
        print("STRETCH_PATH(%d, %d, %d, %d, %s)" % (closed, moved, dx, dy, ", ".join("{%d, %d, %d}" % c for c in corners)))
        print("STRETCHED_PATH(%s)" % ", ".join("{%.17g, %.17g, %.17g}" % p for p in after))
        flat = [v for p in after for v in p]
        assert len(flat) == len(autocad)
        for k, (a, b) in enumerate(zip(flat, autocad)):
            if k == len(flat) - 1 and not closed:
                continue  # after the last corner of an open polyline nothing is drawn
            worst = max(worst, abs(a - b))
    print("%d polylines, furthest from AutoCAD %.2g" % (len(theirs), worst), file=sys.stderr)


if __name__ == "__main__":
    with localcontext() as c:
        c.prec = 50
        main()
