"""Writes HandMathUcs.inc: the answer key for points typed in a turned or tilted coordinate system (issue #1908).

Each case sets a UCS the way it is typed (an origin, an X point, three points, or turns about X, Y and Z, one UCS on top of
another) and then types points in it: whole, without a height, and relative. The key says where in the world each one is,
from the UCS's own axes in 60-digit decimals. A typed height is an elevation while the UCS is level, and a distance along
its Z once it is tilted (REQ-154, #1797).
The referee is HandMathUcsAutoCAD.txt: where AutoCAD 2025 (accoreconsole) puts the same points of the same UCSs with its
trans function. The tally goes to stderr.
Run: python tests/HandMathUcs.py > tests/HandMathUcs.inc
     python tests/HandMathUcs.py lisp > ucs.lsp   (the AutoCAD run, which prints HandMathUcsAutoCAD.txt)
"""
import pathlib
import random
import sys
from decimal import Decimal as D

from HandMathBlocks import add, axes, out, spin

TEXT = pathlib.Path(__file__).with_name("HandMathUcsAutoCAD.txt")
K = D(1000)
WORLD = ((D(0), D(0), D(0)), ((D(1), D(0), D(0)), (D(0), D(1), D(0)), (D(0), D(0), D(1))))


def scale(v, s):
    return tuple(p * s for p in v)


def dot(a, b):
    return sum(p * q for p, q in zip(a, b))


def unit(v):
    return scale(v, 1 / dot(v, v).sqrt())


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def level(frame):
    return abs(frame[1][2][0]) + abs(frame[1][2][1]) < D("1e-40") and frame[1][2][2] > 0


def place(frame, p):
    """Where typed x, y[, z] (thousandths) is in the world."""
    o, (x, y, z) = frame
    a, b, *c = (D(v) / K for v in p)
    at = add(o, add(scale(x, a), scale(y, b)))
    if not c:
        return at
    return (at[0], at[1], c[0]) if level(frame) else add(at, scale(z, c[0]))


def step(frame, how):
    if how[0] == "O":  # an origin alone keeps the directions
        return place(frame, how[1]), frame[1]
    if how[0] == "3":
        o, p, q = (place(frame, v) for v in how[1:])
        x = unit(add(p, scale(o, D(-1))))
        z = unit(cross(x, add(q, scale(o, D(-1)))))
        return o, (x, cross(z, x), z)
    if how[0] == "ZA":  # its Z through a point, its X and Y by AutoCAD's own rule
        o, p = (place(frame, v) for v in how[1:])
        return o, axes(add(p, scale(o, D(-1))))
    turned = spin("XYZ".index(how[0]), how[1])  # its columns are the new axes in the old frame
    return frame[0], tuple(tuple(sum(turned[i][j] * frame[1][i][k] for i in range(3)) for k in range(3)) for j in range(3))


def cases():
    rnd = random.Random(154)

    def near(r=80000):
        return (rnd.randrange(-r, r), rnd.randrange(-r, r), rnd.randrange(-9000, 9000))
    angles = ["90", "-90", "180", "30", "-12.3456", "0.0001", "45.5", "271.25"]
    made = []
    for i in range(48):
        big = (13400000000 + rnd.randrange(-900000, 900000), 7100000000 + rnd.randrange(-900000, 900000), rnd.choice([0, 512345]))
        o = big if i % 2 else near()
        steps = [("O", o)]
        flat = i % 4 < 2
        if i % 3 == 0:
            p, q = near(), near()
            steps = [("3", o, *(tuple(a + b * (not (flat and k == 2)) for k, (a, b) in enumerate(zip(o, v))) for v in (p, q)))]
        elif i % 3 == 1:
            steps += [("Z", rnd.choice(angles))] + ([] if flat else [("X", rnd.choice(angles)), ("Y", rnd.choice(angles))])
        else:
            steps += [("Z", rnd.choice(angles)), ("O", near())]
            steps += [] if flat else [("ZA", near(), near())]
        a, b = near(), near()
        made.append((steps, a, near(), near()[:2], b[:2], b))
    return made


def frame_of(steps):
    frame = WORLD
    for how in steps:
        frame = step(frame, how)
    return frame


