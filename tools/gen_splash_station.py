"""Renders resources/qt-splash-station.png: every pose the splash's total station moves through.

Run: python tools/gen_splash_station.py   (needs numpy and Pillow; a few minutes)

The instrument is a signed-distance model, ray-marched with a parallel camera tilted down 15 degrees. Units are pixels
of qt-splash-bg.png. The sheet is a grid of cells in the order the animation plays them: from the parked pose, which
faces the viewer, to each shot in turn and back. The shots and the layout constants are read from src/qt/QtSplash.cpp,
so rerun this after changing them there.
"""
import re
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).parents[1]
SOURCE = (ROOT / "src/qt/QtSplash.cpp").read_text(encoding="utf-8")


def constant(name):
    return float(re.search(rf"constexpr \w+ {name} = ([\d.]+)", SOURCE).group(1))


def point(name):
    return tuple(float(v) for v in re.search(rf"constexpr QPointF {name} = ArtworkPoint\(([\d.]+), ([\d.]+)\)", SOURCE).groups())


CAMERA = np.arcsin(constant("kCameraTiltSin"))
PARK_FRAMES, TURN_FRAMES = int(constant("kParkFrames")), int(constant("kTurnFrames"))
COLUMNS = int(constant("kSheetColumns"))
CELL_W, CELL_H = int(constant("kCellWidth")), int(constant("kCellHeight"))
AXIS_X, AXIS_Y = point("kCellAxis")  # the cell pixel of the vertical axis at the bottom of the body
PIVOT = 119  # height of the telescope's axis
SS = 3  # samples per pixel each way

BODY, DARK, SCREEN, GLASS, METAL = range(5)
ALBEDO = np.array([[.235, .24, .275], [.055, .057, .068], [.018, .02, .028], [.008, .009, .014], [.1, .1, .115]], np.float32)
GLOSS = np.array([.07, .12, .04, 1.1, .2], np.float32)


def box(p, centre, half, r):
    q = np.abs(p - np.array(centre, np.float32)) - (np.array(half, np.float32) - r)
    return np.sqrt((np.maximum(q, 0) ** 2).sum(1)) + np.minimum(q.max(1), 0) - r


def cylinder(p, centre, axis, radius, half, r=1.5):
    q = p - np.array(centre, np.float32)
    along = np.abs(q[:, axis]) - (half - r)
    others = [i for i in range(3) if i != axis]
    out = np.sqrt(q[:, others[0]] ** 2 + q[:, others[1]] ** 2) - (radius - r)
    return np.minimum(np.maximum(along, out), 0) + np.hypot(np.maximum(along, 0), np.maximum(out, 0)) - r


