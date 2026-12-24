"""Writes HandMathReports.inc: what alignment reports, tables and labels, and line labels, must print (issue #1908).

Values come from 60-digit decimal arithmetic (the paths of HandMathCurves.py, the zones of HandMathZones.py) and are
rounded half up here, digit by digit, the way a person rounds; nothing is shared with GoSurvey.
HandMathReports.ps1 checks the printed values by other formulas. Run: python tests/HandMathReports.py > tests/HandMathReports.inc
"""
import random
from decimal import Decimal as D, ROUND_HALF_UP

import HandMathCurves as curves
import HandMathZones as zones
from HandMathCourses import PI, azimuth, near_tie
from HandMathTraverses import atan2, sincos

LINE, ARC, SPIRAL = 0, 1, 2
DEG = "\\xC2\\xB0"
INF = "\\xE2\\x88\\x9E"


def lin(v, places, margin="1.5e-8"):
    assert not near_tie(abs(v), places, D(margin)), f"{v} is too near a tie at {places} places"
    r = v.quantize(D(1).scaleb(-places), rounding=ROUND_HALF_UP)
    return format(abs(r) if r == 0 else r, "f")


def dms(d, places, wrap):
    assert not near_tie(d * 3600, places, D("1e-7"))
    units = int((d * 3600).scaleb(places).to_integral_value(rounding=ROUND_HALF_UP))
    if wrap:
        units %= 1296000 * 10 ** places
    whole, part = divmod(units, 10 ** places)
    tail = f".{part:0{places}d}" if places else ""
    return f"{whole // 3600}{DEG}\"\"{whole // 60 % 60:02d}'{whole % 60:02d}{tail}\\\""


class Style:
    def __init__(self, linear, kind, angle, decimals, digits):
        self.linear, self.kind, self.angle, self.decimals, self.digits = linear, kind, angle, decimals, digits

    def len(self, v):
        return lin(v, self.linear)

    def turn(self, d):  # the turn of a curve or spiral: no compass, no wrapping
        return lin(d, self.angle) + DEG + '""' if self.kind == 0 else dms(d, self.angle, False)

    def bearing(self, d):
        if self.kind == 0:
            text = lin(d, self.angle)
            return (lin(D(0), self.angle) if D(text) == 360 else text) + DEG + '""'
        if self.kind == 1:
            return dms(d, self.angle, True)
        if d <= 90:
            return f"N {dms(d, self.angle, False)} E"
        if d <= 180:
            return f"S {dms(180 - d, self.angle, False)} E"
        if d <= 270:
            return f"S {dms(d - 180, self.angle, False)} W"
        return f"N {dms(360 - d, self.angle, False)} W"

    def station(self, v):
        text = lin(abs(v), self.decimals)
        whole, _, part = text.partition(".")
        whole = whole.rjust(self.digits + 1, "0")
        sign = "-" if v < 0 and D(text) != 0 else ""
        return f"{sign}{whole[:-self.digits]}+{whole[-self.digits:]}" + ("." + part if part else "")


def emit(kind, *cells):
    print(f'{kind}("' + "|".join(cells) + '")')


