"""Writes HandMathWater.inc: the answer key for water drops, watersheds and catchments (issue #1908).

Same ground as HandMathSurfaces.py: shots in thousandths, triangles from the definition. The rules are the ones a surveyor
would use on a plot: water runs straight down a face, on into the next face or along the ditch where two faces meet, takes
the steepest way at a corner, and stops at a low spot, on level ground or off the edge. A ditch that is dead level empties
by the nearest way out along it. Everything is an exact fraction, but for the lengths of level ditches (60 digits).
Water is followed downhill in whole bands, which are split wherever a corner parts them; HandMathWater.ps1 checks the areas
by letting drops go on a grid and walking each one down in small steps.
Run: python tests/HandMathWater.py > tests/HandMathWater.inc
"""
import itertools
import random
from decimal import Decimal as D
from fractions import Fraction as F

import HandMathSurfaces as hs
from HandMathSurfaces import Ground, dec, delaunay, force, out, root, side

BORDER, CORNER, LOW, LEVEL, OUTLET = range(5)
MIL = 1000


class Water:
    def __init__(self, ground):
        self.p = [tuple(F(c) for c in q) for q in ground.points]
        self.f = [tuple(t) for t in ground.triangles]
        self.g = [(-a, -b) for a, b, _ in ground.planes]  # downhill, as long as the grade
        self.plane = ground.planes
        self.at = {(t[k], t[(k + 1) % 3]): i for i, t in enumerate(self.f) for k in range(3)}
        self.border = {v for a, b in self.at if (b, a) not in self.at for v in (a, b)}
        self.target = None  # a corner number, or (a, b, share from a to b)
        # Stops that are one place: sides of the border next to each other, level faces side by side, low corners level
        # with each other along a side.
        leave = [e for e in self.at if (e[1], e[0]) not in self.at and self.over(e) > 0]
        self.runs = self.groups(leave, lambda a, b: set(a) & set(b))
        level = [i for i, d in enumerate(self.g) if d == (0, 0)]
        self.levels = self.groups(level, lambda a, b: len(set(self.f[a]) & set(self.f[b])) == 2)
        self.ponds = {v: v for v in range(len(self.p))}
        self.way = {}
        shut = [v for v in self.ponds if self.corner(v)[0] == "stop" and self.corner(v)[1][0] == LOW]
        self.far = {v: F(0) for v in self.ponds if v not in shut}  # to a way out, along level sides
        while True:
            more = [(self.far[a] + self.length(a, b), b, a) for a in self.far for b in shut if b not in self.far
                    and self.p[a][2] == self.p[b][2] and ((a, b) in self.at or (b, a) in self.at)]
            if not more:
                break
            self.far[min(more)[1]], self.way[min(more)[1]] = min(more)[0], min(more)[2]
        low = [v for v in shut if v not in self.far]
        self.ponds.update(self.groups(low, lambda a, b: self.p[a][2] == self.p[b][2] and ((a, b) in self.at or (b, a) in self.at)))

    @staticmethod
    def groups(items, touch):
        left, name = list(items), {}
        while left:
            pack = [left.pop()]
            for one in pack:
                near = [o for o in left if touch(one, o)]
                pack += near
                left = [o for o in left if o not in near]
            for one in pack:
                name[one] = min(pack)
        return name

    def length(self, a, b):
        return F(root((self.p[a][0] - self.p[b][0]) ** 2 + (self.p[a][1] - self.p[b][1]) ** 2))

    def s(self, f, q):  # distance across the flow of face f, in the face's own scale
        return self.g[f][0] * q[1] - self.g[f][1] * q[0]

    def over(self, e):  # more than 0 when water leaves its face over side e
        return self.s(self.at[e], self.p[e[1]]) - self.s(self.at[e], self.p[e[0]])

    def along(self, e, t):
        a, b = self.p[e[0]], self.p[e[1]]
        return tuple(a[k] + t * (b[k] - a[k]) for k in range(3))

    def corner(self, v):
        """The steepest way down from a corner: ("face", f), ("corner", w) or ("stop", stop)."""
        if self.target == v:
            return "stop", (OUTLET, 0)
        here, ways, level = self.p[v], [], None
        for f, t in enumerate(self.f):
            if v not in t:
                continue
            k = t.index(v)
            b, c = t[(k + 1) % 3], t[(k + 2) % 3]
            for w in (b, c):
                fall = here[2] - self.p[w][2]
                run = (here[0] - self.p[w][0]) ** 2 + (here[1] - self.p[w][1]) ** 2
                if fall > 0:
                    ways.append((fall * fall / run, ("corner", w)))
            d = self.g[f]
            if d == (0, 0):
                level = f
                continue
            steep = d[0] ** 2 + d[1] ** 2
            s, sb, sc = (self.s(f, self.p[i]) for i in (v, b, c))
            if sb < s < sc:
                ways.append((steep, ("face", f)))
            if ((b, v) not in self.at or (v, c) not in self.at) and self.off(v, d):
                ways.append((steep, ("stop", (CORNER, v))))
        if ways:
            return max(ways, key=lambda w: w[0])[1]
        if v in self.border:
            return "stop", (CORNER, v)
        if level is not None:
            return "stop", (LEVEL, self.levels[level])
        if v in self.way:
            return "corner", self.way[v]
        return "stop", (LOW, self.ponds[v])

    def off(self, v, d):
        """Does direction d point off the surface from border corner v?"""
        out, back = [next((w for w in range(len(self.p)) if e(w) in self.at and e(w)[::-1] not in self.at), None)
                     for e in (lambda w: (v, w), lambda w: (w, v))]
        a, b = [(self.p[w][0] - self.p[v][0], self.p[w][1] - self.p[v][1]) for w in (out, back)]
        turn = lambda p, q: p[0] * q[1] - p[1] * q[0]
        if turn(a, b) > 0:  # the ground lies to the left of a and to the right of b
            return turn(a, d) < 0 or turn(d, b) < 0
        return turn(b, d) > 0 and turn(d, a) > 0

    def ditch(self, e):
        back = (e[1], e[0])
        if back not in self.at or (0, 0) in (self.g[self.at[e]], self.g[self.at[back]]):
            return False
        return self.over(e) >= 0 and self.over(back) >= 0

    def cross(self, e):
        """What lies beyond side e: ("face", f), ("stop", stop) or ("ditch",)."""
        back = (e[1], e[0])
        if back not in self.at:
            return "stop", (BORDER, self.runs[e])
        f = self.at[back]
        if self.g[f] == (0, 0):
            return "stop", (LEVEL, self.levels[f])
        return ("face", f) if self.over(back) < 0 else ("ditch",)

    def parting(self, e):
        """The share of level ditch e, from its start, whose water runs back to the start; None when it has no way out."""
        a, b = e
        if a not in self.far:
            return None
        return (self.length(a, b) + self.far[b] - self.far[a]) / (2 * self.length(a, b))

    def goes(self, e, t):
        """The end that water joining ditch e at t runs to."""
        a, b = e
        if self.p[a][2] != self.p[b][2]:
            return a if self.p[a][2] < self.p[b][2] else b
        part = self.parting(e)
        return a if part is None or t <= part else b

    def feeds(self, e, v):
        """Does ditch e bring water to its end v?"""
        a, b = e
        if self.p[a][2] != self.p[b][2]:
            return self.p[v][2] == min(self.p[a][2], self.p[b][2])
        part = self.parting(e)
        return part is not None and (part > 0 if v == a else part < 1)

    def end_of_corner(self, v):
        while True:
            way = self.corner(v)
            if way[0] == "stop":
                return way[1]
            if way[0] == "corner":
                if isinstance(self.target, tuple) and {v, way[1]} == set(self.target[:2]):
                    return OUTLET, 0
                v = way[1]
                continue
            s = self.s(way[1], self.p[v])
            step = self.exit(way[1], s)
            while step[0] == "side":
                beyond = self.cross(step[1])
                if beyond[0] == "stop":
                    return beyond[1]
                if beyond[0] == "ditch":
                    if self.passes(step[1], step[2]):
                        return OUTLET, 0
                    step = "corner", self.goes(step[1], step[2])
                    break
                step = self.exit(beyond[1], self.s(beyond[1], self.along(step[1], step[2])))
            v = step[1]

    def exit(self, f, s):
        t = self.f[f]
        for k in range(3):
            e = t[k], t[(k + 1) % 3]
            sa, sb = self.s(f, self.p[e[0]]), self.s(f, self.p[e[1]])
            if sa < s < sb:
                return "side", e, (s - sa) / (sb - sa)
        return "corner", next(v for v in t if self.s(f, self.p[v]) == s)

    def passes(self, e, t):
        """Does water joining ditch e at t go by the outlet?"""
        if not isinstance(self.target, tuple) or set(self.target[:2]) != set(e):
            return False
        at = self.target[2] if self.target[:2] == e else 1 - self.target[2]
        if self.p[e[0]][2] == self.p[e[1]][2] and self.parting(e) is None:
            return True
        return at <= t if self.goes(e, t) == e[0] else at >= t

    def bands(self, f, lo, hi):
        """Face f's water from lo to hi across the flow, in bands (lo, hi, stop)."""
        found = []
        t = self.f[f]
        for k in range(3):
            e = t[k], t[(k + 1) % 3]
            sa, sb = self.s(f, self.p[e[0]]), self.s(f, self.p[e[1]])
            a, b = max(lo, sa), min(hi, sb)
            if a >= b:
                continue
            beyond = self.cross(e)
            if beyond[0] == "stop":
                found.append((a, b, beyond[1]))
            elif beyond[0] == "ditch":
                marks = [a, b]
                if isinstance(self.target, tuple) and set(self.target[:2]) == set(e):
                    at = self.target[2] if self.target[:2] == e else 1 - self.target[2]
                    cut = sa + at * (sb - sa)
                    marks.append(cut)
                if self.p[e[0]][2] == self.p[e[1]][2] and self.parting(e) is not None:
                    marks.append(sa + self.parting(e) * (sb - sa))
                marks = sorted({m for m in marks if a <= m <= b})
                for u, v in zip(marks, marks[1:]):
                    share = ((u + v) / 2 - sa) / (sb - sa)
                    found.append((u, v, (OUTLET, 0) if self.passes(e, share) else self.end_of_corner(self.goes(e, share))))
            else:
                g = beyond[1]
                ga, gb = (self.s(g, self.along(e, (s - sa) / (sb - sa))) for s in (a, b))
                for u, v, stop in self.bands(g, min(ga, gb), max(ga, gb)):
                    ends = sorted(a + (w - ga) * (b - a) / (gb - ga) for w in (u, v))
                    found.append((ends[0], ends[1], stop))
        found.sort()
        merged = []
        for band in found:
            if merged and merged[-1][2] == band[2] and merged[-1][1] == band[0]:
                merged[-1] = merged[-1][0], band[1], band[2]
            else:
                merged.append(band)
        return merged

    def pieces(self):
        """Every face cut where its water parts: (face, lo, hi, stop, corners)."""
        for f, t in enumerate(self.f):
            q = [self.p[i] for i in t]
            if self.g[f] == (0, 0):
                yield f, None, None, (LEVEL, self.levels[f]), q
                continue
            ss = [self.s(f, c) for c in q]
            for lo, hi, stop in self.bands(f, min(ss), max(ss)):
                shape = []
                for k in range(3):
                    a, b, sa, sb = q[k], q[(k + 1) % 3], ss[k], ss[(k + 1) % 3]
                    if lo <= sa <= hi:
                        shape.append(a)
                    cuts = [(s - sa) / (sb - sa) for s in (lo, hi) if min(sa, sb) < s < max(sa, sb)]
                    shape += [tuple(a[i] + u * (b[i] - a[i]) for i in range(3)) for u in sorted(cuts)]
                yield f, lo, hi, stop, shape

    def drop(self, face, q, until_ditch=False):
        """The path from q in a face: its places, how it ends, and the ditch it joins if asked to stop there."""
        path = [q]
        step = self.exit(face, self.s(face, q))
        while True:
            if step[0] == "side":
                e, t = step[1], step[2]
                here = self.along(e, t)
                if here != path[-1]:
                    path.append(here)
                beyond = self.cross(e)
                if beyond[0] == "stop":
                    return path, beyond[1], None
                if beyond[0] == "face":
                    step = self.exit(beyond[1], self.s(beyond[1], here))
                    continue
                if until_ditch and (self.p[e[0]][2] != self.p[e[1]][2] or self.parting(e) is not None):
                    return path, None, (e[0], e[1], t)
                step = "corner", self.goes(e, t)
            v = step[1]
            path.append(self.p[v])
            if until_ditch and v in self.far and any(v in e and self.ditch(e) and self.feeds(e, v) for e in self.at):
                return path, None, v
            way = self.corner(v)
            if way[0] == "stop":
                return path, way[1], None
            step = way if way[0] == "corner" else self.exit(way[1], self.s(way[1], self.p[v]))


