"""Writes HandMathDims.inc: what a dimension must say under a style that scales, rounds, adds alternate units or limits
(issue #1908). Whole thousandths and exact decimals, halves away from zero, as by hand. The rules (alternate units come from
the length itself, limits from the length as rounded) are what AutoCAD 2025 prints; its own answers are at the end of
HandMathDimTests.cpp.
Run: python tests/HandMathDims.py > tests/HandMathDims.inc
"""
import random
from decimal import ROUND_HALF_UP, Decimal as D, localcontext


def to(v, places):
    return v.quantize(D(1).scaleb(-places), ROUND_HALF_UP)


def nearest(v, step):
    return v if step == 0 else (v / step).quantize(D(1), ROUND_HALF_UP) * step


def text(v, places, feet):
    if not feet:
        return f"{to(v, places):f}"
    inches = to(v * 12, places)
    whole = int(inches // 12)
    rest = inches - 12 * whole
    return (f"{whole}'-" if whole else "") + f"{to(rest, places):f}" + '\\"'


def main():
    rng = random.Random(1912)
    print("// Written by HandMathDims.py. Do not edit.")
    for _ in range(900):
        mils = rng.choice((rng.randint(500, 9000), rng.randint(9000, 900000), rng.randint(900000, 90000000), 5 * rng.randint(200, 200000)))
        scale = rng.choice(("1", "1", "1", "0.5", "0.3048", "2.5", "12"))
        places = rng.randint(0, 4)
        feet = rng.random() < 0.3
        step = rng.choice(("0", "0", "0.05", "0.1", "0.25", "0.5", "5"))
        other, other_places, other_step = rng.choice(("25.4", "0.3048", "1", "39.37")), rng.randint(0, 4), rng.choice(("0", "0", "0.5", "0.01"))
        tolerance_places = rng.randint(1, 3)
        up, down = (D(rng.randint(1, 499)) / 1000 for _ in range(2))
        v = D(mils) / 1000 * D(scale)
        rounded = nearest(v, D(step))
        if v < 1 or rounded <= down:
            continue
        print(f'DIM({mils}, {scale}, {places}, {int(feet)}, "{step}", "{other}", {other_places}, "{other_step}", {tolerance_places}, "{up}", "{down}", '
              f'"{text(rounded, places, feet)}", "{text(nearest(v * D(other), D(other_step)), other_places, False)}", '
              f'"{text(rounded + up, tolerance_places, feet)}", "{text(rounded - down, tolerance_places, feet)}", '
              f'"{to(up, tolerance_places):f}", "{to(down, tolerance_places):f}")')


if __name__ == "__main__":
    with localcontext() as c:
        c.prec = 50
        main()