def text_of(path, style, start, equation, rng):
    f, L = style, style.len

    def shown(s):  # stations in feet; ahead of the equation it counts from the equation's own value
        return equation[1] + (s - equation[0]) if equation and s >= equation[0] else s

    def sta(s):
        return f.station(shown(s))

    end = start + D(path.length) / 1000
    kinds = [item[0] for item in path.entities]
    R = lambda *c: emit("REPORTS", *c)
    R("ALIGNMENT: KEY")
    R("")
    R("Type: Centerline")
    R("Start Station: " + sta(start))
    R("End Station:   " + sta(end))
    R("Length:        " + L(end - start) + "'")
    R("Start bearing: " + f.bearing(curves.degrees(path.nodes[0][2])))
    R("End bearing:   " + f.bearing(curves.degrees(path.nodes[-1][2])))
    R(f"Entity count:  {len(kinds)}")
    R(f"Curve count:   {kinds.count(ARC)}")
    R(f"Spiral count:  {kinds.count(SPIRAL)}")
    R("")
    R("STATION EQUATIONS:")
    if equation:
        way = "increasing" if equation[2] else "decreasing"
        R(f"  At raw {L(equation[0])} -> ahead {f.station(equation[1])} ({way})")
        emit("EQUATIONROW", f.station(equation[0]), f.station(equation[1]), way.capitalize(), f.station(equation[0]))
    else:
        R("  (none)")
    R("")
    R("CONTINUITY CHECK: C1")
    R("FINDINGS:")
    R("  (none at C1 level)")
    R("")
    R("Design criteria: none")
    R("Superelevation: not checked (no maximum rate).")
    R("Sight distance: not checked (no minimum sight distance or no clearance).")

    points, s, counts = [("BP", start)], start, [0, 0, 0]
    for i, (kind, length, r0, r1, right) in enumerate(path.entities):
        before = path.entities[i - 1] if i else None
        after = path.entities[i + 1][0] if i + 1 < len(kinds) else None
        length, az = D(length) / 1000, curves.degrees(path.nodes[i][2])
        a, b, way = sta(s), sta(s + length), "Right" if right else "Left"
        counts[kind] += 1
        tag = "LCS"[kind] + str(counts[kind])
        R("")
        R(f"ENTITY {i + 1}")
        R(("Tangent", "Curve", "Spiral")[kind])
        if before:
            joint = {(0, 0): "PI", (0, 1): "PC", (1, 0): "PT", (0, 2): "TS", (2, 0): "ST", (1, 2): "CS", (2, 1): "SC",
                     (1, 1): "PCC" if right == before[4] else "PRC", (2, 2): "SS" if right == before[4] else "RS"}
            points.append((joint[before[0], kind], s))
        if kind == LINE:
            R("Bearing: " + f.bearing(az))
            R("Length: " + L(length) + "'")
            emit("ROW", tag, "Tangent", a, b, L(length), f.bearing(az), "", "", "")
            emit("LINEROW", tag, a, b, f.bearing(az), L(length))
            emit("SEGMENTLABEL", f.bearing(az), L(length) + "'")
            print(f"NUMBERS({curves.out(length)}, NONE, NONE, NONE, NONE, NONE, NONE, NONE, NONE, NONE)")
        elif kind == ARC:
            r = D(r1) / 1000
            turn = length / r
            sn, cs = sincos(turn / 2)
            chord, degrees = 2 * r * sn, turn * 180 / PI
            tangent = r * sn / cs if turn < PI else None
            T = "none" if tangent is None else L(tangent)
            foot = "" if tangent is None else "'"
            R("Radius: " + L(r) + "'")
            R("Delta: " + f.turn(degrees))
            R("Length: " + L(length) + "'")
            R("Tangent length: " + T + foot)
            R("Chord: " + L(chord) + "'")
            R("Direction: " + way)
            emit("ROW", tag, "Curve", a, b, L(length), "", L(r), f.turn(degrees), way)
            emit("CURVEROW", tag, a, b, L(r), f.turn(degrees), L(length), T, L(chord), way)
            emit("SEGMENTLABEL", f"R = {L(r)}'", '\\xCE\\x94"" = ' + f.turn(degrees), f"L = {L(length)}'", f"T = {T}{foot}")
            print(f"NUMBERS(NONE, {curves.out(r)}, {curves.out(degrees)}, {curves.out(length)}, "
                  f"{'NONE' if tangent is None else curves.out(tangent)}, {curves.out(chord)}, NONE, NONE, NONE, NONE)")
            points.append(("Mid", s + length / 2))
        else:
            k0, k1 = curves.curvature(r0, True), curves.curvature(r1, True)
            degrees, flat = (k0 + k1) / 2 * length * 180 / PI, (length / abs(k1 - k0)).sqrt()
            r0, r1 = D(r0) / 1000, D(r1) / 1000
            radius = lambda r, u="": L(r) + u if r else INF + '""'
            R("Spiral length: " + L(length) + "'")
            if r0:
                R("Start radius: " + L(r0) + "'")
            if r1:
                R("End radius: " + L(r1) + "'")
            R("Deflection: " + f.turn(degrees))
            R("A: " + L(flat) + "'")
            R("Direction: " + way)
            emit("ROW", tag, "Spiral", a, b, L(length), "", radius(r0) + " - " + radius(r1), f.turn(degrees), way)
            emit("SPIRALROW", tag, a, b, L(length), L(flat), radius(r0), radius(r1), f.turn(degrees), way)
            emit("SEGMENTLABEL", f"A = {L(flat)}", f"Ls = {L(length)}'", "R1 = " + radius(r0, "'"), "R2 = " + radius(r1, "'"))
            print(f"NUMBERS(NONE, {curves.out(r1)}, {curves.out(degrees)}, NONE, NONE, NONE, {curves.out(flat)}, "
                  f"{curves.out(length)}, {curves.out(r0)}, {curves.out(r1)})")
        s += length
    points.append(("EP", end))
    for name, at in points:
        emit("POINTLABEL", f"{name}: {sta(at)}")

    # A station and offset label pinned to a spot on the ground, less than half a foot off the line.
    if sum(abs(float(path.nodes[i + 1][2] - path.nodes[i][2])) for i in range(len(kinds))) < 5:
        for _ in range(3):
            mils, off = rng.randint(0, path.length), rng.randint(-499, 499)
            if path.length < 100000:  # too short for the spot to be clear of the ends
                continue
            x, y, az = path.at(mils)
            sn, cs = sincos(az)
            x, y, o = x + D(off) / 1000 * cs, y - D(off) / 1000 * sn, D(off) / 1000
            side = "" if not off else " R" if off > 0 else " L"
            st = sta(start + D(mils) / 1000)
            print(f'SPOT({curves.out(x)}, {curves.out(y)}, "{st}  OFF {L(o)}", "OFFSET={L(abs(o))}{side}")')


