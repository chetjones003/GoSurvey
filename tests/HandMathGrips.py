"""Writes HandMathGrips.inc: what lines, circles, arcs, polylines and dimensions become when a grip is dragged (issue #1908).

An arc whose end moves goes on through its old middle and its other end; so does each polyline arc beside a moved corner. A
dimension's line goes on through the end it had at the second point. AutoCAD breaks the arc rule in one place: when the side
that closes a polyline is dragged, the arc leaving the first corner keeps its bulge, so the same shape drawn from another
corner comes out differently. The key does not follow it there; the referee expects it. Places in thousandths, angles in thousandths of a degree,
50-digit decimals. Circles come from two bisectors, bulges from the angle seen at the middle (no trigonometry).
The referee is HandMathGripsAutoCAD.txt: AutoCAD 2025 moving the same grips. The tally goes to stderr.
Run: python tests/HandMathGrips.py > tests/HandMathGrips.inc
     python tests/HandMathGrips.py cases > cases.txt
     pwsh tools/autocad-transform-oracle/run-grips-oracle.ps1 cases.txt tests/HandMathGripsAutoCAD.txt
"""
import pathlib
import random
import sys
from decimal import ROUND_HALF_UP, Decimal as D, getcontext

from HandMathCourses import PI
from HandMathTraverses import atan2, sincos

getcontext().prec = 50
TEXT = pathlib.Path(__file__).with_name("HandMathGripsAutoCAD.txt")
PLACES = [((0, 0), (0, 0)), ((0, 0), (12345, -67890)), ((3400000, 2100000), (3403776123, 2106543210)),
          ((13400000, 7100000), (13399723050, 7100877844))]


def less(a, b):
    return a[0] - b[0], a[1] - b[1]


def cross(a, b):
    return a[0] * b[1] - a[1] * b[0]


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1]


def size(a):
    return dot(a, a).sqrt()


def ft(p):
    return D(p[0]) / 1000, D(p[1]) / 1000


def centre(a, m, b):
    """The spot as far from a as from m and from b."""
    p, q = less(m, a), less(b, a)
    d = 2 * cross(p, q)
    return a[0] + (dot(p, p) * q[1] - dot(q, q) * p[1]) / d, a[1] + (dot(q, q) * p[0] - dot(p, p) * q[0]) / d


def bulge(a, m, b):
    """Of the arc from a through m to b: positive counter-clockwise."""
    p, q = less(a, m), less(b, m)
    return (size(p) * size(q) + dot(p, q)) / cross(q, p)


def well_off(a, m, b):
    """Not in line, nor on top of each other: AutoCAD's own rounding stays small."""
    p, q = less(a, m), less(b, m)
    return min(size(p), size(q), size(less(a, b))) > D("0.2") and abs(cross(p, q)) > D("0.03") * size(p) * size(q)


def middle(a, b, k):
    return (a[0] + b[0] + k * (b[1] - a[1])) / 2, (a[1] + b[1] - k * (b[0] - a[0])) / 2


# Each case is (origin, words for AutoCAD, macros of what is drawn, the grip's place, where it goes, macros of the answer, numbers to referee).
def f(v):
    return format(D(v).quantize(D("1e-30")), "f")


def macro(name, *values):
    return "%s(%s)" % (name, ", ".join(v if isinstance(v, str) else f(v) if isinstance(v, D) else str(v) for v in values))