def solve(c):
    steps, a, by, flat, plain, _ = c
    frame = frame_of(steps)
    first = place(frame, a)
    x, y, z = frame[1]
    second = add(first, add(add(scale(x, D(by[0]) / K), scale(y, D(by[1]) / K)), scale(z, D(by[2]) / K)))
    third = add(second, add(scale(x, D(flat[0]) / K), scale(y, D(flat[1]) / K)))
    return frame, (first, second, third, place(frame, plain))


def lisp(all_cases):
    def pt(p):
        return "(list %s)" % " ".join(repr(float(D(v) / K)) for v in (*p, 0)[:3])
    print("""(setvar "CMDECHO" 0) (setvar "OSMODE" 0) (setq F (open OUTFILE "w"))
(defun n (v) (rtos v 2 16))
(defun say (tag p) (setq p (trans p 1 0)) (write-line (strcat tag " " (n (car p)) " " (n (cadr p)) " " (n (caddr p))) F))""")
    for k, c in enumerate(all_cases):
        print('(command "_.UCS" "_W")')
        frame = WORLD
        for how in c[0]:
            # AutoCAD reads a height as a distance along Z, so it is given one from the world point.
            def there(p, frame=frame):
                return "(trans (list %s) 0 1)" % " ".join(repr(float(v)) for v in place(frame, p))
            if how[0] == "O":
                print('(command "_.UCS" "_non" %s "")' % there(how[1]))
            elif how[0] == "3":
                print('(setq a %s b %s c %s) (command "_.UCS" "_3" "_non" a "_non" b "_non" c)' % tuple(there(p) for p in how[1:]))
            elif how[0] == "ZA":
                print('(setq a %s b %s) (command "_.UCS" "_ZA" "_non" a "_non" b)' % tuple(there(p) for p in how[1:]))
            else:
                print('(command "_.UCS" "_%s" "%s")' % how)
            frame = step(frame, how)
        a, by, flat, plain = c[1:5]
        z = "%s" % (float(D(a[2]) / K - frame[0][2]) if level(frame) else float(D(a[2]) / K))
        print('(setq a (list %s %s %s)) (say "%d" a)' % (float(D(a[0]) / K), float(D(a[1]) / K), z, k))
        print('(setq a (mapcar \'+ a %s)) (say "%d" a) (setq a (mapcar \'+ a %s)) (say "%d" a) (say "%d" %s)' % (pt(by), k, pt(flat), k, k, pt(plain)))
    print("(close F) (princ)")


def main():
    all_cases = cases()
    if sys.argv[1:] == ["lisp"]:
        lisp(all_cases)
        return
    solved = [solve(c) for c in all_cases]
    if TEXT.exists():
        theirs = [[D(v) for v in row.split()] for row in TEXT.read_text().split("\n") if row.strip()]
        mine = [(k, *p) for k, (_, points) in enumerate(solved) for p in points]
        assert len(theirs) == len(mine)
        gaps = [max(abs(p - q) for p, q in zip(a[1:], b[1:])) for a, b in zip(theirs, mine)]
        print("AutoCAD: %d points, %d more than 1e-6 off, worst %.2g ft" % (len(gaps), sum(g > D("1e-6") for g in gaps), max(gaps)), file=sys.stderr)
        for g, m in zip(gaps, mine):
            if g > D("1e-6"):
                print("  case", m[0], all_cases[m[0]][0], "%.3g" % g, file=sys.stderr)
    print("// Written by HandMathUcs.py. What is typed is in thousandths and degrees; places are in feet.")
    for c, (frame, points) in zip(all_cases, solved):
        steps, a, by, flat, plain, other = c
        print("CASE(%s)" % str(level(frame)).lower())
        for how in steps:
            if how[0] == "O":
                print("ORIGIN(%d, %d, %d)" % how[1])
            elif how[0] == "3":
                print("THREE(%s)" % ", ".join("%d, %d, %d" % p for p in how[1:]))
            elif how[0] == "ZA":
                print("ZAXIS(%s)" % ", ".join("%d, %d, %d" % p for p in how[1:]))
            else:
                print("TURN(%s, %s)" % how)
        print("TYPE(%d, %d, %d,  %d, %d, %d,  %d, %d,  %d, %d, %d)" % (*a, *by, *flat, *other))
        for p in points:
            print("AT(%s)" % ", ".join(out(v) for v in p))


if __name__ == "__main__":
    main()