def area(shape):
    return sum(side(shape[0], shape[i], shape[i + 1]) for i in range(1, len(shape) - 1)) / F(2)


def volume(shape):
    return sum(side(shape[0], shape[i], shape[i + 1]) / F(2) * (shape[0][2] + shape[i][2] + shape[i + 1][2]) / 3
               for i in range(1, len(shape) - 1))


def holds(shape, q):
    return all(side(shape[i], shape[(i + 1) % len(shape)], q) > 0 for i in range(len(shape)))


def outline(water, pieces):
    """The length of the lines between basins, and of the border."""
    total = D(0)
    faces = {}
    for piece in pieces:
        faces.setdefault(piece[0], []).append(piece)

    def parts(e):
        f = water.at[e]
        a, b = water.p[e[0]], water.p[e[1]]
        for _, lo, hi, stop, _ in faces[f]:
            if lo is None:
                yield F(0), F(1), stop
                continue
            sa, sb = water.s(f, a), water.s(f, b)
            if sa == sb:
                if lo <= sa <= hi:
                    yield F(0), F(1), stop
                    return
                continue
            u, v = sorted(((lo - sa) / (sb - sa), (hi - sa) / (sb - sa)))
            if max(u, 0) < min(v, 1):
                yield max(u, F(0)), min(v, F(1)), stop
    for e in water.at:
        length = root((water.p[e[0]][0] - water.p[e[1]][0]) ** 2 + (water.p[e[0]][1] - water.p[e[1]][1]) ** 2)
        back = e[1], e[0]
        if back not in water.at:
            total += length
        elif e < back:
            for u, v, stop in parts(e):
                for x, y, other in parts(back):
                    share = min(v, 1 - x) - max(u, 1 - y)
                    if stop != other and share > 0:
                        total += length * dec(share)
    for bands in faces.values():
        for one, two in zip(bands, bands[1:]):
            shared = [c for c in one[4] if c in two[4]]
            assert len(shared) == 2 and one[3] != two[3]
            total += root((shared[0][0] - shared[1][0]) ** 2 + (shared[0][1] - shared[1][1]) ** 2)
    return total


