"""Writes HandMathGrips.inc: what lines, circles, arcs, polylines and dimensions become when a grip is dragged (issue #1908).

An arc whose end moves goes on through its old middle and its other end; so does each polyline arc beside a moved corner. A
dimension's line goes on through the end it had at the second point. AutoCAD differs in two places: when the side that
closes a polyline is dragged, the arc leaving the first corner keeps its bulge, so the same shape drawn from another corner
comes out differently; and a mirrored arc's centre goes west when it is dragged east. The key follows neither; the referee
expects both. A tilted arc's plane slides along the way it faces until the dragged end is where it was dropped. Places in thousandths, angles in thousandths of a degree,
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


# Each case is (origin, words for AutoCAD, macros of what is drawn, the grip's place, where it goes, macros of the answer, numbers to
# referee: all the test checks, what is being tried).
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
            which = i % 3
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
        # AutoCAD sends the centre of a mirrored arc as far west as it was dragged east. Here it goes where it was dropped.
        back = -2 * (to[0] - mid[0]) if which == 0 and faces < 0 else 0
        yield (origin, ["ARC", *map(f, (*mid, D(r) / 1000, start * PI / 180000, (start + sweep) * PI / 180000)), str(faces)],
               [macro("ARC", *c, r, start * PI / 180000, sweep * PI / 180000, faces)], grip, goes,
               [macro("IS_ARC", *about, radius, *ends[0], *ends[1], turn)], [about[0] + back, about[1], radius, ends[0][0] + back, ends[0][1], ends[1][0] + back, ends[1][1], turn],
               ("mirrored arc" if faces < 0 else "arc", ("centre", "start", "end")[which]))


def along(p, *steps):
    """p moved k times v for each (k, v)."""
    return tuple(p[i] + sum(k * v[i] for k, v in steps) for i in range(3))


def dot3(a, b):
    return sum(x * y for x, y in zip(a, b))


def tilted(rng):
    """Arcs in a leaning plane, an end dragged level. The centre is left out: AutoCAD does not put it where it is dropped."""
    for i in range(48):
        origin, at = PLACES[i % 4]
        which, up = 1 + i // 4 % 2, 1 if i // 8 % 2 else -1
        while True:
            lean = [rng.randint(-5, 5), rng.randint(-5, 5), up * rng.randint(1, 5)]
            if not (lean[0] or lean[1]):
                continue
            k = D(dot3(lean, lean)).sqrt()
            n = tuple(v / k for v in lean)
            k = D(lean[0] ** 2 + lean[1] ** 2).sqrt()
            u = (-lean[1] / k, lean[0] / k, D(0))  # level, as DXF's arbitrary axis has it
            v = (-n[2] * u[1], n[2] * u[0], n[0] * u[1] - n[1] * u[0])
            c = (*(q + rng.randint(-90000, 90000) for q in at), rng.randint(-200000, 5000000))
            r, start, sweep = rng.randint(3000, 200000), rng.randint(0, 359999), rng.randint(20000, 340000)
            mid = tuple(D(q) / 1000 for q in c)
            flat = []
            for k in (D(0), D("0.5"), D(1)):
                s, co = sincos((start + sweep * k) * PI / 180000 % (2 * PI))
                flat.append((co * r / 1000, s * r / 1000))
            spots = [along(mid, (p, u), (q, v)) for p, q in flat]
            grip = spots[0 if which == 1 else 2]
            # Seen from above, no other grip sits on the one dragged.
            if any(size(less(grip, q)) < D("0.5") for q in (mid, spots[2 if which == 1 else 0])):
                continue
            goes = tuple(round(q * 1000) + rng.randint(-r, r) for q in grip[:2])
            off = tuple(p - q for p, q in zip((*ft(goes), grip[2]), mid))
            to, rise = (dot3(off, u), dot3(off, v)), dot3(off, n)
            a, b = (to, flat[2]) if which == 1 else (flat[0], to)
            if not well_off(a, flat[1], b):
                continue
            way = bulge(a, flat[1], b)
            ends = [a, b] if way > 0 else [b, a]
            about = centre(a, flat[1], b)
            break
        radius, turn = size(less(a, about)), 4 * atan2(abs(way), D(1))
        where = [q for p in (about, *ends) for q in along(mid, (p[0], u), (p[1], v), (rise, n))]
        answer = [*where[:3], radius, *where[3:], turn]
        yield (origin, ["TILTED", *map(f, (*mid, D(r) / 1000, start * PI / 180000, (start + sweep) * PI / 180000, *n))],
               [macro("TILTED", *c, r, start * PI / 180000, sweep * PI / 180000, *n)], grip, goes, [macro("IS_TILTED", *answer)], answer,
               ("tilted arc facing " + ("up" if up > 0 else "down"), ("", "start", "end")[which]))


WAYS = ("corner beside none", "corner beside an arc", "arc's middle", "closing side", "side beside none", "side beside an arc")


def polylines(rng):
    for i in range(192):
        origin, at = PLACES[i % 4]
        faces, wanted = -1 if i // 4 % 2 else 1, WAYS[i // 8 % 6]
        while True:
            n, closed = rng.randint(2, 6), rng.randrange(2)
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
            what = WAYS[(1 if fits else 0) if which < n else 2 if bulges[which - n] else 3 if which == 2 * n - 1 else 5 if fits else 4]
            if what != wanted:
                continue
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
               ["IS_PLINE()"] + [macro("IS_CORNER", *q, b) for q, b in zip(now, new)], [v for q, b in zip(now, theirs) for v in (*q, b)],
               ("mirrored polyline" if faces < 0 else "polyline", what))


def dims(rng):
    for i in range(96):
        origin, at = PLACES[i % 4]
        kind, which = "AHV"[i % 3], i // 12 % 4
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
               [macro("IS_DIM", *p[0], *p[1], *new[0], *new[1], '"%s"' % length.quantize(D("0.0001"), ROUND_HALF_UP))], [*p[0], *p[1], *new[0], *new[1], length],
               ("dimension " + kind, ("first point", "second point", "line's first end", "line's second end")[which]))


def simple(rng):
    for i in range(80):
        origin, at = PLACES[i // 2 % 4]
        a = tuple(v + rng.randint(-90000, 90000) for v in at)
        if i % 2:
            b = tuple(v + rng.randint(2000, 90000) for v in a)
            which = i // 8 % 2
            goes = tuple(v + rng.randint(-40000, 40000) for v in (a, b)[which])
            ends = [ft(goes), ft(b)] if which == 0 else [ft(a), ft(goes)]
            yield (origin, ["LINE", *map(f, (*ft(a), *ft(b)))], [macro("LINE", *a, *b)], ft((a, b)[which]), goes,
                   [macro("IS_LINE", *ends[0], *ends[1])], [*ends[0], *ends[1]],
                   ("line", ("start", "end")[which]))
            continue
        r, which = rng.randint(2000, 90000), i // 2 % 5
        side = ((0, 0), (1, 0), (0, 1), (-1, 0), (0, -1))[which]
        grip = (a[0] + side[0] * r, a[1] + side[1] * r)
        goes = tuple(v + rng.randint(-40000, 40000) for v in grip)
        mid, radius = (ft(goes), D(r) / 1000) if which == 0 else (ft(a), size(less(ft(goes), ft(a))))
        yield (origin, ["CIRCLE", *map(f, (*ft(a), D(r) / 1000))], [macro("CIRCLE", *a, r)], ft(grip), goes,
               [macro("IS_CIRCLE", *mid, radius)], [*mid, radius],
               ("circle", ("centre", "east", "north", "west", "south")[which]))


def nothing_missed(every):
    """Every grip of everything drawn is tried at every place."""
    seen = {}
    for case in every:
        seen.setdefault(case[7][0], {}).setdefault(case[7][1], []).append(case[0])
    ways = {"arc": 3, "mirrored arc": 3, "tilted arc facing up": 2, "tilted arc facing down": 2, "polyline": 6, "mirrored polyline": 6,
            "dimension A": 4, "dimension H": 4, "dimension V": 4, "line": 2, "circle": 5}
    assert {k: len(v) for k, v in seen.items()} == ways, {k: {w: len(p) for w, p in v.items()} for k, v in seen.items()}
    for kind, tried in seen.items():
        for grip, places in tried.items():
            print("%s, %s: %d" % (kind, grip, len(places)), file=sys.stderr)
            assert len(set(places)) == 3 and places.count((0, 0)) >= 2, (kind, grip, places)


def referee(every):
    rows = TEXT.read_text().split("\n")
    seen = {}
    for number, case in enumerate(every):
        words = next(r for r in rows if r.startswith("CASE %d " % number)).split()[2:]
        kind = words[0]
        got = [D(w) for w in words[1:]]
        assert kind == case[1][0] and len(got) == len(case[6]), (number, words)
        want, first = list(case[6]), 0
        if kind in ("ARC", "TILTED"):
            seen.setdefault(kind + " angle", []).append((abs(got.pop() - want.pop()), number))
            # Its centre is only as sure as its radius is long: AutoCAD works in doubles, millions of feet out.
            first = 3 if kind == "ARC" else 4
            off = max(abs(g - w) for g, w in zip(got[:first], want[:first])) / max(D(1), want[first - 1])
            seen.setdefault(kind + " centre and radius, to its radius", []).append((off, number))
        seen.setdefault(kind, []).append((max(abs(g - w) for g, w in zip(got[first:], want[first:])), number))
    for kind, offs in seen.items():
        worst, number = max(offs)
        print("%s: %d cases, AutoCAD within %.1e (case %d)" % (kind, len(offs), worst, number), file=sys.stderr)
        assert worst < D("1e-7"), (kind, number)


if __name__ == "__main__":
    rng = random.Random(190805)
    every = [case for make in (arcs, tilted, polylines, dims, simple) for case in make(rng)]
    nothing_missed(every)
    if sys.argv[1:] == ["cases"]:
        for case in every:
            print(" ".join(case[1]), "|", *map(f, case[3]), "|", *map(f, (*ft(case[4]), *case[3][2:])))
        sys.exit()
    print("// Written by HandMathGrips.py. Do not edit.")
    for origin, _, drawn, grip, goes, answer, *_ in every:
        print(macro("CASE", *origin))
        print("\n".join(drawn))
        print(macro("DRAG", *grip[:2], *goes))
        print("\n".join(answer))
    referee(every)
