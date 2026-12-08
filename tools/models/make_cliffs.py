"""Builds h001's sea cliffs (the rock walls along the coast and the cove, in place of the flat painted cliff cards)
from numbers only: no original model, texture or picture of the game's is read.

Each cliff follows one run of the old cards: a line of (x, z) points along the ground with the cards' bottom and
top heights (the level file's coordinates, below). Along it the generator raises a rock wall facing the middle of the
level (where the player is): columns of rock pushed out and in by layered noise (tall blocky buttresses, a few
gullies, ledges in bands like strata), leaning back a little, its top ragged. Behind the face a cap of rough ground
runs back a few units and falls away again, so the cliffs have depth from above and from the side. The ends of a run
that join nothing slope down to the ground. Below, the face goes on under the sea and the ground.

Colours are vertex colours only: dark blue-grey rock, darker in the gullies and low down (wet), a little lighter on
the ledges, and dark moss and grass on the caps. The game's lighting does the facets' shading.

Run with any Python 3 that has numpy:
    python tools/models/make_cliffs.py
Writes reimagined/cliffs.obj ("v x y z r g b" and "f a b c", in world space: h001.txt stands it at the origin).
The build is deterministic (seeded).
"""
import os
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "reimagined")

# The old cliff cards' runs: ((x, z) points, the bottom and top heights at each point).
RUNS = [
    # the far wall across the sea, on the north-west. The card ran on to (-58.59, 122.99), behind the lighthouse; the
    # model slopes down to the sea and stops short of it, so seen from the gate the lighthouse stands against the sky
    ([(-135.24, 10.71), (-127.97, 45.44), (-111.95, 77.12), (-88.29, 103.57), (-74.0, 112.9)],
     [4.76] * 5, [19.88, 19.88, 19.88, 14.0, 5.0]),
    # the long wall on the west, between the grounds and the woods
    ([(-78.20, -65.68), (-90.23, -41.89), (-95.71, -15.80), (-94.24, 10.82), (-85.93, 36.15), (-71.35, 58.47),
      (-51.49, 76.26)],
     [-13.88, -13.88, -8.55, -8.55, -3.02, -3.02, -3.02], [13.87] * 7),
    # the low wall by the cove
    ([(-84.38, 6.80), (-67.64, 12.83), (-62.82, 17.35), (-60.14, 20.99), (-57.92, 28.05), (-52.37, 39.52),
      (-44.04, 49.16)],
     [-9.15, -4.92, -3.95, -2.89, -2.89, -2.89, -2.89], [4.81, 9.04, 10.01, 11.07, 11.07, 11.07, 11.07]),
    # the wall to the north
    ([(-19.51, 109.84), (11.70, 111.11), (45.55, 103.31)], [-3.91] * 3, [14.45] * 3),
    # rocks in the cove (the last point is a peak)
    ([(-72.85, 27.98), (-60.04, 46.96), (-49.58, 56.05), (-42.76, 61.98)], [-1.36] * 4, [6.40, 6.40, 7.08, -1.36]),
    ([(-119.71, 37.15), (-94.07, 76.03), (-73.00, 94.74), (-59.24, 106.95)], [-2.43] * 4, [13.35, 13.35, 14.75, -2.43]),
]

ROCK = np.array([0.46, 0.48, 0.54])
ROCK_DARK = np.array([0.20, 0.22, 0.26])
LEDGE = np.array([0.62, 0.63, 0.64])
MOSS = np.array([0.20, 0.28, 0.22])
HAZE = np.array([0.16, 0.21, 0.26])     # the night air far off
RIM = np.array([0.55, 0.66, 0.80])      # the moon catching the cliffs' top edges from behind
WINDOW = np.array([1.0, 0.72, 0.32])    # a lit window: bright enough to read as lit where the light fades out
# h001's moon, the way towards it (h001.txt's "moon" line). It stands behind the cliffs, so their faces would be
# black: the light baked into the colours gives them their shape far off, where the game draws colours unlit.
MOON = np.array([-0.582, 0.321, 0.747]) / np.linalg.norm([-0.582, 0.321, 0.747])