def drain(water, stop):
    if stop[0] == LEVEL:
        return None
    if stop[0] == BORDER:
        corners = {v for e, run in water.runs.items() if run == stop[1] for v in e}
        return min((water.p[v] for v in corners), key=lambda q: q[2])
    return water.p[stop[1]]


def place(q):
    return ", ".join(out(c / MIL, 12) for c in q)


KIND = {BORDER: 0, CORNER: 0, LOW: 1, LEVEL: 2}


def write(rng, n):
    pts, _ = hs.shots(rng, n)
    faces, line = delaunay(pts), None
    if n % 2:
        sides = {frozenset((t[k], t[(k + 1) % 3])) for t in faces for k in range(3)}
        chords = [c for c in itertools.combinations(range(len(pts)), 2) if frozenset(c) not in sides]
        chords = [c for c in chords if all(side(pts[c[0]], pts[c[1]], pts[k]) for k in range(len(pts)) if k not in c)]
        line = rng.choice(chords)
        faces = force(pts, faces, line)
    ground = Ground(pts, faces)
    water = Water(ground)
    print("SURFACE()")
    for p in pts:
        print(f"SHOT({p[0]}LL, {p[1]}LL, {p[2]}LL)")
    if line:
        print(f"BREAKLINE({line[0]}, {line[1]})")
    pieces = list(water.pieces())
    basins = {}
    for _, _, _, stop, shape in pieces:
        basins[stop] = basins.get(stop, 0) + area(shape)
    assert sum(basins.values()) == sum(area([water.p[i] for i in t]) for t in water.f)
    for stop, size in sorted(basins.items()):
        at = drain(water, stop)
        print(f"BASIN({KIND[stop[0]]}, {int(stop[0] == CORNER)}, {out(size / MIL ** 2, 12)}, {place(at) if at else '0, 0, 0'})")
    print(f"OUTLINES({out(outline(water, pieces) / MIL, 12)})")
    x0, x1, y0, y1 = (f(p[a] for p in pts) for a in (0, 1) for f in (min, max))
    picks = []
    while len(picks) < 8:
        q = rng.randint(x0, x1), rng.randint(y0, y1)
        z, on = ground.height(*q)
        if z is not None and len(on) == 1 and clear(water, on[0], q):
            picks.append((q, on[0], z))
    for q, f, z in picks:
        if water.g[f] == (0, 0):
            path, stop = [(F(q[0]), F(q[1]), z)], (LEVEL, 0)
        else:
            path, stop, _ = water.drop(f, (F(q[0]), F(q[1]), z))
        print(f"DROP({q[0]}LL, {q[1]}LL, {KIND[stop[0]]})")
        for at in path:
            print(f"PATH({place(at)})")
    # Catchments: from spots on open ground, and from spots typed on ditches, which are half a thousandth off at most.
    asked = []
    for q, f, z in picks[:4]:
        if water.g[f] == (0, 0):
            continue
        path, stop, target = water.drop(f, (F(q[0]), F(q[1]), z), True)
        asked.append((q, path[-1], stop, target))
    for e in water.at:
        if water.ditch(e) and e[0] < e[1] and len(asked) < 9:
            t = F(rng.randint(2000, 8000), 10000)
            spot = water.along(e, t)
            q = tuple(round(c) for c in spot[:2])
            a, b = water.p[e[0]], water.p[e[1]]
            dx, dy = b[0] - a[0], b[1] - a[1]
            t = ((q[0] - a[0]) * dx + (q[1] - a[1]) * dy) / (dx * dx + dy * dy)
            asked.append((q, water.along(e, t), None, (e[0], e[1], t)))
    for q, at, stop, target in asked:
        water.target = target
        mine = [(shape, end == (OUTLET, 0) or end == stop) for _, _, _, end, shape in water.pieces()]
        water.target = None
        shapes = [s for s, inside in mine if inside]
        size = sum(area(s) for s in shapes)
        if size == 0:
            continue
        zs = [c[2] for s in shapes for c in s]
        print(f"CATCHMENT({q[0]}LL, {q[1]}LL, {int(target is not None)}, {place(at)}, {out(size / MIL ** 2, 12)}, "
              f"{out(min(zs) / MIL)}, {out(max(zs) / MIL)}, {out(sum(volume(s) for s in shapes) / size / MIL)})")
        for _ in range(12):
            spot = rng.randint(x0, x1), rng.randint(y0, y1)
            found = [inside for s, inside in mine if holds(s, spot)]
            if found:
                print(f"WITHIN({spot[0]}LL, {spot[1]}LL, {int(found[0])})")


def clear(water, f, q):
    """Not so near a side or corner that a picked spot is taken to be on it."""
    t = [water.p[i] for i in water.f[f]]
    return all(side(t[k], t[(k + 1) % 3], q) ** 2 > 25 * ((t[k][0] - t[(k + 1) % 3][0]) ** 2 + (t[k][1] - t[(k + 1) % 3][1]) ** 2)
               for k in range(3))


if __name__ == "__main__":
    rng = random.Random(1909)
    for n in range(30):
        write(rng, n)