def model(p, tilt):
    """Distance and material. x: along the trunnion axis, y: where the level telescope looks, z: up. `tilt` raises the telescope."""
    c, s = np.float32(np.cos(tilt)), np.float32(np.sin(tilt))
    up = p[:, 2] - PIVOT
    scope = np.stack([p[:, 0], p[:, 1] * c + up * s, up * c - p[:, 1] * s + PIVOT], 1)
    mirrored = scope.copy()
    mirrored[:, 0] = np.abs(mirrored[:, 0])
    m = p.copy()
    m[:, 0] = np.abs(m[:, 0])  # the instrument is symmetric left to right
    parts = []
    add = lambda d, mat: parts.append((d, mat))
    x, y, z = m[:, 0], m[:, 1], m[:, 2]
    ay = np.abs(y)
    # Base with sloped keyboard faces front and back.
    base = np.maximum(box(m, (0, 0, 21), (68, 52, 21), 5), (ay - 50 + (z - 8) * .42) * .92)
    add(base, BODY)
    slope = (ay - 50 + (z - 8) * .42) * .92
    panel = np.maximum(np.maximum(np.abs(slope) - .9, np.abs(x) - 43), np.abs(z - 23) - 13)
    add(panel, SCREEN)
    keys = np.maximum(np.abs(slope) - 1.6, np.hypot(x - 54, (np.mod(z - 10, 9) - 4.5)) - 2.4)
    add(np.maximum(keys, np.abs(z - 23.5) - 13.5), DARK)
    # Standards, tapering towards the top, with a dark side cover seam.
    taper = (ay - 37 + np.maximum(z - 105, 0) * .22) * .97
    standard = np.maximum(box(m, (53, 0, 96), (16, 38, 62), 5), taper)
    standard = np.maximum(standard, (x - 69 + np.maximum(z - 118, 0) * .16) * .98)
    seam = np.maximum(np.abs(z - 56) - .7, 67.6 - x)
    add(np.maximum(standard, -seam), BODY)
    add(cylinder(m, (68, 0, 119), 0, 15, 3), METAL)
    # Handle.
    lean = 53 - np.maximum(z - 155, 0) * .13
    post = np.maximum(np.maximum(np.abs(x - lean) - 8, ay - 15 + np.maximum(z - 155, 0) * .08), np.abs(z - 181) - 33) * .97
    add(post, BODY)
    add(box(m, (0, 0, 210), (54, 11, 6), 4), BODY)
    # Telescope.
    add(box(mirrored, (0, 0, 117), (31, 35, 41), 6), BODY)
    add(box(mirrored, (0, 0, 117), (32, 25, 30), 3), DARK)
    add(cylinder(mirrored, (0, 0, 119), 0, 14, 40), DARK)
    tube = cylinder(scope, (0, 46, 119), 1, 26, 16)
    tube = np.maximum(tube, -cylinder(scope, (0, 64, 119), 1, 21.5, 7, .5))
    add(tube, DARK)
    glass = np.sqrt(scope[:, 0] ** 2 + (scope[:, 1] - 26) ** 2 + (scope[:, 2] - 119) ** 2) - 34
    add(np.maximum(glass, np.hypot(scope[:, 0], scope[:, 2] - 119) - 21.5), GLASS)
    add(cylinder(scope, (0, -42, 119), 1, 17, 12), DARK)
    add(cylinder(scope, (0, -56, 119), 1, 12, 9), METAL)
    add(cylinder(scope, (0, -62, 119), 1, 9, 5), DARK)
    add(cylinder(scope, (0, 4, 163), 2, 6, 8), METAL)
    # Tangent screws and the turning ring under the body.
    add(cylinder(p, (70, 8, 28), 0, 12, 10, 3), DARK)
    add(cylinder(p, (-70, -8, 28), 0, 12, 10, 3), DARK)
    add(cylinder(p, (0, 0, -3), 2, 50, 5), DARK)
    d = np.stack([q[0] for q in parts])
    best = d.argmin(0)
    return d[best, np.arange(len(p))], np.array([q[1] for q in parts])[best]


def march(origin, ray, far, tilt, steps=110, hit=.12):
    t = np.zeros(len(origin), np.float32)
    live = np.arange(len(origin))
    done = np.zeros(len(origin), bool)
    for _ in range(steps):
        d = model(origin[live] + ray[live] * t[live, None], tilt)[0]
        t[live] += d * .92
        done[live[d < hit]] = True
        live = live[(d >= hit) & (t[live] < far)]
        if not len(live):
            break
    return t, done


def unit(v):
    v = np.array(v, np.float32)
    return v / np.linalg.norm(v)


