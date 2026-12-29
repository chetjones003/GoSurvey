"""Writes HandMathSlopes.inc: what DIST must say between two points at different heights (issue #1908).

Worked out with 60-digit decimals from whole thousandths; halves round away from zero, as by hand. HandMathSlopes.ps1
works every line again with whole numbers only.
Run: python tests/HandMathSlopes.py > tests/HandMathSlopes.inc
"""
import random
from decimal import ROUND_HALF_UP, Decimal as D, getcontext

getcontext().prec = 60


def text(v, places):
    out = format(v.quantize(D(1).scaleb(-places), ROUND_HALF_UP), "f")
    return out[1:] if out.startswith("-") and not out.strip("-0.") else out


def in_doubt(v, places):
    """The last digit hangs on less than the coordinates themselves are good to; an exact half does not."""
    scaled = v.scaleb(places) + D("0.5")
    off = abs(scaled - scaled.to_integral_value())
    return D("1e-30") < off < D("4e-8").scaleb(places)


def main():
    rnd = random.Random(1909)
    print("// Written by HandMathSlopes.py. Do not edit.")
    written = 0
    while written < 600:
        reach = rnd.choice((900, 20000, 500000, 9000000))
        e, n = (0, 0) if written % 2 else (2103403776, 13402957250)
        z = rnd.randint(-300000, 9000000)
        de, dn = rnd.randint(-reach, reach), rnd.randint(-reach, reach)
        dz = rnd.choice((rnd.randint(-reach, reach), rnd.randint(-900, 900), 0))
        if rnd.random() < 0.15:
            de = 0
        if rnd.random() < 0.15:
            dn = 0
        places = rnd.randint(0, 5)
        run = (D(de) ** 2 + D(dn) ** 2).sqrt() / 1000
        rise = D(dz) / 1000
        slope = (run * run + rise * rise).sqrt()
        if slope == 0 or 0 < run < D("0.02"):
            continue
        doubts = [(run, places), (slope, places)]
        if run == 0:
            grade = "vertical: horiz %s  vert %s. No grade." % (text(run, places), text(rise, places))
        elif dz == 0:
            grade = "level (0.00%%)  horiz %s  vert %s" % (text(run, places), text(rise, places))
        else:
            doubts += [(rise / run * 100, 2), (run / abs(rise), 2)]
            grade = "grade %s%%  slope %s:1  horiz %s  vert %s" % (text(rise / run * 100, 2), text(run / abs(rise), 2), text(run, places), text(rise, places))
        if any(in_doubt(*d) for d in doubts):
            continue
        grade = grade.replace("%%", "%")
        print('SLOPE(%dLL, %dLL, %d, %d, %d, %d, %d, "dX = %s  dY = %s  dZ = %s  slope dist = %s", "%s")'
              % (e, n, z, de, dn, dz, places, text(D(de) / 1000, places), text(D(dn) / 1000, places), text(rise, places), text(slope, places), grade))
        written += 1


if __name__ == "__main__":
    main()
