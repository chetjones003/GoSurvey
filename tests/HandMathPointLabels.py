"""Writes HandMathPointLabels.inc: what survey point labels must print, in the drawing's units and in metres, feet and
inches (issue #1908).

A US survey foot is 1200/3937 m, an international one 0.3048 m, and an inch a twelfth of the drawing's foot. Exact
fractions; halves round away from zero, as by hand. HandMathPointLabels.ps1 works every number again with whole numbers.
Run: python tests/HandMathPointLabels.py > tests/HandMathPointLabels.inc
"""
import random
from fractions import Fraction as F

FOOT = {"us": F(1200, 3937), "intl": F(3048, 10000)}


def text(v, places):
    scaled = abs(v) * 10 ** places
    n = (2 * scaled.numerator + scaled.denominator) // (2 * scaled.denominator)
    digits = str(n).rjust(places + 1, "0")
    out = digits[:-places] + "." + digits[-places:] if places else digits
    return "-" + out if v < 0 and n else out


def in_doubt(v, places):
    """The last digit hangs on less than a double holds of a state-plane number; an exact half does not."""
    scaled = abs(v) * 10 ** places + F(1, 2)
    off = abs(scaled - round(scaled))
    return 0 < off < (F(4, 10 ** 9) + abs(v) * F(6, 10 ** 16)) * 10 ** places


def main():
    rnd = random.Random(1910)
    print("// Written by HandMathPointLabels.py. Do not edit.")
    written = 0
    while written < 480:
        foot = rnd.choice(("us", "intl"))
        code = rnd.choice((2, 2, 6, 1))  # INSUNITS: feet, metres, inches
        unit = {2: FOOT[foot], 6: F(1), 1: F(254, 10000)}[code]
        feet = FOOT["intl"] if code == 1 else FOOT[foot]
        plane = rnd.random() < 0.7
        e = rnd.randint(1900000000, 2600000000) if plane else rnd.randint(-9999999, 9999999)
        n = rnd.randint(4000000000, 14000000000) if plane else rnd.randint(-9999999, 9999999)
        z = rnd.randint(-300000, 9000000)
        places = rnd.randint(0, 5)
        cells, sure = [], True
        for mils in (n, e, z):
            for target in (unit, F(1), feet, feet / 12):
                v = F(mils, 1000) * unit / target
                sure = sure and not in_doubt(v, places)
                cells.append(text(v, places))
        if not sure:
            continue
        print('LABEL(%d, %s, %dLL, %dLL, %dLL, %d, "%s")' % (code, "true" if foot == "us" else "false", e, n, z, places, " ".join(cells)))
        written += 1


if __name__ == "__main__":
    main()
