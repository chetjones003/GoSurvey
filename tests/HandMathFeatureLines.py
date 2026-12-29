"""Writes HandMathFeatureLines.inc: the answer key for feature line stations, grades and elevation points (issue #1908).

Same outlines as HandMathAreas.py, given elevations in thousandths. Station = plan distance along the line, arcs included;
grade = rise over that distance. HandMathFeatureLines.ps1 checks it by deflection angles instead.
Run: python tests/HandMathFeatureLines.py > tests/HandMathFeatureLines.inc
"""
import random
from decimal import ROUND_HALF_UP, Decimal as D

from HandMathAreas import out, shapes


def shown(v, places):
    if v is None:
        return "-"
    v = v.quantize(D(1).scaleb(-places), ROUND_HALF_UP)
    return format(abs(v) if v == 0 else v, "f")


if __name__ == "__main__":
    print("// Written by HandMathFeatureLines.py. Do not edit.")
    rng = random.Random(88)
    for shape in shapes():
        n = len(shape.corners)
        steep = rng.choice((500, 20000, 300000))
        base = rng.choice((0, 812345, -45678, 5280123))
        z = [base + rng.randint(-steep, steep) for _ in range(n)]
        if rng.random() < 0.2:
            z[1] = z[0]  # dead level
        print("LINE(%s)" % ("true" if shape.closed else "false"))
        for (e, north, bulge), h in zip(shape.corners, z):
            print("VERT(%d, %d, %d, %d)" % (e, north, bulge, h))
        lengths = [leg.length for leg in shape.legs]
        starts = [sum(lengths[:i], D(0)) for i in range(n)]
        grades = [D(z[(i + 1) % n] - z[i]) / 10 / lengths[i] for i in range(len(lengths))]
        for i in range(n):
            ahead = grades[i] if i < len(grades) else None
            back = grades[i - 1] if i or shape.closed else None
            length = lengths[i] if i < len(lengths) else D(0)
            print('ROW(%s, %s, "%s", "%s", "%s", "%s")' % (out(starts[i]), out(length), shown(starts[i], 3),
                                                           shown(length, 3), shown(back, 2), shown(ahead, 2)))
        for i, length in enumerate(lengths):  # one new point on every leg
            low, high = int(starts[i] * 1000) + 20, int((starts[i] + length) * 1000) - 20
            s = rng.randint(low, high)
            print("ADDED(%d, %d, %s, %s)" % (s, base + rng.randint(-steep, steep), *map(out, shape.at(D(s) / 1000))))
        for i, length in enumerate(lengths):
            g = rng.randint(-33000, 33000)
            print("GRADED(%d, %s)" % (g, out(D(z[i]) / 1000 + D(g) / 100000 * length)))
