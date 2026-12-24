"""Writes HandMathAngles.inc: the angle at a corner, inside and outside, for corners of every width (issue #1908).

HandMathCourses.inc has neighbouring courses a degree or a right angle apart; these are 1 to 179 degrees. Same rules:
whole thousandths in, 60-digit decimals. HandMathAngles.ps1 confirms them by another formula.
Run: python tests/HandMathAngles.py > tests/HandMathAngles.inc
"""
import random
from decimal import Decimal as D

from HandMathCourses import azimuth, near_tie, text


def main():
    rng = random.Random(1911)
    print("// Written by HandMathAngles.py. Do not edit. Corner E, N, leg 1 dE, dN, leg 2 dE, dN, inside angle, outside angle.")
    written = 0
    while written < 400:
        e, n = (rng.randint(2000000000, 3000000000), rng.randint(7000000000, 14000000000)) if written % 2 else (0, 0)
        legs = []
        for _ in range(2):
            reach = rng.choice((9000, 400000, 20000000))
            legs.append((rng.randint(-reach, reach), rng.randint(-reach, reach)))
        short = min(D(a * a + b * b).sqrt() / 1000 for a, b in legs)
        if short < 1:
            continue
        turn = abs(azimuth(*legs[0]) - azimuth(*legs[1]))
        turn = 360 - turn if turn > 180 else turn
        if not 1 < turn < 179 or any(near_tie(t, p, D("3e-8") + D("4e-7") / short) for t in (turn, 360 - turn) for p in range(5)):
            continue
        print('ANGLE(%dLL, %dLL, %dLL, %dLL, %dLL, %dLL, "%s", "%s")' % (e, n, *legs[0], *legs[1], text(turn), text(360 - turn)))
        written += 1


if __name__ == "__main__":
    main()
