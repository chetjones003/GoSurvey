"""Writes HandMathPdf.inc: what a PDF sheet's dimensions, calibration and scale checks read (issue #1908).

Worked in 60-digit decimals from spots on the sheet in sixteenths of a point (72 points to the inch) and the scale the
sheet states. HandMathPdf.ps1 confirms the answers by other formulas.
Run: python tests/HandMathPdf.py > tests/HandMathPdf.inc
"""
import random
from decimal import Decimal as D
from fractions import Fraction as F

from HandMathCourses import PI
from HandMathTraverses import atan2

UNITS = [("in", F(254, 10000)), ("ft", F(3048, 10000)), ("yd", F(9144, 10000)), ("mi", F(1609344, 1000)),
         ("mm", F(1, 1000)), ("cm", F(1, 100)), ("m", F(1)), ("km", F(1000))]
# The paper's length and unit, then the ground's: architectural, engineering and metric sheets.
SCALES = [(F(1, 16), 0, 1, 1), (F(3, 32), 0, 1, 1), (F(1, 4), 0, 1, 1), (F(3), 0, 1, 1), (F(1), 0, 20, 1), (F(1), 0, 50, 1),
          (F(1), 0, 100, 1), (F(1), 0, 200, 1), (F(1), 4, F(1, 2), 6), (F(1), 4, F(1, 100), 6), (F(1), 4, F(2), 6),
          (F(2), 5, F(3, 10), 7), (F(1), 0, F(1, 4), 3), (F(3), 0, F(100), 2)]


def dec(f):
    return D(f.numerator) / D(f.denominator)


def exact(f):
    """A number C++ reads to its nearest double."""
    return "%.20f" % dec(F(f))


def length(p, q):
    return dec(F((p[0] - q[0]) ** 2 + (p[1] - q[1]) ** 2, 256)).sqrt()


def main():
    rng = random.Random(1908)
    print("// Written by HandMathPdf.py. Do not edit.")
    for i in range(280):
        paper, pu, ground, gu = SCALES[i % len(SCALES)]
        per = dec(F(ground) / (F(paper) * UNITS[pu][1] / F(254, 10000) * 72))  # ground units to a point
        places = 2 + i % 5
        spots = [(rng.randint(0, 2592 * 16), rng.randint(0, 1728 * 16)) for _ in range(3 + i % 6)]
        if i % 7 == 3:  # nearly straight on, and nearly doubled back
            spots[2] = (2 * spots[1][0] - spots[0][0] + rng.randint(-3, 3), 2 * spots[1][1] - spots[0][1] + rng.randint(-3, 3))
        if i % 7 == 5:
            spots[2] = (spots[0][0] + rng.randint(-3, 3), spots[0][1] + rng.randint(-3, 3))
        around = sum(length(spots[k - 1], spots[k]) for k in range(len(spots)))
        path = around - length(spots[-1], spots[0])
        area = dec(abs(sum(F(p[0] * q[1] - q[0] * p[1], 512) for p, q in zip(spots, spots[1:] + spots[:1]))))
        a, v, b = spots[:3]
        x1, y1, x2, y2 = a[0] - v[0], a[1] - v[1], b[0] - v[0], b[1] - v[1]
        angle = abs(atan2(D(x1 * y2 - y1 * x2), D(x1 * x2 + y1 * y2))) * 180 / PI
        answers = [length(spots[0], spots[1]) * per, path * per, area * per * per, around * per, angle]
        answers = [("%." + str(places) + "f") % x.quantize(D(1).scaleb(-places)) for x in answers]
        print('SHEET(%s, %d, %s, %d, %d, "%s", "%s", "%s", "%s", "%s")' % ((exact(paper), pu, exact(ground), gu, places) + tuple(answers)))
        for p in spots:
            print("SPOT(%d, %d)" % p)
        # A line of a stated length sets the scale; another is held to what it states.
        stated, off = F(rng.randint(1000, 900000), 1000), F(rng.randint(-700, 700), 100000)
        near = i % 8
        true = length(spots[1], spots[2]) / length(spots[0], spots[1]) * dec(stated * UNITS[gu][1] / UNITS[near][1])
        says = (true * dec(1 + off)).quantize(D("1e-9"))
        if says <= 0 or length(spots[0], spots[1]) < 5 or length(spots[1], spots[2]) < 5:
            continue
        print("CHECKED(%s, %d, %s, %.20f, %.15f)" % (exact(stated), near, says, true, (true - says) / says * 100))
    # Lengths as a drawing writes them.
    for i in range(120):
        feet, inch, den = rng.randint(0, 400), rng.randint(0, 11), 2 ** rng.randint(1, 6)
        num = rng.randrange(1, den, 2)
        value = feet + F(inch * den + num, 12 * den)
        for text in ("%d'-%d %d/%d\"" % (feet, inch, num, den), "%d' %d %d/%d\"" % (feet, inch, num, den)):
            print('SAYS(R"(%s)", 1, %s)' % (text, exact(value)))
        whole = F(rng.randint(1, 9999999), 10 ** rng.randint(0, 4))
        unit = i % 8
        print('SAYS(R"(%s %s)", %d, %s)' % (("%f" % dec(whole)), UNITS[unit][0], unit, exact(whole)))


main()
