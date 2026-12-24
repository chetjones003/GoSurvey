"""Checks HandMathSweeps.py a third way, for the cases where AutoCAD makes a different shape or none (issue #1908).

Plain floats and schoolbook formulas; none of the key's own adding up. Walls: Green's theorem round the plan, and each rail
its distance from the line it follows. Mitred sweeps: area times the length of the centroid's line. Lofts between level
outlines: Simpson over the height. A N along arcs: area times the distance gained.
Run: python tests/HandMathSweepsCheck.py
"""
import math

import HandMathSweeps as key
from HandMathSweeps import Arc, Line, less


def shoelace(points):
    x0, y0 = points[0]
    return sum((ax - x0) * (by - y0) - (bx - x0) * (ay - y0) for (ax, ay), (bx, by) in zip(points, points[1:] + points[:1])) / 2


def plan(outline, corner):
    """Area inside curves laid end to end: the corners, then each arc's slice."""
    total = shoelace([tuple(float(a - b) for a, b in zip(p.a[:2], corner)) for p in outline])
    for p in outline:
        if p.turn:
            total += math.dist([float(a - b) for a, b in zip(p.a, p.centre)], (0, 0, 0)) ** 2 * (float(p.turn) - math.sin(p.turn)) / 2
    return total


def wall(case):
    path, width, height, side, closed = case.wall
    left, right = key.rails(path, width, side, closed)
    corner = path[0].a[:2]
    if closed:
        area = abs(plan(left, corner) - plan(right, corner))
    else:
        back = [Arc(p.b, p.centre, p.axis, -p.turn) if p.turn else Line(p.b, p.a) for p in reversed(left)]
        area = plan(right + [Line(right[-1].b, left[-1].b)] + back + [Line(left[0].a, right[0].a)], corner)
    for rail, share in ((left, {"L": 0, "C": 0.5, "R": 1}[side]), (right, {"L": -1, "C": -0.5, "R": 0}[side])):
        for p, leg in zip(rail, path):
            for spot in (p.a, p.b):
                if leg.turn:
                    off = float(key.size(less(leg.a, leg.centre)) - key.size(less(spot, leg.centre))) * (1 if leg.turn > 0 else -1)
                else:
                    off = float(key.cross(key.unit(less(leg.b, leg.a)), less(spot, leg.a))[2])
                assert abs(off - share * width / 1000) < 1e-10, case.lines
    return area * height / 1000


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def unit(a):
    return [x / math.sqrt(dot(a, a)) for x in a]


def mitred(case):
    ring, path = ([[v / 1000 for v in p[:3]] for p in shape[2]] for shape in case.draw)
    middle = [sum(p[i] for p in ring) / len(ring) for i in range(2)]
    flat = [(p[0] - middle[0], p[1] - middle[1]) for p in ring]
    area = shoelace(flat)
    pairs = list(zip(flat, flat[1:] + flat[:1]))
    spot = [sum((p[i] + q[i]) * (p[0] * q[1] - q[0] * p[1]) for p, q in pairs) / 6 / area for i in range(2)] + [0]
    start, closed = path[0], case.draw[1][1]
    path = [[a - b for a, b in zip(p, start)] for p in path]
    legs = list(zip(path, path[1:] + (path[:1] if closed else [])))
    ways = [unit([b - a for a, b in zip(*leg)]) for leg in legs]
    axis = cross([0, 0, 1], ways[0])
    once = cross(axis, spot)
    spot = [a + b + c / (1 + ways[0][2]) for a, b, c in zip(spot, once, cross(axis, once))]
    slide = lambda p, way, on, face: [a + dot([s - t for s, t in zip(on, p)], face) / dot(way, face) * b for a, b in zip(p, way)]
    between = lambda i: [a + b for a, b in zip(ways[i], ways[(i + 1) % len(ways)])] if closed or i + 1 < len(ways) else ways[i]
    if closed:
        spot = slide(spot, ways[0], path[0], between(-1))
    length = 0
    for i, (_, end) in enumerate(legs):
        there = slide(spot, ways[i], end, between(i))
        length += math.dist(spot, there)
        spot = there
    return area * length


def loft(case):
    total = 0
    for low, high in zip(case.draw, case.draw[1:]):
        size = []
        for t in (0, 0.5, 1):
            if low[0] == "CIRCLE":
                size.append(math.pi * ((low[4] + (high[4] - low[4]) * t) / 1000) ** 2)
                continue
            ring = [tuple((a[i] + (b[i] - a[i]) * t - low[2][0][i]) / 1000 for i in range(2)) for a, b in zip(low[2], high[2])]
            ends = sum(math.pi / 8 * math.dist(a, b) ** 2 for a, b, c in zip(ring, ring[1:] + ring[:1], low[2]) if c[3])
            size.append(shoelace(ring) + ends)
        rise = (high[3] - low[3] if low[0] == "CIRCLE" else high[2][0][2] - low[2][0][2]) / 1000
        total += rise * (size[0] + 4 * size[1] + size[2]) / 6
    return total


def carried(case):
    ring, path = (shape[2] for shape in case.draw)
    return shoelace([((p[1] - ring[0][1]) / 1000, (p[2] - ring[0][2]) / 1000) for p in ring]) * (path[-1][0] - path[0][0]) / 1000


if __name__ == "__main__":
    worst = {}
    for case in key.cases():
        curved = [any(p[3] for p in shape[2]) for shape in case.draw if shape[0] == "PATH"]
        if case.lines[-1] == "LOFT":
            found = loft(case)
        elif hasattr(case, "wall"):
            found = wall(case)
        elif "A N" in case.lines and curved[-1]:
            found = carried(case)
        elif len(case.draw) == 2 and curved == [False, False] and len(case.draw[1][2]) > 2 and "A N" not in case.lines:
            found = mitred(case)
        else:
            continue
        name = {"loft": "lofts", "wall": "walls", "carried": "carried", "mitred": "mitred"}[
            "loft" if case.lines[-1] == "LOFT" else "wall" if hasattr(case, "wall") else "carried" if "A N" in case.lines else "mitred"]
        worst.setdefault(name, []).append(abs(found / float(case.bodies[0].v) - 1))
    for name, off in worst.items():
        print("%s: %d cases, worst %.1e of the volume" % (name, len(off), max(off)))
        assert max(off) < 1e-8
