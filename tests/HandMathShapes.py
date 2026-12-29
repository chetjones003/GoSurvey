"""Writes HandMathShapes.inc: the answer key for what Properties and QUICKSELECT say of shapes (issue #1908).

Circles, arcs, ellipses and splines from whole thousandths, whole thousandths of a ratio and tenths of a second, in 60-digit
decimals. A curve with no formula for its length is summed by the tanh-sinh rule, which shares nothing with the app's sum;
HandMathShapes.ps1 checks it by laying short chords along the curve.
Run: python tests/HandMathShapes.py > tests/HandMathShapes.inc
"""
import random
from decimal import Decimal as D, localcontext

from HandMathCourses import PI
from HandMathTraverses import sincos


def out(v):
    return format(v.quantize(D("1e-15")), "f")


def rule():
    """Places (from either end, as a share of the way) and weights of the tanh-sinh rule."""
    h, rows = D(1) / 32, []
    for k in range(-160, 161):
        t = k * h
        s = PI / 2 * (t.exp() - (-t).exp()) / 2
        c = (s.exp() + (-s).exp()) / 2
        rows.append(((-abs(s)).exp() / (2 * c), k > 0, h * PI / 2 * ((t.exp() + (-t).exp()) / 2) / (c * c) / 2))
    return [r for r in rows if r[2] > D("1e-32")]


def once(speed, a, b):
    return sum(w * speed((b - share * (b - a)) if late else (a + share * (b - a))) for share, late, w in RULE) * (b - a)


def total(speed, a, b, whole=None):
    """Halves the way until halving changes nothing: a spline can all but stop and turn back somewhere along it."""
    whole = once(speed, a, b) if whole is None else whole
    m = (a + b) / 2
    left, right = once(speed, a, m), once(speed, m, b)
    if abs(left + right - whole) <= abs(whole) * D("1e-19"):
        return left + right
    return total(speed, a, m, left) + total(speed, m, b, right)


RULE = rule()


def ellipse_length(major, minor, start, sweep):
    lo, hi = min(start, start + sweep), max(start, start + sweep)
    marks = [lo] + [k * PI / 2 for k in range(-9, 10) if lo < k * PI / 2 < hi] + [hi]

    def speed(t):
        s, c = sincos(t)
        return (major * major * s * s + minor * minor * c * c).sqrt()
    return sum(total(speed, a, b) for a, b in zip(marks, marks[1:]))


def cubics_length(pieces):
    """Length of cubic pieces, each axis (c0, c1, c2, c3) in powers of its own 0 to 1."""
    return sum(total(lambda t: sum((c[1] + t * (2 * c[2] + 3 * t * c[3])) ** 2 for c in piece).sqrt(), D(0), D(1)) for piece in pieces)


def b_spline(points, closed):
    """The pieces of a uniform cubic: closed round its points, or open and starting and ending on the outer two."""
    n = len(points)
    knots = [D(k) for k in range(n + 7)] if closed else [D(0)] * 3 + [D(k) for k in range(n - 2)] + [D(n - 3)] * 3
    if closed:
        points = points + points[:3]

    def at(span, u, axis):  # de Boor
        d = [D(points[span - 3 + j][axis]) for j in range(4)]
        for r in range(1, 4):
            for j in range(3, r - 1, -1):
                lo, hi = knots[span - 3 + j], knots[span + 1 + j - r]
                a = (u - lo) / (hi - lo)
                d[j] = (1 - a) * d[j - 1] + a * d[j]
        return d[3]
    pieces = []
    for span in range(3, len(points)):
        lo, hi = knots[span], knots[span + 1]
        piece = []
        for axis in range(2):
            v = [at(span, lo + (hi - lo) * k / 3, axis) for k in range(4)]  # four places fix a cubic
            d1, d2, d3 = v[1] - v[0], v[2] - 2 * v[1] + v[0], v[3] - 3 * v[2] + 3 * v[1] - v[0]
            piece.append((v[0], 3 * (d1 - d2 / 2 + d3 / 3), 9 * (d2 / 2 - d3 / 2), 27 * d3 / 6))
        pieces.append(piece)
    return pieces