def bake(pts, cols, hint):
    """Shade a grid's colours (rows, columns, 3) by its own normals (turned the way `hint` says: (rows, columns, 3)
    or one vector): some moonlight, light from the sky on what faces up, then haze with the distance from the middle."""
    du = np.gradient(pts, axis=1)
    dv = np.gradient(pts, axis=0)
    n = np.cross(du, dv)
    n /= np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-9)
    n *= np.sign(np.sum(n * hint, axis=-1, keepdims=True) + 1e-9)
    light = 0.62 + 0.55 * np.clip(n @ MOON, 0, 1)[..., None] + 0.25 * np.clip(n[..., 1], 0, 1)[..., None]
    r = np.hypot(pts[..., 0], pts[..., 2])[..., None]
    k = np.clip((r - 70) / 90, 0, 0.6)
    return cols * light * (1 - k) + HAZE * k


def quad(mesh, centre, right, up, w, h, col):
    """A flat rectangle (two triangles) round `centre`, `w` along `right` and `h` along `up`."""
    c = np.asarray(centre, float)
    p = np.array([c - right * w / 2 - up * h / 2, c + right * w / 2 - up * h / 2,
                  c - right * w / 2 + up * h / 2, c + right * w / 2 + up * h / 2])
    mesh.grid(p.reshape(2, 2, 3), np.tile(col, (2, 2, 1)))


class Mesh:
    def __init__(self):
        self.v, self.c, self.f = [], [], []

    def grid(self, pts, cols):
        """A grid of points (rows, columns, 3) and colours, as two triangles a cell."""
        rows, ncol = pts.shape[:2]
        n = len(self.v)
        self.v += [tuple(p) for p in pts.reshape(-1, 3)]
        self.c += [tuple(c) for c in cols.reshape(-1, 3)]
        for i in range(rows - 1):
            for j in range(ncol - 1):
                a, b = n + i * ncol + j, n + i * ncol + j + 1
                self.f += [(a, b, a + ncol), (b, b + ncol, a + ncol)]

    def write(self, name, header):
        path = os.path.join(OUT, name)
        with open(path, "w", newline="\n") as out:
            out.write(header)
            for p, c in zip(self.v, np.clip(self.c, 0, 1)):
                out.write(f"v {p[0]:.3f} {p[1]:.3f} {p[2]:.3f} {c[0]:.3f} {c[1]:.3f} {c[2]:.3f}\n")
            for a, b, c in self.f:
                out.write(f"f {a + 1} {b + 1} {c + 1}\n")
        print(f"{os.path.relpath(path, ROOT)}: {len(self.f)} triangles")


class Noise1:
    """Smooth 1D value noise, seeded."""
    def __init__(self, rng, n=4096):
        self.t = rng.uniform(-1, 1, n)

    def __call__(self, x):
        x = np.asarray(x, float)
        i = np.floor(x).astype(int)
        f = x - i
        f = f * f * (3 - 2 * f)
        a, b = self.t[i % len(self.t)], self.t[(i + 1) % len(self.t)]
        return a + (b - a) * f


def blocky(noise, x, step):
    """Noise held flat over steps (blocky buttresses), its edges softened a little."""
    s = x / step
    k = np.floor(s)
    f = s - k
    edge = np.clip((f - 0.85) / 0.15, 0, 1)
    return noise(k * 7.31) * (1 - edge) + noise((k + 1) * 7.31) * edge


