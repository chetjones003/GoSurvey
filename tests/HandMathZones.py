"""Writes HandMathZones.inc: the answer key for state plane, UTM and ground-to-grid coordinates (issue #1908).

The zone constants are the published ones (NOAA Manual NOS NGS 5; UTM). Lambert zones use the conformal cone
definition. Transverse Mercator zones carry the latitude to a complex number and take the length of the meridian there,
which is exact where the usual textbook series are not. Everything is 60-digit decimal arithmetic and power series,
so it shares no code with GoSurvey or CS-MAP. HandMathZones.ps1 checks it by the textbook series.
The Texas Central cone gives E 949528.0071 N 3071594.9998 k 0.99995905 for the University of Texas tower; the NGS
datasheet (PID AG9976) publishes E 949528.007 N 3071595.000.
Run: python tests/HandMathZones.py > tests/HandMathZones.inc
"""
import random
from decimal import Decimal as D

from HandMathCourses import PI
from HandMathTraverses import atan2, sincos

A = D(6378137)
F = 1 / D("298.257222101")  # GRS 80
E2 = F * (2 - F)
ECC = E2.sqrt()
FOOT = D(1200) / 3937
INTL = D("0.3048")
TINY = D(10) ** -50


class C:
    """A complex number in decimals."""

    def __init__(self, re, im=D(0)):
        self.re, self.im = D(re), D(im)

    def __add__(self, o):
        o = o if isinstance(o, C) else C(o)
        return C(self.re + o.re, self.im + o.im)

    def __mul__(self, o):
        o = o if isinstance(o, C) else C(o)
        return C(self.re * o.re - self.im * o.im, self.re * o.im + self.im * o.re)

    def __sub__(self, o):
        return self + (o if isinstance(o, C) else C(o)) * -1

    def __truediv__(self, o):
        o = o if isinstance(o, C) else C(o)
        m = o.re * o.re + o.im * o.im
        return self * C(o.re / m, -o.im / m)

    def size(self):
        return (self.re * self.re + self.im * self.im).sqrt()


def series(z, start, ratio):
    """start + start*ratio(1)*z + ... until the terms vanish."""
    total, term, k = start, start, 1
    while term.size() > TINY:
        term = term * z * ratio(k)
        total = total + term
        k += 1
    return total


def csin(z):
    return series(z * z, z, lambda k: D(-1) / (2 * k * (2 * k + 1)))


def ccos(z):
    return series(z * z, C(1), lambda k: D(-1) / (2 * k * (2 * k - 1)))


def catanh(z):
    total, power, k, zz = C(0), z, 0, z * z
    while power.size() > TINY:
        total, power, k = total + power / (2 * k + 1), power * zz, k + 1
    return total


def isometric(lat):  # a C
    s = csin(lat)
    return catanh(s) - catanh(s * ECC) * ECC


def root(z):  # square root, by Newton from the real one
    r = C(z.re.sqrt())
    for _ in range(12):
        r = (r + z / r) / 2
    return r


def meridian(lat):
    """a (1 - e2) times the integral of (1 - e2 sin^2)^(-3/2) from the equator."""
    s, c = csin(lat), ccos(lat)
    total, coefficient, wallis, power, k = C(0), D(1), lat, s, 0  # wallis: the integral of sin^(2k)
    while k < 26:
        total = total + wallis * coefficient
        k += 1
        coefficient = coefficient * E2 * D(2 * k + 1) / (2 * k)
        wallis = (wallis * (2 * k - 1) - power * c) / (2 * k)
        power = power * s * s
    return total * A * (1 - E2)


def parallel(lat):  # radius of the parallel over a
    return (ccos(C(lat)) / root(C(1) - csin(C(lat)) * csin(C(lat)) * E2)).re


class Lambert:
    def __init__(self, s, n, origin, meridian_, e0, n0):
        q1, q2 = isometric(C(s)).re, isometric(C(n)).re
        self.n = (parallel(s).ln() - parallel(n).ln()) / (q2 - q1)
        self.f = A * parallel(s) / self.n * (self.n * q1).exp()
        self.lon, self.e0, self.n0 = meridian_, e0, n0
        self.rho0 = self.rho(origin)

    def rho(self, lat):
        return self.f * (-self.n * isometric(C(lat)).re).exp()

    def grid(self, lat, lon):
        rho = self.rho(lat)
        s, c = sincos(self.n * (lon - self.lon))
        return self.e0 + rho * s, self.n0 + self.rho0 - rho * c, rho * self.n / (A * parallel(lat))


class Mercator:
    def __init__(self, k0, origin, meridian_, e0, n0):
        self.k0, self.lon, self.e0, self.n0 = k0, meridian_, e0, n0
        self.m0 = meridian(C(origin)).re

    def grid(self, lat, lon):
        want, z = C(isometric(C(lat)).re, lon - self.lon), C(lat)
        for _ in range(60):  # the complex latitude whose isometric latitude is q + i (longitude from the centre)
            s = csin(z)
            step = (want - isometric(z)) * (C(1) - s * s * E2) * ccos(z) / (1 - E2)
            z = z + step
            if step.size() < D(10) ** -45:
                break
        m, s = meridian(z), csin(z)
        k = (ccos(z) / root(C(1) - s * s * E2)).size() / parallel(lat)
        return self.e0 + self.k0 * m.im, self.n0 + self.k0 * (m.re - self.m0), self.k0 * k


def dm(d, m=0):
    return (D(d) + D(m) / 60) * PI / 180