def arcs(rng):
    for i in range(72):
        origin, at = PLACES[i % 4]
        while True:
            c = tuple(v + rng.randint(-90000, 90000) for v in at)
            r, start, sweep = rng.randint(3000, 400000), rng.randint(0, 359999), rng.randint(5000, 350000)
            faces = -1 if i % 5 == 4 else 1  # -1: mirrored, so its angles run the other way from west
            mid, spots = ft(c), []
            for k in (D(0), D("0.5"), D(1)):
                s, co = sincos((start + sweep * k) * PI / 180000 % (2 * PI))
                spots.append((mid[0] + faces * co * r / 1000, mid[1] + s * r / 1000))
            which = (1, 2, 1, 2, 0)[i % 5 if i % 5 < 4 else i // 5 % 3]
            grip = [mid, spots[0], spots[2]][which]
            goes = tuple(round(v * 1000) + rng.randint(-r, r) for v in grip)
            to = ft(goes)
            if which == 0:
                ends, about, radius, turn = [(s[0] + to[0] - mid[0], s[1] + to[1] - mid[1]) for s in spots[::2]], to, D(r) / 1000, sweep * PI / 180000
            else:
                a, b = (to, spots[2]) if which == 1 else (spots[0], to)
                if not well_off(a, spots[1], b):
                    continue
                way = bulge(a, spots[1], b) * faces
                ends = [a, b] if way > 0 else [b, a]
                about = centre(a, spots[1], b)
                radius, turn = size(less(a, about)), 4 * atan2(abs(way), D(1))
            break
        yield (origin, ["ARC", *map(f, (*mid, D(r) / 1000, start * PI / 180000, (start + sweep) * PI / 180000)), str(faces)],
               [macro("ARC", *c, r, start * PI / 180000, sweep * PI / 180000, faces)], grip, goes,
               [macro("IS_ARC", *about, radius, *ends[0], *ends[1], turn)], [*about, radius, *ends[0], *ends[1]])


def polylines(rng):
    for i in range(120):
        origin, at = PLACES[i % 4]
        n, closed, faces = rng.randint(2, 6), i // 4 % 2, -1 if i % 7 == 3 else 1
        while True:
            corners, bulges = [at], [D(rng.choice((0, rng.randint(-1500000, 1500000), rng.randint(-900000, 900000)))) / 1000000 for _ in range(n)]
            for _ in range(n - 1):
                corners.append(tuple(v + rng.choice((-1, 1)) * rng.randint(5000, 60000) for v in corners[-1]))
            if not closed:
                bulges[-1] = D(0)
            p = [ft(c) for c in corners]
            legs = range(n if closed else n - 1)
            # Seen from above, a mirrored polyline's arcs bend the other way.
            mids = {k: middle(p[k], p[(k + 1) % n], bulges[k] * faces) for k in legs}
            which = rng.randrange(n + len(legs))
            if n == 2 and which == 3 and bulges[1] == 0:
                continue  # the way back along the same line: its middle is the other leg's
            now, new = list(p), list(bulges)
            grip = p[which] if which < n else mids[which - n]
            goes = tuple(round(v * 1000) + rng.randint(-40000, 40000) for v in grip)
            to = ft(goes)
            if which >= n and bulges[which - n]:
                leg = which - n
                fits = [(p[leg], to, p[(leg + 1) % n])]
                if not well_off(*fits[0]):
                    continue
                new[leg] = bulge(*fits[0]) * faces
            else:
                moved = [which] if which < n else [which - n, (which - n + 1) % n]
                for k in moved:
                    now[k] = (p[k][0] + to[0] - grip[0], p[k][1] + to[1] - grip[1])
                fits = {k: (now[k], mids[k], now[(k + 1) % n]) for k in legs if bulges[k] and (k in moved or (k + 1) % n in moved)}
                if not all(well_off(*v) for v in fits.values()):
                    continue
                for k, v in fits.items():
                    new[k] = bulge(*v) * faces
            if any(size(less(now[k], now[(k + 1) % n])) < D("0.2") for k in legs):
                continue
            # No other grip sits on the one dragged.
            grips = p + [mids[k] for k in legs if not (n == 2 and k == 1 and bulges[1] == 0)]
            if sum(size(less(g, grip)) < D("0.5") for g in grips) > 1:
                continue
            break
        theirs = list(new)
        if which == 2 * n - 1 and not bulges[-1]:
            theirs[0] = bulges[0]
        yield (origin, ["PLINE", str(closed), str(faces)] + [f(v) for q, b in zip(p, bulges) for v in (*q, b)],
               [macro("PLINE", closed, faces)] + [macro("CORNER", *c, b) for c, b in zip(corners, bulges)], grip, goes,
               ["IS_PLINE()"] + [macro("IS_CORNER", *q, b) for q, b in zip(now, new)], [v for q, b in zip(now, theirs) for v in (*q, b)])


def dims(rng):
    for i in range(60):
        origin, at = PLACES[i % 4]
        kind, which = "AHV"[i % 3], rng.randrange(4)
        way = {"H": (D(1), D(0)), "V": (D(0), D(1))}
        while True:
            a = tuple(v + rng.randint(-90000, 90000) for v in at)
            b, on = (tuple(v + rng.randint(-90000, 90000) for v in a) for _ in range(2))
            goes = None
            p = [ft(a), ft(b)]

            def line(p, through):
                """The line's two ends, and the length measured."""
                along = way.get(kind) or less(p[1], p[0])
                k = dot(along, along)
                feet = [(through[0] + along[0] * dot(less(q, through), along) / k, through[1] + along[1] * dot(less(q, through), along) / k) for q in p]
                return feet, size(less(*feet))
            feet, was = line(p, ft(on))
            grip = (p + feet)[which]
            goes = tuple(round(v * 1000) + rng.randint(-40000, 40000) for v in grip)
            to = ft(goes)
            if which < 2:
                p[which] = to
                new, length = line(p, feet[1])
            else:
                new, length = line(p, (feet[1][0] + to[0] - grip[0], feet[1][1] + to[1] - grip[1]))
            # Both must be long enough to measure, and the line clear of the points.
            tie = length * 10000 % 1
            if min(was, length) > 1 and size(less(feet[1], ft(b))) > 1 and size(less(feet[0], ft(a))) > 1 and abs(tie - D("0.5")) > D("0.01"):
                break
        yield (origin, ["DIM", kind, *map(f, (*ft(a), *ft(b), *ft(on))), str(which)],
               [macro("DIM", "'%s'" % kind, *a, *b, *on, which)], grip, goes,
               [macro("IS_DIM", *p[0], *p[1], *new[0], *new[1], '"%s"' % length.quantize(D("0.0001"), ROUND_HALF_UP))], [*p[0], *p[1], *new[1], length])


def simple(rng):
    for i in range(24):
        origin, at = PLACES[i % 4]
        a = tuple(v + rng.randint(-90000, 90000) for v in at)
        if i % 2:
            b = tuple(v + rng.randint(2000, 90000) for v in a)
            which = i // 2 % 2
            goes = tuple(v + rng.randint(-40000, 40000) for v in (a, b)[which])
            ends = [ft(goes), ft(b)] if which == 0 else [ft(a), ft(goes)]
            yield (origin, ["LINE", *map(f, (*ft(a), *ft(b)))], [macro("LINE", *a, *b)], ft((a, b)[which]), goes,
                   [macro("IS_LINE", *ends[0], *ends[1])], [*ends[0], *ends[1]])
            continue
        r, which = rng.randint(2000, 90000), i // 2 % 5
        side = ((0, 0), (1, 0), (0, 1), (-1, 0), (0, -1))[which]
        grip = (a[0] + side[0] * r, a[1] + side[1] * r)
        goes = tuple(v + rng.randint(-40000, 40000) for v in grip)
        mid, radius = (ft(goes), D(r) / 1000) if which == 0 else (ft(a), size(less(ft(goes), ft(a))))
        yield (origin, ["CIRCLE", *map(f, (*ft(a), D(r) / 1000))], [macro("CIRCLE", *a, r)], ft(grip), goes,
               [macro("IS_CIRCLE", *mid, radius)], [*mid, radius])


def referee(every):
    rows = TEXT.read_text().split("\n")
    seen = {}
    for number, case in enumerate(every):
        words = next(r for r in rows if r.startswith("CASE %d " % number)).split()[2:]
        kind = words[0]
        got = [D(w) for w in words[1:]]
        assert kind == case[1][0] and len(got) == len(case[6]), (number, words)
        # An arc's centre is only as sure as its radius is long: AutoCAD works in doubles, millions of feet out.
        off = max(abs(g - w) for g, w in zip(got, case[6])) / (max(D(1), case[6][2]) if kind == "ARC" else 1)
        seen.setdefault(kind, []).append((off, number))
    for kind, offs in seen.items():
        worst, number = max(offs)
        print("%s: %d cases, AutoCAD within %.1e (case %d)" % (kind, len(offs), worst, number), file=sys.stderr)
        assert worst < D("1e-7"), (kind, number)


if __name__ == "__main__":
    rng = random.Random(190805)
    every = [case for make in (arcs, polylines, dims, simple) for case in make(rng)]
    if sys.argv[1:] == ["cases"]:
        for case in every:
            print(" ".join(case[1]), "|", *map(f, case[3]), "|", *map(f, ft(case[4])))
        sys.exit()
    print("// Written by HandMathGrips.py. Do not edit.")
    for origin, _, drawn, grip, goes, answer, _ in every:
        print(macro("CASE", *origin))
        print("\n".join(drawn))
        print(macro("DRAG", *grip, *goes))
        print("\n".join(answer))
    referee(every)
