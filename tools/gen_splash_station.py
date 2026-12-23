"""Renders resources/qt-splash-station.png: the splash's total station at every heading it can turn to.

Run: python tools/gen_splash_station.py   (needs numpy and Pillow; about a minute)

The instrument is a signed-distance model, ray-marched with a parallel camera tilted down kTilt degrees. Units are
pixels of qt-splash-bg.png. The sheet is a grid of cells; cell n faces FIRST + n * STEP degrees, clockwise from
straight away from the viewer. src/qt/QtSplash.cpp repeats the layout constants below: change both together.
"""
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image

TILT = np.radians(15)
FIRST, STEP, COUNT, COLUMNS = 170, 2, 80, 10
CELL_W, CELL_H = 232, 272
AXIS_X, AXIS_Y = 116, 236  # the cell pixel of the vertical axis at the bottom of the body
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


def model(p):
    """Distance and material. x: along the trunnion axis, y: where the telescope looks, z: up."""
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
    add(box(m, (0, 0, 117), (31, 35, 41), 6), BODY)
    add(box(m, (0, 0, 117), (32, 25, 30), 3), DARK)
    add(cylinder(m, (0, 0, 119), 0, 14, 40), DARK)
    tube = cylinder(p, (0, 46, 119), 1, 26, 16)
    tube = np.maximum(tube, -cylinder(p, (0, 64, 119), 1, 21.5, 7, .5))
    add(tube, DARK)
    glass = np.sqrt(p[:, 0] ** 2 + (p[:, 1] - 26) ** 2 + (p[:, 2] - 119) ** 2) - 34
    add(np.maximum(glass, np.hypot(p[:, 0], p[:, 2] - 119) - 21.5), GLASS)
    add(cylinder(p, (0, -42, 119), 1, 17, 12), DARK)
    add(cylinder(p, (0, -56, 119), 1, 12, 9), METAL)
    add(cylinder(p, (0, -62, 119), 1, 9, 5), DARK)
    add(cylinder(p, (0, 4, 163), 2, 6, 8), METAL)
    # Tangent screws and the turning ring under the body.
    add(cylinder(p, (70, 8, 28), 0, 12, 10, 3), DARK)
    add(cylinder(p, (-70, -8, 28), 0, 12, 10, 3), DARK)
    add(cylinder(p, (0, 0, -3), 2, 50, 5), DARK)
    d = np.stack([q[0] for q in parts])
    best = d.argmin(0)
    return d[best, np.arange(len(p))], np.array([q[1] for q in parts])[best]


def march(origin, ray, far, steps=110, hit=.12):
    t = np.zeros(len(origin), np.float32)
    live = np.arange(len(origin))
    done = np.zeros(len(origin), bool)
    for _ in range(steps):
        d = model(origin[live] + ray[live] * t[live, None])[0]
        t[live] += d * .92
        done[live[d < hit]] = True
        live = live[(d >= hit) & (t[live] < far)]
        if not len(live):
            break
    return t, done


def unit(v):
    v = np.array(v, np.float32)
    return v / np.linalg.norm(v)


def render(heading):
    a = np.radians(heading)
    # World: X right, Y away, Z up.  Columns of `turn` are the model's axes in the world.
    turn = np.array([[np.cos(a), np.sin(a), 0], [-np.sin(a), np.cos(a), 0], [0, 0, 1]], np.float32)
    view = np.array([0, np.cos(TILT), -np.sin(TILT)], np.float32)
    up = np.array([0, np.sin(TILT), np.cos(TILT)], np.float32)
    px, py = np.meshgrid((np.arange(CELL_W * SS) + .5) / SS - AXIS_X, AXIS_Y - (np.arange(CELL_H * SS) + .5) / SS)
    origin = (np.stack([px.ravel(), 0 * px.ravel(), 0 * px.ravel()], 1) + py.ravel()[:, None] * up - 260 * view)
    local = (origin @ turn).astype(np.float32)
    ray = np.broadcast_to((view @ turn).astype(np.float32), local.shape)
    t, hit = march(local, ray, 520)
    p = local[hit] + ray[hit] * t[hit, None]
    mat = model(p)[1]
    e = .35
    n = np.stack([model(p + e * np.eye(3, dtype=np.float32)[i])[0] - model(p - e * np.eye(3, dtype=np.float32)[i])[0]
                  for i in range(3)], 1)
    n /= np.linalg.norm(n, axis=1, keepdims=True) + 1e-9

    def lit(direction, shadow):
        l = (unit(direction) @ turn).astype(np.float32)
        diffuse = np.clip(n @ l, 0, 1)
        half = unit(l - ray[0])
        shine = np.clip(n @ half, 0, 1) ** 40 * (diffuse > 0)
        if shadow:
            open_ = np.ones(len(p), np.float32)
            at = np.where(diffuse > 0)[0]
            open_[at] = ~march(p[at] + n[at] * .8, np.broadcast_to(l, (len(at), 3)), 260, 50, .15)[1]
            open_ = .12 + .88 * open_
            diffuse, shine = diffuse * open_, shine * open_
        return diffuse[:, None], shine[:, None]

    ao = np.ones(len(p), np.float32)
    for k in (3, 8, 18):
        ao -= np.clip(k - model(p + n * k)[0], 0, None) / k * .26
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


def main():
    headings = [FIRST + i * STEP for i in range(COUNT)]
    if len(sys.argv) > 2:  # preview: out.png heading...
        Image.fromarray(np.hstack([render(float(h)) for h in sys.argv[2:]])).save(sys.argv[1])
        return
    sheet = np.zeros((-(-COUNT // COLUMNS) * CELL_H, COLUMNS * CELL_W, 4), np.uint8)
    with ProcessPoolExecutor(8) as pool:
        for i, cell in enumerate(pool.map(render, headings)):
            row, column = divmod(i, COLUMNS)
            sheet[row * CELL_H:(row + 1) * CELL_H, column * CELL_W:(column + 1) * CELL_W] = cell
    Image.fromarray(sheet).save(Path(__file__).parents[1] / "resources/qt-splash-station.png", optimize=True)


if __name__ == "__main__":
    main()