def run(mesh, rng, pts, bottoms, tops, windows=0, joined_start=False, joined_end=False):
    pts = np.array(pts, float)
    seg = np.linalg.norm(np.diff(pts, axis=0), axis=1)
    dist = np.concatenate([[0], np.cumsum(seg)])
    length = dist[-1]
    cols = max(8, int(length / 1.4))
    u = np.linspace(0, length, cols)
    xz = np.stack([np.interp(u, dist, pts[:, 0]), np.interp(u, dist, pts[:, 1])], 1)
    bot = np.interp(u, dist, bottoms)
    top = np.interp(u, dist, tops)
    # the way the face looks: across the run, towards the middle of the level
    tangent = np.gradient(xz, axis=0)
    tangent /= np.linalg.norm(tangent, axis=1)[:, None]
    normal = np.stack([-tangent[:, 1], tangent[:, 0]], 1)
    flip = np.sum(normal * -xz, axis=1) < 0
    normal[flip] *= -1
    n1, n2, n3, n4 = (Noise1(rng) for _ in range(4))
    off = rng.uniform(0, 500)
    height = top - bot
    # ragged top, ends sloping down where the run joins nothing
    ragged = top + height * (0.08 * n1(u / 3.0 + off) + 0.05 * blocky(n2, u + off, 4.0))
    ends = np.ones(cols)
    ramp = min(10.0, length * 0.3)
    if not joined_start:
        ends = np.minimum(ends, np.clip(u / ramp, 0, 1) ** 0.6)
    if not joined_end:
        ends = np.minimum(ends, np.clip((length - u) / ramp, 0, 1) ** 0.6)
    ragged = bot + (ragged - bot) * (0.25 + 0.75 * ends)
    rows = 14
    v = np.linspace(0, 1, rows)
    face = np.zeros((rows, cols, 3))
    col = np.zeros((rows, cols, 3))
    buttress = blocky(n3, u + off * 2, rng.uniform(3.0, 5.0))  # -1..1 per column block
    gully = np.clip(n4(u / 2.2 + off) * 2.5 - 1.6, 0, 1)        # now and then a gully
    for i, t in enumerate(v):
        y = bot - 4.0 + (ragged + 4.0 - bot) * t
        hh = np.clip((y - bot) / np.maximum(height, 1), 0, 1)
        strata = blocky(n1, y * 1.3 + off, 1.0) * 0.35
        out = 1.4 * buttress + strata - 2.2 * gully - 1.6 * hh  # leaning back towards the top
        out += 0.5 * n2(u / 1.1 + y * 0.7 + off)
        face[i, :, 0] = xz[:, 0] + normal[:, 0] * out
        face[i, :, 2] = xz[:, 1] + normal[:, 1] * out
        face[i, :, 1] = y + 0.35 * n3(u / 1.7 + i * 3.1 + off)
        shade = ROCK * (0.85 + 0.25 * buttress[:, None]).reshape(-1, 1) * (0.7 + 0.3 * hh)[:, None]
        shade = shade * (1 - 0.55 * gully)[:, None] + ROCK_DARK * (0.55 * gully)[:, None]
        ledge = (strata > 0.2)[:, None] if np.ndim(strata) else np.full((cols, 1), strata > 0.2)
        shade = np.where(ledge, shade * 0.7 + LEDGE * 0.3, shade)
        col[i] = shade
    col[-1] = col[-1] * 0.4 + RIM * 0.6  # the top edge, rim-lit
    col[-2] = col[-2] * 0.75 + RIM * 0.25
    n3d = np.stack([normal[:, 0], np.zeros(cols), normal[:, 1]], 1)
    mesh.grid(face, bake(face, col, n3d[None]))
    # lit windows: cottages built into the rock, on the buttresses, a third to two thirds of the way up
    spots = [j for j in range(3, cols - 3) if buttress[j] > 0.1 and gully[j] < 0.1 and ends[j] > 0.99]
    for j in rng.permutation(spots)[:windows]:
        i = int(rng.integers(5, 10))
        p = face[i, j] + n3d[j] * 0.25
        right = np.array([tangent[j, 0], 0.0, tangent[j, 1]])
        up = np.array([0.0, 1.0, 0.0])
        quad(mesh, p - n3d[j] * 0.05, right, up, 1.1, 1.4, ROCK_DARK * 0.6)  # its frame
        quad(mesh, p, right, up, 0.7, 1.0, WINDOW * rng.uniform(0.85, 1.0))
        if rng.uniform() < 0.5:  # a pair
            quad(mesh, p + right * 1.6 - n3d[j] * 0.05, right, up, 1.1, 1.4, ROCK_DARK * 0.6)
            quad(mesh, p + right * 1.6, right, up, 0.7, 1.0, WINDOW * rng.uniform(0.85, 1.0))
    # the cap: from the face's top edge back and up a little, then down behind, rough and mossy
    back = np.array([1.0, 1.6, 3.5, 6.5, 9.0, 10.5])
    rise = np.array([0.2, 0.5, 0.6, 0.2, -0.8, -1.0])
    cap = np.zeros((len(back) + 1, cols, 3))
    ccol = np.zeros((len(back) + 1, cols, 3))
    cap[0] = face[-1]
    ccol[0] = col[-1]
    for k, (b, r) in enumerate(zip(back, rise)):
        bump = 0.5 * n4(u / 2.5 + k * 1.7 + off)
        y = ragged + r * (1 + 0.15 * height) * ends + bump
        if k == len(back) - 1:
            y = bot - 4.0 + 0 * y
        cap[k + 1, :, 0] = face[-1, :, 0] - normal[:, 0] * b
        cap[k + 1, :, 2] = face[-1, :, 2] - normal[:, 1] * b
        cap[k + 1, :, 1] = y
        ccol[k + 1] = MOSS * (0.8 + 0.3 * rng.uniform(0, 1, (cols, 1)))
    ccol[1] = (col[-1] + MOSS) / 2
    ccol[2] = MOSS * 0.6 + RIM * 0.4
    mesh.grid(cap, bake(cap, ccol, np.array([0.0, 1.0, 0.0])))