def natural(points):
    """The natural cubic through points, by its second derivatives, the parameter being distance along the chords."""
    n = len(points)
    h = [(D(b[0] - a[0]) ** 2 + D(b[1] - a[1]) ** 2).sqrt() for a, b in zip(points, points[1:])]
    pieces = [[None, None] for _ in h]
    for axis in range(2):
        y = [D(p[axis]) for p in points]
        diagonal, right = [D(0)] * n, [D(0)] * n
        m = [D(0)] * n
        for i in range(1, n - 1):
            diagonal[i] = 2 * (h[i - 1] + h[i])
            right[i] = 6 * ((y[i + 1] - y[i]) / h[i] - (y[i] - y[i - 1]) / h[i - 1])
            if i > 1:
                f = h[i - 1] / diagonal[i - 1]
                diagonal[i] -= f * h[i - 1]
                right[i] -= f * right[i - 1]
        for i in range(n - 2, 0, -1):
            m[i] = (right[i] - (h[i] * m[i + 1] if i < n - 2 else 0)) / diagonal[i]
        for i, w in enumerate(h):
            pieces[i][axis] = (y[i], y[i + 1] - y[i] - w * w * (2 * m[i] + m[i + 1]) / 6, w * w * m[i] / 2, w * w * (m[i + 1] - m[i]) / 6)
    return pieces


def main():
    rng = random.Random(1911)
    tenth = PI / 180 / 36000
    corner = lambda: (rng.choice((0, 13400000000, 2345678901)) + rng.randint(-900000, 900000), rng.choice((0, 7100000000)) + rng.randint(-900000, 900000))
    size = lambda: int(10 ** rng.uniform(2.5, 6.5))
    print("// Written by HandMathShapes.py. Do not edit.")
    for _ in range(30):
        r = size()
        print(f"ROUND({corner()[0]}LL, {corner()[1]}LL, {r}, {out(2 * PI * r / 1000)}, {out(PI * r * r / 10 ** 6)})")
    for _ in range(40):
        r, sweep = size(), rng.randint(1000, 12950000) * rng.choice((1, -1))
        print(f"BEND({corner()[0]}LL, {corner()[1]}LL, {r}, {rng.randint(0, 12959999)}, {sweep}, {out(D(r) / 1000 * abs(sweep) * tenth)})")
    for k in range(60):
        dx, dy = size() * rng.choice((1, -1)), size() * rng.choice((1, -1)) if k % 4 else 0
        ratio = rng.choice((1, 2, 10, 1000, rng.randint(20, 999), rng.randint(20, 999), rng.randint(300, 999)))
        start, sweep = (0, 12960000) if k % 2 else (rng.randint(0, 12959999), rng.randint(3000, 12900000) * rng.choice((1, -1)))
        major = (D(dx) ** 2 + D(dy) ** 2).sqrt() / 1000
        minor = major * ratio / 1000
        turn = abs(sweep) * tenth
        area = PI * major * minor if k % 2 else major * minor / 2 * (turn - sincos(turn)[0])
        print(f"OVAL({corner()[0]}LL, {corner()[1]}LL, {dx}, {dy}, {ratio}, {start}, {sweep}, {out(major)}, {out(minor)}, "
              f"{out(ellipse_length(major, minor, start * tenth, sweep * tenth))}, {out(area)})")
    for k in range(45):
        kind = ("open", "closed", "fit")[k % 3]
        x, y = corner()
        scale = size()
        points = [(x + rng.randint(-scale, scale), y + rng.randint(-scale, scale)) for _ in range(rng.randint(4, 9))]
        near = [(a - x, b - y) for a, b in points]
        pieces = natural(near) if kind == "fit" else b_spline(near, kind == "closed")
        print(f"FLOWING({k % 3}, {out(cubics_length(pieces) / 1000)})")
        for a, b in points:
            print(f"THROUGH({a}LL, {b}LL)")


if __name__ == "__main__":
    with localcontext() as c:
        c.prec = 40
        main()