ZONES = [  # code, meters in its unit, projection, lat range, lon range (whole minutes)
    ("TX83-NCF", FOOT, Lambert(dm(32, 8), dm(33, 58), dm(31, 40), -dm(98, 30), D(600000), D(2000000)), (1900, 2040), (-6180, -5640)),
    ("TX83-CF", FOOT, Lambert(dm(30, 7), dm(31, 53), dm(29, 40), -dm(100, 20), D(700000), D(3000000)), (1770, 1930), (-6240, -5620)),
    ("TX83-SF", FOOT, Lambert(dm(26, 10), dm(27, 50), dm(25, 40), -dm(98, 30), D(300000), D(5000000)), (1555, 1690), (-5980, -5830)),
    ("TX83-NC", D(1), Lambert(dm(32, 8), dm(33, 58), dm(31, 40), -dm(98, 30), D(600000), D(2000000)), (1900, 2040), (-6180, -5640)),
    ("LA83-SF", FOOT, Lambert(dm(29, 18), dm(30, 42), dm(28, 30), -dm(91, 20), D(1000000), D(0)), (1740, 1865), (-5630, -5340)),
    ("CA83-VF", FOOT, Lambert(dm(34, 2), dm(35, 28), dm(33, 30), -dm(118), D(2000000), D(500000)), (2045, 2150), (-7280, -6850)),
    ("FL83-EF", FOOT, Mercator(1 - D(1) / 17000, dm(24, 20), -dm(81), D(200000), D(0)), (1500, 1845), (-4940, -4800)),
    ("GA83-WF", FOOT, Mercator(1 - D(1) / 10000, dm(30), -dm(84, 10), D(700000), D(0)), (1830, 2100), (-5130, -4960)),
    ("AZ83-CIF", INTL, Mercator(1 - D(1) / 10000, dm(31), -dm(111, 55), D(213360), D(0)), (1880, 2220), (-6800, -6640)),
    ("UTM83-16", D(1), Mercator(D("0.9996"), D(0), -dm(87), D(500000), D(0)), (1500, 2900), (-5400, -5040)),
]


def out(v):
    return format(v.quantize(D("1e-15")), "f")


def angle(units):  # hundred-thousandths of a second -> radians
    return D(units) * PI / 180 / 3600 / 100000


def main():
    rng = random.Random(1908)
    print("// Written by HandMathZones.py. Do not edit.")
    for code, unit, zone, lats, lons in ZONES:
        print(f'ZONE("{code}", {out(unit)})')
        for i in range(12):
            lat = rng.randrange(lats[0] * 6000000, lats[1] * 6000000)
            lon = rng.randrange(lons[0] * 6000000, lons[1] * 6000000)
            e, n, k = zone.grid(angle(lat), angle(lon))
            print(f"PLACE({lat}, {lon}, {out(e / unit)}, {out(n / unit)}, {out(k)})")

    # Ground to grid: a job tied to its zone by one point, a grid factor, an elevation factor and a direction.
    for i in range(24):
        code, unit, zone, lats, lons = ZONES[i % len(ZONES)]
        lat = angle(rng.randrange(lats[0] * 6000000, lats[1] * 6000000))
        lon = angle(rng.randrange(lons[0] * 6000000, lons[1] * 6000000))
        e, n, _ = zone.grid(lat, lon)
        ge, gn = (int((v / unit * 1000).to_integral_value()) for v in (e, n))  # the control point, thousandths
        k = rng.randrange(999600000000, 1000200000000)  # 1e-12
        height = rng.randrange(-200000, 9000000)  # thousandths of a unit
        le, ln = rng.randrange(1000000, 20000000), rng.randrange(1000000, 20000000)
        way = i % 3
        a, b, turn = 0, 0, D(0)
        if way == 0:  # local azimuth that must come out as the grid azimuth, tenths of a second
            a, b = rng.randrange(0, 12960000), rng.randrange(0, 12960000)
            turn = D(a - b) * PI / 6480000
        elif way == 1:  # the local azimuth that is grid north
            a = rng.randrange(0, 12960000)
            turn = D(a) * PI / 6480000
        re = rn = rx = ry = 0
        if way == 2:  # a second control point known on both sides
            rx, ry = le + rng.randrange(500000, 9000000), ln - rng.randrange(500000, 9000000)
            re, rn = ge + rng.randrange(-9000000, 9000000), gn + rng.randrange(500000, 9000000)
            turn = atan2(D(rn - gn), D(re - ge)) - atan2(D(ry - ln), D(rx - le))
        scale = D(k) / 10**12 * A / (A + D(height) / 1000 * unit)
        s, c = sincos(turn)
        print(f'GROUND("{code}", {way}, {le}, {ln}, {ge}, {gn}, {k}, {height}, {a}, {b}, {rx}, {ry}, {re}, {rn})')
        for _ in range(6):
            x, y = rng.randrange(-30000000, 50000000), rng.randrange(-30000000, 50000000)
            dx, dy = D(x - le) / 1000, D(y - ln) / 1000
            print(f"SHOT({x}, {y}, {out(D(ge) / 1000 + scale * (c * dx - s * dy))}, {out(D(gn) / 1000 + scale * (s * dx + c * dy))})")

    # The same ground marks in two neighbouring zones.
    a, b = ZONES[0], ZONES[1]
    for i in range(4):
        lat0, lon0 = rng.randrange(1890 * 6000000, 1930 * 6000000), rng.randrange(-6000 * 6000000, -5800 * 6000000)
        print("NEIGHBOURS()")
        for _ in range(8):
            lat, lon = lat0 + rng.randrange(0, 3000000), lon0 + rng.randrange(0, 3000000)  # within half a minute
            (e1, n1, _), (e2, n2, _) = (z.grid(angle(lat), angle(lon)) for z in (a[2], b[2]))
            print(f"MARK({out(e1 / FOOT)}, {out(n1 / FOOT)}, {out(e2 / FOOT)}, {out(n2 / FOOT)})")


if __name__ == "__main__":
    main()
