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


def fraction(parts, bottom):
    """parts / bottom as a whole number and a reduced fraction: 47 quarters is 11 3/4."""
    whole, top = divmod(parts, bottom)
    while top and top % 2 == 0:
        top, bottom = top // 2, bottom // 2
    return " ".join([str(whole)] * (whole > 0 or not top) + [f"{top}/{bottom}"] * (top > 0))


def text(v, places, kind):
    """kind: Decimal, Engineering (feet and decimal inches), Architectural (feet and inch fractions) or Fractional.
    The two in feet take v in inches, and leave out a foot or an inch part that is 0."""
    if kind == "Decimal":
        return f"{to(v, places):f}"
    bottom = 2 ** places
    parts = int(to(v * bottom, 0))
    if kind == "Fractional":
        return fraction(parts, bottom)
    if kind == "Engineering":
        whole = int(to(v, places) // 12)
        rest = to(v, places) - 12 * whole
        inches = f"{rest:f}"
    else:
        whole, rest = divmod(parts, 12 * bottom)
        inches = ("0 " if whole and 0 < rest < bottom else "") + fraction(rest, bottom)
    return "-".join([f"{whole}'"] * (whole > 0) + [inches + '\\"'] * (rest > 0 or not whole))


def main():
    rng = random.Random(1912)
    print("// Written by HandMathDims.py. Do not edit.")
    for _ in range(900):
        mils = rng.choice((rng.randint(500, 9000), rng.randint(9000, 900000), rng.randint(900000, 90000000), 5 * rng.randint(200, 200000)))
        scale = rng.choice(("1", "1", "1", "0.5", "0.3048", "2.5", "12"))
        places = rng.randint(0, 4)
        kind = rng.choice(("Decimal",) * 7 + ("Engineering", "Architectural", "Fractional") * 2)
        step = rng.choice(("0", "0", "0.05", "0.1", "0.25", "0.5", "5"))
        other, other_places, other_step = rng.choice(("25.4", "0.3048", "1", "39.37")), rng.randint(0, 4), rng.choice(("0", "0", "0.5", "0.01"))
        tolerance_places = rng.randint(1, 3)
        up, down = (D(rng.randint(1, 499)) / 1000 for _ in range(2))
        v = D(mils) / 1000 * D(scale)
        rounded = nearest(v, D(step))
        if v < 1 or rounded <= down:
            continue
        print(f'DIM({mils}, {scale}, {places}, {kind}, "{step}", "{other}", {other_places}, "{other_step}", {tolerance_places}, "{up}", "{down}", '
              f'"{text(rounded, places, kind)}", "{text(nearest(v * D(other), D(other_step)), other_places, "Decimal")}", '
              f'"{text(rounded + up, tolerance_places, kind)}", "{text(rounded - down, tolerance_places, kind)}", '
              f'"{to(up, tolerance_places):f}", "{to(down, tolerance_places):f}")')


if __name__ == "__main__":
    with localcontext() as c:
        c.prec = 50
        main()