def alignments():
    rng = random.Random(1908)
    made = curves.paths(random.Random(1908))
    rng = random.Random(19081)
    for i, path in enumerate(made):
        style = Style(rng.randint(0, 5), i % 3, rng.randint(0, 3), rng.randint(0, 4), rng.choice((2, 2, 3)))
        start = D(rng.choice((0, 0, 1000000, 123456, rng.randint(0, 50000000)))) / 1000
        equation = None
        if i % 2:
            at = start + D(rng.randint(1, path.length - 1)) / 1000 if path.length > 1 else start
            more = rng.random() < 0.6
            step = D(rng.randint(1, 5000000)) / 1000
            equation = (at, at + step if more else at - step, more)
        print(f"PATH({path.e}LL, {path.n}LL, {path.az})")
        for kind, length, r0, r1, right in path.entities:
            print(f"PIECE({kind}, {length}, {r0}, {r1}, {str(right).lower()})")
        eq = (int(equation[0] * 1000), int(equation[1] * 1000), str(equation[2]).lower()) if equation else (-1, -1, "false")
        print(f"STYLE({style.linear}, {style.kind}, {style.angle}, {style.decimals}, {style.digits}, "
              f"{int(start * 1000)}, {eq[0]}, {eq[1]}, {eq[2]})")
        text_of(path, style, start, equation, rng)


def slopes():
    rng = random.Random(19082)
    fixed = [(100000, 0, 0), (100000, 0, 2000), (0, 100000, -2000), (3000, 4000, 1), (3000, 4000, -1), (300000, 400000, 125),
             (0, 0, 5000), (100000, 0, 50000), (100000, 0, -33333)]
    for i in range(160):
        de, dn, dz = fixed[i] if i < len(fixed) else (rng.randint(-900000, 900000), rng.randint(-900000, 900000),
                                                     int(rng.uniform(-1, 1) * 10 ** rng.randint(1, 5)))
        far = i % 2
        e, n, z = rng.randint(1000000, 3000000000 if far else 9000000), rng.randint(1000000, 900000000 if far else 9000000), rng.randint(0, 900000)
        places = i % 6
        run = D(de * de + dn * dn).sqrt()
        grade = "Vertical" if run == 0 else lin(dz / run * 100, places) + "%"
        slope = "Flat" if dz == 0 else lin(run / abs(dz), places) + ":1"
        print(f'SLOPE({e}LL, {n}LL, {z}, {de}, {dn}, {dz}, {places}, "{grade}", "{slope}", "{lin(run / 1000, places)}\'")')


def true_north(zone, lat, lon):
    """Which way north runs on the grid, clockwise from grid north."""
    if isinstance(zone, zones.Lambert):
        return zone.n * (zone.lon - lon)
    want, z = zones.C(zones.isometric(zones.C(lat)).re, lon - zone.lon), zones.C(lat)
    for _ in range(60):
        s = zones.csin(z)
        step = (want - zones.isometric(z)) * (zones.C(1) - s * s * zones.E2) * zones.ccos(z) / (1 - zones.E2)
        z = z + step
        if step.size() < D(10) ** -45:
            break
    s = zones.csin(z)
    w = zones.ccos(z) / zones.root(zones.C(1) - s * s * zones.E2)  # d(north, east) / d(isometric latitude)
    return atan2(w.im, w.re)


def norths():
    rng = random.Random(19083)
    for code, unit, zone, lats, lons in zones.ZONES:
        for _ in range(12):
            lat, lon = (rng.randrange(r[0] * 6000000, r[1] * 6000000) for r in (lats, lons))
            e, n, _k = zone.grid(zones.angle(lat), zones.angle(lon))
            e, n = (int((v / unit * 1000).to_integral_value()) for v in (e, n))
            de, dn = rng.randint(-1500000, 1500000), rng.randint(-1500000, 1500000)
            grid = azimuth(D(2 * de), D(2 * dn))
            true = (grid - true_north(zone, zones.angle(lat), zones.angle(lon)) * 180 / PI) % 360
            print(f'NORTH("{code}", {e - de}LL, {n - dn}LL, {e + de}LL, {n + dn}LL, {curves.out(grid * 3600)}, {curves.out(true * 3600)})')


if __name__ == "__main__":
    print("// Generated by HandMathReports.py; do not edit. Lengths typed in thousandths, directions in tenths of a second.")
    alignments()
    slopes()
    norths()