def lathe(mesh, profile, sides, col, centre=(0.0, 0.0, 0.0), shade=True):
    """A solid of revolution round the y axis from (radius, y) pairs, bottom to top, closed at the top."""
    a = np.linspace(0, 2 * np.pi, sides + 1)
    pts = np.array([[(centre[0] + r * np.cos(t), centre[1] + y, centre[2] + r * np.sin(t)) for t in a]
                    for r, y in profile])
    cols = np.tile(np.asarray(col, float), (len(profile), sides + 1, 1))
    if shade:
        out = pts - np.array([centre[0], pts[..., 1].mean(), centre[2]])
        cols = bake(pts, cols, out)
    mesh.grid(pts, cols)


def box(mesh, lo, hi, col):
    """An axis-aligned box from corner lo to corner hi, shaded face by face."""
    lo, hi = np.asarray(lo, float), np.asarray(hi, float)
    for axis in range(3):
        for side in (0, 1):
            n = np.zeros(3)
            n[axis] = 1 if side else -1
            a, b = [k for k in range(3) if k != axis]
            p = np.zeros((2, 2, 3))
            for i in range(2):
                for j in range(2):
                    q = lo.copy()
                    q[axis] = hi[axis] if side else lo[axis]
                    q[a] = hi[a] if i else lo[a]
                    q[b] = hi[b] if j else lo[b]
                    p[i, j] = q
            mesh.grid(p, bake(p, np.tile(np.asarray(col, float), (2, 2, 1)), n))