def render(pose):
    a, tilt = np.radians(pose[0]), np.radians(pose[1])
    # World: X right, Y away, Z up.  Columns of `turn` are the model's axes in the world.
    turn = np.array([[np.cos(a), np.sin(a), 0], [-np.sin(a), np.cos(a), 0], [0, 0, 1]], np.float32)
    view = np.array([0, np.cos(CAMERA), -np.sin(CAMERA)], np.float32)
    up = np.array([0, np.sin(CAMERA), np.cos(CAMERA)], np.float32)
    px, py = np.meshgrid((np.arange(CELL_W * SS) + .5) / SS - AXIS_X, AXIS_Y - (np.arange(CELL_H * SS) + .5) / SS)
    origin = (np.stack([px.ravel(), 0 * px.ravel(), 0 * px.ravel()], 1) + py.ravel()[:, None] * up - 260 * view)
    local = (origin @ turn).astype(np.float32)
    ray = np.broadcast_to((view @ turn).astype(np.float32), local.shape)
    t, hit = march(local, ray, 520, tilt)
    p = local[hit] + ray[hit] * t[hit, None]
    mat = model(p, tilt)[1]
    e = .35
    n = np.stack([model(p + e * axis, tilt)[0] - model(p - e * axis, tilt)[0] for axis in np.eye(3, dtype=np.float32)], 1)
    n /= np.linalg.norm(n, axis=1, keepdims=True) + 1e-9

    def lit(direction, shadow):
        l = (unit(direction) @ turn).astype(np.float32)
        diffuse = np.clip(n @ l, 0, 1)
        half = unit(l - ray[0])
        shine = np.clip(n @ half, 0, 1) ** 40 * (diffuse > 0)
        if shadow:
            open_ = np.ones(len(p), np.float32)
            at = np.where(diffuse > 0)[0]
            open_[at] = ~march(p[at] + n[at] * .8, np.broadcast_to(l, (len(at), 3)), 260, tilt, 50, .15)[1]
            open_ = .12 + .88 * open_
            diffuse, shine = diffuse * open_, shine * open_
        return diffuse[:, None], shine[:, None]

    ao = np.ones(len(p), np.float32)
    for k in (3, 8, 18):
        ao -= np.clip(k - model(p + n * k, tilt)[0], 0, None) / k * .26
    ao = np.clip(ao, .15, 1)[:, None]
    sky = (.5 + .5 * (n @ np.array([0, 0, 1], np.float32)))[:, None]
    key, key_s = lit((.95, -.16, .42), True)
    fill, fill_s = lit((-.8, -.55, .35), False)
    rim, rim_s = lit((.42, .9, .2), True)
    white, cool, amber = (np.array(c, np.float32) for c in ((1, .99, 1), (.72, .8, 1), (1, .56, .16)))
    colour = ALBEDO[mat] * (ao * (.035 + .09 * sky) * cool + 1.75 * key * white + .13 * ao * fill * cool + 2.4 * rim * amber)
    colour += GLOSS[mat][:, None] * (key_s * white * .5 + fill_s * cool * .35 + rim_s * amber * .8)
    # Coating reflection low in the objective glass.
    g = mat == GLASS
    colour[g] += np.clip(-n[g, 2:3] * 1.2, 0, 1) * np.array([.05, .07, .13], np.float32)

    image = np.zeros((len(local), 4), np.float32)
    image[hit, :3], image[hit, 3] = np.clip(colour, 0, 1) ** (1 / 2.2), 1
    image = image.reshape(CELL_H, SS, CELL_W, SS, 4).mean((1, 3))
    image[..., :3] /= np.maximum(image[..., 3:], 1e-6)
    return (image * 255 + .5).astype(np.uint8)


def aim(at):
    """Heading (clockwise from straight away from the viewer) and tilt that lay the barrel along the shot's line."""
    foot, scope = point("kStationFoot"), point("kTelescope")
    heading = np.arctan2(at[0] - foot[0], (foot[1] - at[1]) / constant("kGroundForeshortening"))
    slope = (scope[1] - at[1]) / (at[0] - scope[0])  # the line's rise over run on the screen
    tilt = np.arctan((slope * np.sin(heading) - np.cos(heading) * np.sin(CAMERA)) / np.cos(CAMERA))
    return np.degrees(heading), np.degrees(tilt)


def poses():
    listed = re.search(r"kShots\[\] = \{(.*?)\};", SOURCE, re.S).group(1)
    shots = [aim((float(x), float(y))) for x, y in re.findall(r"ArtworkPoint\(([\d.]+), ([\d.]+)\)", listed)]
    assert len(shots) == listed.count("ArtworkPoint("), "a shot in QtSplash.cpp was not understood"
    parked = (180, 0)
    stops = [parked] + [(heading % 360, tilt) for heading, tilt in shots] + [parked]
    path = []
    for i, (start, end) in enumerate(zip(stops, stops[1:])):
        frames = PARK_FRAMES if i in (0, len(shots)) else TURN_FRAMES
        path += [tuple(np.array(start) + (np.array(end) - start) * k / frames) for k in range(frames)]
    return path


def main():
    path = poses()
    if len(sys.argv) > 2:  # preview: out.png frame...
        Image.fromarray(np.hstack([render(path[int(i)]) for i in sys.argv[2:]])).save(sys.argv[1])
        return
    sheet = np.zeros((-(-len(path) // COLUMNS) * CELL_H, COLUMNS * CELL_W, 4), np.uint8)
    with ProcessPoolExecutor(8) as pool:
        for i, cell in enumerate(pool.map(render, path)):
            row, column = divmod(i, COLUMNS)
            sheet[row * CELL_H:(row + 1) * CELL_H, column * CELL_W:(column + 1) * CELL_W] = cell
    Image.fromarray(sheet).save(ROOT / "resources/qt-splash-station.png", optimize=True)


if __name__ == "__main__":
    main()
