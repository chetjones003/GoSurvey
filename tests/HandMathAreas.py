"""Writes HandMathAreas.inc: the answer key for areas, lengths, DIVIDE and MEASURE on shapes with arcs (issue #1908).

Corners are thousandths, arc sizes ("bulge", the tangent of a quarter of the arc's angle) are millionths. Worked in
60-digit decimals: area = coordinate method + R^2 (angle - sin angle) / 2 for each arc. HandMathAreas.ps1 checks it
by adding up thin strips instead. Run: python tests/HandMathAreas.py > tests/HandMathAreas.inc
"""
import math
import random
from decimal import Decimal as D

from HandMathTraverses import atan2, sincos


def out(v):
    return format(v.quantize(D("1e-18")), "f")


class Leg:
    def __init__(self, a, b, bulge):
        self.ax, self.ay, self.bx, self.by = (D(v) / 1000 for v in (*a, *b))
        self.dx, self.dy = self.bx - self.ax, self.by - self.ay
        self.chord = (self.dx * self.dx + self.dy * self.dy).sqrt()
        b = D(bulge) / 1000000
        self.angle = 4 * atan2(b, D(1))
        self.length, self.beyondChord = self.chord, D(0)
        if bulge:
            self.radius = self.chord * (1 + b * b) / (4 * b)  # signed: left of the chord when positive
            self.length = abs(self.radius * self.angle)
            self.beyondChord = self.radius * self.radius * (self.angle - sincos(self.angle)[0]) / 2
            offset = self.radius * sincos(self.angle / 2)[1] / self.chord  # centre from mid-chord
            self.cx = (self.ax + self.bx) / 2 - self.dy * offset
            self.cy = (self.ay + self.by) / 2 + self.dx * offset

    def at(self, s):
        if self.angle == 0:
            return self.ax + self.dx * s / self.length, self.ay + self.dy * s / self.length
        sin, cos = sincos(self.angle * s / self.length)  # swing the start corner round the centre
        x, y = self.ax - self.cx, self.ay - self.cy
        return self.cx + x * cos - y * sin, self.cy + x * sin + y * cos


class Shape:
    def __init__(self, closed, corners):  # (e, n, bulge)
        self.closed, self.corners = closed, corners
        ends = list(zip(corners, corners[1:] + corners[:1]))
        self.legs = [Leg(a[:2], b[:2], a[2]) for a, b in (ends if closed else ends[:-1])]
        self.length = sum(leg.length for leg in self.legs)
        self.area = D(0)
        if closed:
            twice = sum(a[0] * b[1] - b[0] * a[1] for a, b in ends)  # whole numbers, so exact
            self.area = abs(D(twice) / 2000000 + sum(leg.beyondChord for leg in self.legs))

    def at(self, s):
        for leg in self.legs[:-1]:
            if s <= leg.length:
                return leg.at(s)
            s -= leg.length
        return self.legs[-1].at(s)


def moved(corners, e, n):
    return [(x + e, y + n, b) for x, y, b in corners]


def shapes():
    rng = random.Random(1908)
    quarter = 414214
    lot = [(0, 0, 0), (100000, 0, 0), (100000, 150000, 0), (0, 150000, 0)]
    known = [
        lot,
        [(0, 0, 1000000), (200000, 0, 1000000)],                              # a circle drawn as two halves
        [(0, 0, -1000000), (200000, 0, -1000000)],                            # the same, clockwise
        [(0, 0, 1000000), (200000, 0, 0)],                                    # half circle on its diameter
        [(25000, 0, 0), (175000, 0, quarter), (200000, 25000, 0), (200000, 100000, quarter), (175000, 125000, 0),
         (25000, 125000, quarter), (0, 100000, 0), (0, 25000, quarter)],      # rounded corners
        [(0, 0, 0), (300000, 0, 1000000), (300000, 50000, 0), (0, 50000, 1000000)],     # slot
        [(0, 0, 0), (120000, 0, 0), (145000, 40000, 2000000), (95000, 40000, 0), (0, 40000, 0)],  # bulb over half
        [(0, 0, 0), (100000, 0, -300000), (100000, 150000, 0), (0, 150000, 300000)],    # lot on two curves
        [(0, 0, 1), (100000, 0, 1), (100000, 150000, -1), (0, 150000, 25)],   # very nearly straight
        [(0, 0, 3500000), (10000, 0, 0), (5000, -40000, 0)],                  # nearly a whole circle on a stem
        [(0, 0, 0), (1000, 0, 200000), (1000, 1000, 0), (0, 1000, 0)],
        [(0, 0, 0), (5280000, 13000, 20000), (5270123, 5279654, 0), (-12345, 5281234, -15000)],
    ]
    for corners in known:
        for e, n in ((0, 0), (3403776, 2106543), (2134567891, 13456789012)):
            yield Shape(True, moved(corners, e, n))
        ring = corners[1:] + corners[:1]  # walked the other way round: each arc belongs to the corner it now leaves
        yield Shape(True, moved([(q[0], q[1], -p[2]) for p, q in reversed(list(zip(corners, ring)))], -512345, -7654321))
    for i in range(110):
        n = rng.randint(3, 14)
        size = rng.choice((15000, 200000, 1500000))
        e, north = rng.choice(((0, 0), (5000000, 5000000), (1812345678, 612345678), (2134567891, 13456789012)))
        turn, corners = rng.random(), []
        for k in range(n):
            a = 2 * math.pi * (k + turn + 0.5 * rng.random()) / n
            r = size * rng.uniform(0.6, 1.0)
            bulge = rng.randint(-250000, 250000) if rng.random() < 0.5 else 0
            corners.append((e + round(r * math.cos(a)), north + round(r * math.sin(a)), bulge))
        if i % 2:
            corners = [(q[0], q[1], -p[2]) for p, q in reversed(list(zip(corners, corners[1:] + corners[:1])))]
        yield Shape(i % 3 != 2, corners)


if __name__ == "__main__":
    print("// Written by HandMathAreas.py. Do not edit.")
    rng = random.Random(19)
    for shape in shapes():
        print(f"SHAPE({'true' if shape.closed else 'false'}, {out(shape.area)}, {out(shape.length)})")
        for corner in shape.corners:
            print("CORNER(%d, %d, %d)" % corner)
        for leg in shape.legs:
            print("MIDDLE(%s, %s)" % tuple(map(out, leg.at(leg.length / 2))))
        parts = rng.randint(2, 9)
        for i in range(0 if shape.closed else 1, parts):
            print("DIVIDED(%d, %s, %s)" % (parts, *map(out, shape.at(shape.length * i / parts))))
        step = int(shape.length * 1000 / D(rng.uniform(3.2, 8.8)))
        s = D(step) / 1000
        while s < shape.length:
            print("MEASURED(%d, %s, %s)" % (step, *map(out, shape.at(s))))
            s += D(step) / 1000