def lighthouse(rng):
    """The lighthouse on its islet with the keeper's cottage: origin at the islet's foot (a little under the sea), the
    tower on the origin and the lamp room's middle 11.13 up, so standing at the game's beam (h001's rotating light,
    entity 42A3128E at -63.78 14.53 119.62) less 3.4 puts the lamp on the beam; the cottage's front faces +z."""
    mesh = Mesh()
    noise = Noise1(rng)
    # the islet: a low lumpy rock, longer along x
    a = np.linspace(0, 2 * np.pi, 41)
    rings = [(-3.0, 1.0), (0.0, 1.0), (1.4, 0.85), (2.4, 0.6), (3.0, 0.3), (3.2, 0.0)]
    pts = np.array([[(1.0 + (7.0 * s) * np.cos(t) * (1 + 0.18 * noise(t * 3 + y)), y + 0.4 * noise(t * 5 + 9 * y),
                      (4.5 * s) * np.sin(t) * (1 + 0.18 * noise(t * 3 + y + 50))) for t in a] for y, s in rings])
    cols = np.tile(ROCK, (len(rings), 41, 1)) * np.linspace(0.75, 1.0, len(rings))[:, None, None]
    cols[-2:] = MOSS
    mesh.grid(pts, bake(pts, cols, pts - np.array([0, 0, 0])))
    # the tower: pale, weathered, with two dark bands
    pale, band = np.array([0.62, 0.62, 0.58]), np.array([0.22, 0.08, 0.07])
    for y0, y1, col in ((2.6, 4.8, pale), (4.8, 5.8, band), (5.8, 7.8, pale), (7.8, 8.8, band), (8.8, 10.2, pale)):
        r0, r1 = 1.15 - 0.04 * (y0 - 2.6), 1.15 - 0.04 * (y1 - 2.6)
        lathe(mesh, [(r0, y0), (r1, y1)], 12, col)
    lathe(mesh, [(0.85, 10.2), (1.35, 10.35), (1.35, 10.55), (0.7, 10.6)], 12, ROCK_DARK)  # the gallery
    lathe(mesh, [(0.62, 10.6), (0.62, 11.66)], 8, WINDOW, shade=False)  # the lamp room, lit
    lathe(mesh, [(0.78, 11.66), (0.4, 12.26), (0.08, 12.76), (0.0, 13.16)], 8, ROCK_DARK)
    # the keeper's cottage beside it, two lit windows on its front
    box(mesh, (1.6, 2.2, -1.2), (4.8, 4.4, 1.3), np.array([0.40, 0.39, 0.36]))
    roof = np.array([[(1.4, 4.4, -1.45), (1.4, 5.6, 0.05), (1.4, 4.4, 1.55)],
                     [(5.0, 4.4, -1.45), (5.0, 5.6, 0.05), (5.0, 4.4, 1.55)]])
    mesh.grid(roof, bake(roof, np.tile(np.array([0.16, 0.10, 0.09]), (2, 3, 1)), np.array([0.0, 1.0, 0.0])))
    for x in (2.4, 4.0):
        quad(mesh, (x, 3.3, 1.32), np.array([1.0, 0, 0]), np.array([0, 1.0, 0]), 0.55, 0.75, WINDOW)
    box(mesh, (3.9, 4.6, -0.6), (4.3, 6.0, -0.2), ROCK_DARK)  # the chimney
    mesh.write("lighthouse.obj", "# h001's lighthouse, made by tools/models/make_cliffs.py from numbers\n")


def ship(rng):
    """A small old sailing ship, its waterline at y 0, bow towards +x; a lit cabin at the stern."""
    mesh = Mesh()
    wood, dark = np.array([0.22, 0.15, 0.10]), np.array([0.10, 0.07, 0.05])
    xs = np.linspace(-5.0, 5.0, 21)
    secs = []
    for x in xs:
        half = 1.6 * np.sqrt(max(0.0, 1 - ((x - 0.8) / 4.6) ** 2)) if x > -4.2 else 1.35
        half = max(half, 0.05)
        deck = 1.2 + (1.2 if x < -2.6 else 0.0) + 0.5 * max(0.0, x - 3.5)
        keel = -2.2 * min(1.0, (5.0 - abs(x)) / 1.5) - 0.3
        sec = []
        for t in np.linspace(-1, 1, 9):
            ang = t * np.pi / 2
            yy = keel * np.cos(ang) + deck * abs(t) ** 3  # round below, flaring up to the deck
            zz = half * np.sin(ang) * (0.75 + 0.25 * abs(t))
            sec.append((x, yy if abs(t) < 1 else deck, zz))
        secs.append(sec)
    hull = np.array(secs)
    cols = np.tile(wood, hull.shape[:2] + (1,))
    cols[:, 3:6] = dark  # tarred below the waterline
    mesh.grid(hull, bake(hull, cols, np.stack([np.zeros(hull.shape[:2]), np.zeros(hull.shape[:2]), hull[..., 2]], -1)
                         + np.array([0, 0.01, 0])))
    deck = hull[:, [0, 8]]
    mesh.grid(deck, bake(deck, np.tile(dark * 1.3, deck.shape[:2] + (1,)), np.array([0.0, 1.0, 0.0])))
    # the stern cabin with lit windows
    box(mesh, (-4.6, 2.4, -1.0), (-2.9, 3.6, 1.0), wood * 0.9)
    for z in (-0.5, 0.5):
        quad(mesh, (-4.62, 3.0, z), np.array([0, 0, 1.0]), np.array([0, 1.0, 0]), 0.35, 0.45, WINDOW)
    for x in (-4.1, -3.4):
        quad(mesh, (x, 3.0, 1.02), np.array([1.0, 0, 0]), np.array([0, 1.0, 0]), 0.35, 0.4, WINDOW)
        quad(mesh, (x, 3.0, -1.02), np.array([1.0, 0, 0]), np.array([0, 1.0, 0]), 0.35, 0.4, WINDOW)
    # the mast, its two yards and a torn sail; a bowsprit and a pennant
    lathe(mesh, [(0.14, 1.2), (0.09, 8.3)], 6, dark, centre=(0.6, 0, 0))
    for y, w in ((6.6, 2.4), (3.6, 2.8)):
        p = np.array([[(0.55, y - 0.06, -w), (0.55, y - 0.06, w)], [(0.55, y + 0.06, -w), (0.55, y + 0.06, w)]])
        mesh.grid(p, np.tile(dark, (2, 2, 1)))
    rows, ncol = 6, 9
    sail = np.zeros((rows, ncol, 3))
    noise = Noise1(rng)
    for i in range(rows):
        for j in range(ncol):
            v, z = i / (rows - 1), -2.3 + 4.6 * j / (ncol - 1)
            ragged = 0.7 * max(0.0, noise(j * 1.9 + 3) + 0.2) if i == 0 else 0.0
            sail[i, j] = (0.45 + 0.5 * np.sin(np.pi * j / (ncol - 1)) * (1 - v) * 0.6, 3.7 + 2.85 * v + ragged, z)
    scol = np.tile(np.array([0.36, 0.35, 0.31]), (rows, ncol, 1)) * rng.uniform(0.8, 1.0, (rows, ncol, 1))
    mesh.grid(sail, bake(sail, scol, np.array([1.0, 0.0, 0.0])))
    bow = [(4.6, 1.8, 0.0), (6.6, 3.0, 0.0)]
    p = np.array([[bow[0], bow[1]], [(bow[0][0], bow[0][1] + 0.12, 0), (bow[1][0], bow[1][1] + 0.12, 0)]])
    mesh.grid(p, np.tile(dark, (2, 2, 1)))
    flag = np.array([[(0.6, 8.3, 0.0), (0.6, 8.3, 0.0)], [(0.6, 7.7, 0.0), (0.6, 8.0, -1.1)]])
    mesh.grid(flag, np.tile(np.array([0.18, 0.05, 0.05]), (2, 2, 1)))
    mesh.write("ship.obj", "# h001's ship in the cove, made by tools/models/make_cliffs.py from numbers\n")


if __name__ == "__main__":
    rng = np.random.default_rng(4201)
    mesh = Mesh()
    for k, (pts, bottoms, tops) in enumerate(RUNS):
        run(mesh, rng, pts, bottoms, tops, windows={0: 5, 1: 2, 3: 3}.get(k, 0))
    mesh.write("cliffs.obj", "# h001's sea cliffs, made by tools/models/make_cliffs.py from numbers\n")
    lighthouse(np.random.default_rng(4202))
    ship(np.random.default_rng(4203))
