"""Builds the trees of h001's dark forest (the far woods round the grounds, in place of the painted treeline cards),
also used round h002, from numbers only: no original model, texture or picture of the game's is read.

Two kinds, a few of each, seen from 120 to 160 units away, so they are cheap and untextured (vertex colours only):
- Firs: a crooked trunk carrying 11 to 16 tiers of drooping, jagged branches (each tier a ring of spikes round a
  low cone, its underside darker), narrowing to a bent tip; some lean, some are thin on one side, and a few dead bare
  branches stick out under the lowest tiers.
- Snags: dead trees, a gnarled trunk splitting into crooked, tapering branches three or four times, no leaves.
Colours are near black: dark blue-greens for the firs, grey-browns for the snags, a little lighter where the moon
would catch them (tops and tips), darkest underneath, so the forest reads as a silhouette against the mountains.

Every trunk goes on 8 units below the foot (y 0), so a tree stood a little high on sloping ground, or behind the
ground's edge, shows no floating base.

Run with any Python 3 that has numpy:
    python tools/models/make_forest.py
Writes reimagined/forest_fir_a.obj ... forest_fir_d.obj and forest_snag_a.obj ... forest_snag_c.obj (game axes: y up,
the foot at the origin; "v x y z r g b" and "f a b c"), which h001.txt's and h002.txt's "model" lines stand round the
grounds, and the band of woods behind them for each level (forest_understory.obj, forest_understory_h002.obj). For
h002 also a canopy forest farther out (forest_canopy_h002.obj): rows of round, lumpy broadleaf crowns in misty
blue-greens, lighter than the firs, with now and then a bare branch above them, in place of its lighter painted
treeline. The build is deterministic (seeded).
"""
import os
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "reimagined")
BURY = 8.0  # how far every trunk goes on below the foot


class Mesh:
    def __init__(self):
        self.v, self.c, self.f = [], [], []

    def add(self, verts, cols, faces):
        n = len(self.v)
        self.v += [tuple(p) for p in verts]
        self.c += [tuple(c) for c in cols]
        self.f += [tuple(np.asarray(t) + n) for t in faces]

    def write(self, name, header):
        path = os.path.join(OUT, name)
        with open(path, "w", newline="\n") as out:
            out.write(header)
            for p, c in zip(self.v, np.clip(self.c, 0, 1)):
                out.write(f"v {p[0]:.3f} {p[1]:.3f} {p[2]:.3f} {c[0]:.3f} {c[1]:.3f} {c[2]:.3f}\n")
            for a, b, c in self.f:
                out.write(f"f {a + 1} {b + 1} {c + 1}\n")
        top = max(p[1] for p in self.v)
        print(f"{os.path.relpath(path, ROOT)}: {len(self.f)} triangles, {top:.1f} tall")


def frame(d):
    """Two unit vectors perpendicular to d and to each other."""
    a = np.array([0.0, 1.0, 0.0]) if abs(d[1]) < 0.9 else np.array([1.0, 0.0, 0.0])
    t1 = np.cross(d, a)
    t1 /= np.linalg.norm(t1)
    return t1, np.cross(d, t1)


def tube(mesh, pts, radii, cols, sides=5):
    """A tube along the points (a ring of `sides` round each), closed at the far end with a point."""
    pts = np.asarray(pts, float)
    verts, colv, faces = [], [], []
    for i, (p, r) in enumerate(zip(pts, radii)):
        d = pts[min(i + 1, len(pts) - 1)] - pts[max(i - 1, 0)]
        d /= np.linalg.norm(d)
        t1, t2 = frame(d)
        for k in range(sides):
            a = 2 * np.pi * k / sides
            verts.append(p + r * (np.cos(a) * t1 + np.sin(a) * t2))
            colv.append(cols[i])
    for i in range(len(pts) - 1):
        for k in range(sides):
            a, b = i * sides + k, i * sides + (k + 1) % sides
            faces += [(a, b, a + sides), (b, b + sides, a + sides)]
    tip = len(verts)
    verts.append(pts[-1] + (pts[-1] - pts[-2]) * 0.15)
    colv.append(cols[-1])
    last = (len(pts) - 1) * sides
    faces += [(last + k, last + (k + 1) % sides, tip) for k in range(sides)]
    mesh.add(verts, colv, faces)


CANOPY_GREEN = np.array([0.170, 0.290, 0.275])  # the canopy forest: misty blue-greens, lighter than the firs
CANOPY_TOP = np.array([0.210, 0.340, 0.315])
CANOPY_UNDER = np.array([0.080, 0.140, 0.140])
CANOPY_HAZE = np.array([0.260, 0.380, 0.400])  # what the back rows fade towards
FIR_GREEN = np.array([0.030, 0.050, 0.048])
FIR_TOP = np.array([0.050, 0.078, 0.074])
FIR_UNDER = np.array([0.012, 0.018, 0.019])
BARK = np.array([0.035, 0.030, 0.028])
DEAD = np.array([0.060, 0.056, 0.052])


def fir(name, seed, height, widest, tiers, lean=0.0, crook=0.0, thin_side=0.0, dead_branches=5):
    rng = np.random.default_rng(seed)
    mesh = Mesh()
    lean_dir = rng.uniform(0, 2 * np.pi)
    ld = np.array([np.cos(lean_dir), 0.0, np.sin(lean_dir)])
    crook_dir = rng.uniform(0, 2 * np.pi)
    cd = np.array([np.cos(crook_dir), 0.0, np.sin(crook_dir)])

    def axis(y):
        """The trunk's middle at height y: leaning, its top bending away (crook)."""
        u = max(y, 0.0) / height
        return np.array([0.0, y, 0.0]) + ld * lean * u * height + cd * crook * height * max(0.0, u - 0.7) ** 2 / 0.09

    ys = np.linspace(-BURY, height * 0.98, 12)
    tube(mesh, [axis(y) for y in ys], [0.55 * widest / 6 * (1 - 0.85 * max(y, 0) / height) for y in ys],
         [BARK * (0.8 + 0.4 * max(y, 0) / height) for y in ys], sides=6)
    thin_dir = rng.uniform(0, 2 * np.pi)
    starts = np.linspace(0.16, 0.9, tiers) + rng.uniform(-0.012, 0.012, tiers)
    for i, s in enumerate(starts):
        t = i / (tiers - 1)
        y0 = s * height
        reach = widest * min(1.0, 0.75 + 2.5 * t) * (1 - t) ** 0.85 * rng.uniform(0.85, 1.12) + 0.4
        h = height * (0.13 - 0.05 * t)
        k = int(rng.integers(10, 14))
        apex, under = axis(y0 + h), axis(y0 + 0.12 * h)
        verts, cols = [apex, under], [FIR_TOP * rng.uniform(0.9, 1.1), FIR_UNDER]
        phase = rng.uniform(0, 2 * np.pi)
        for j in range(k):
            for half in (0, 1):
                a = phase + 2 * np.pi * (j + 0.5 * half) / k + rng.uniform(-0.12, 0.12)
                side = 1 - thin_side * max(0.0, np.cos(a - thin_dir))
                if half == 0:  # a spike's tip: out, drooping
                    r = reach * side * rng.uniform(0.75, 1.2)
                    y = y0 - h * rng.uniform(0.15, 0.35)
                    col = FIR_GREEN * rng.uniform(0.85, 1.15)
                else:  # the notch between two spikes: further in, higher
                    r = reach * side * rng.uniform(0.45, 0.6)
                    y = y0 + h * 0.1
                    col = FIR_GREEN * 0.75
                c = axis(y)
                verts.append(c + r * np.array([np.cos(a), 0.0, np.sin(a)]))
                cols.append(col)
        n = 2 * k
        faces = [(0, 2 + m, 2 + (m + 1) % n) for m in range(n)] + [(1, 2 + (m + 1) % n, 2 + m) for m in range(n)]
        mesh.add(verts, cols, faces)
    # the bent tip
    tip_ys = np.linspace(height * 0.9, height * 1.04, 4)
    tube(mesh, [axis(y) for y in tip_ys], [0.35, 0.22, 0.12, 0.05], [FIR_TOP] * 4, sides=4)
    # dead bare branches under the lowest tiers
    for _ in range(dead_branches):
        y = height * rng.uniform(0.06, 0.2)
        a = rng.uniform(0, 2 * np.pi)
        out = np.array([np.cos(a), rng.uniform(-0.25, 0.15), np.sin(a)])
        out /= np.linalg.norm(out)
        length = widest * rng.uniform(0.35, 0.7)
        p0 = axis(y)
        pts = [p0 + out * length * u + np.array([0, -0.08 * length * u * u, 0]) for u in (0, 0.5, 1)]
        tube(mesh, pts, [0.12, 0.08, 0.03], [DEAD] * 3, sides=3)
    mesh.write(name, "# h001's forest: a dark fir, made by tools/models/make_forest.py from numbers\n")


def snag(name, seed, height, spread, depth=3, broken=False):
    rng = np.random.default_rng(seed)
    mesh = Mesh()

    def grow(p, d, length, radius, level):
        segs = 5 if level == 0 else 4 if level == 1 else 3
        pts, radii = [p], [radius]
        q, dd = p.copy(), d.copy()
        for i in range(segs):
            dd = dd + rng.normal(0, 0.22 if level else 0.08, 3)
            dd[1] = max(dd[1], -0.15)
            dd /= np.linalg.norm(dd)
            q = q + dd * length / segs
            pts.append(q.copy())
            radii.append(radius * (1 - 0.6 * (i + 1) / segs))
        u = np.clip((np.array(pts)[:, 1]) / height, 0, 1)
        tube(mesh, pts, radii, [BARK * (1 - x) + DEAD * x for x in u], sides=5 if level < 2 else 4)
        if level >= depth or (broken and level == 0 and rng.uniform() < 0.0):
            return
        kids = int(rng.integers(2, 4)) if level else int(rng.integers(3, 5))
        phase = rng.uniform(0, 2 * np.pi)
        for c in range(kids):
            at = int(rng.integers(max(1, segs // 2), segs + 1)) if level else segs - int(rng.integers(0, 3))
            base = np.array(pts[at])
            a = phase + 2 * np.pi * c / kids + rng.uniform(-0.5, 0.5)  # round the branch, not all one way
            out = np.array([np.cos(a), 0.0, np.sin(a)])
            up = rng.uniform(0.5, 1.2) if level < 2 else rng.uniform(-0.1, 0.9)
            nd = dd * 0.4 + out * spread + np.array([0, up, 0])
            nd /= np.linalg.norm(nd)
            grow(base, nd, length * rng.uniform(0.6, 0.8), radii[at] * 0.8, level + 1)

    trunk = height * (0.36 if broken else 0.42)
    pts = [np.array([0.0, -BURY, 0.0]), np.array([0.0, 0.0, 0.0])]
    tube(mesh, pts, [height * 0.05, height * 0.045], [BARK * 0.8] * 2, sides=6)
    grow(np.array([0.0, 0.0, 0.0]), np.array([0.0, 1.0, 0.0]), trunk, height * 0.045, 0)
    mesh.write(name, "# h001's forest: a dead tree, made by tools/models/make_forest.py from numbers\n")


def icosphere(subdiv):
    """Unit icosphere: (vertices (n, 3), faces (m, 3)), wound outwards."""
    t = (1 + 5 ** 0.5) / 2
    v = [(-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0), (0, -1, t), (0, 1, t), (0, -1, -t), (0, 1, -t),
         (t, 0, -1), (t, 0, 1), (-t, 0, -1), (-t, 0, 1)]
    f = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6),
         (7, 1, 8), (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10),
         (8, 6, 7), (9, 8, 1)]
    v = [np.array(p, float) / np.linalg.norm(p) for p in v]
    for _ in range(subdiv):
        cache, nf = {}, []

        def mid(a, b):
            k = (min(a, b), max(a, b))
            if k not in cache:
                m = v[a] + v[b]
                v.append(m / np.linalg.norm(m))
                cache[k] = len(v) - 1
            return cache[k]

        for a, b, c in f:
            ab, bc, ca = mid(a, b), mid(b, c), mid(c, a)
            nf += [(a, ab, ca), (b, bc, ab), (c, ca, bc), (ab, bc, ca)]
        f = nf
    return np.array(v), np.array(f)


def canopy(name, seed, radius, a0, a1, low, high, rows=3, row_gap=3.5):
    """A canopy forest seen from afar: `rows` rows of round broadleaf crowns round the level's middle, the front row at
    `radius` (a function of the angle in degrees), each further row `row_gap` out, from a0 to a1 degrees (from +z
    towards +x). Crown tops between `low` and `high` (world heights: the model stands at the origin), each row a
    little higher and hazier than the one in front, sinking at both ends. Each crown is a cluster of leafy puffs (small
    round balls, each its own shade, lighter on top) over a dark core, with a second, lower cluster filling down
    towards the ground, and a dark wall behind the last row closes the gaps; now and then a bare forked branch sticks
    up out of the crowns."""
    rng = np.random.default_rng(seed)
    mesh = Mesh()
    sv, sf = icosphere(1)

    def ball(c, r, top_col, low_col, haze):
        verts = sv * rng.uniform(0.86, 1.1, (len(sv), 1)) * r * np.array([1.0, 0.82, 1.0]) + c
        up = np.clip(0.5 + 0.5 * sv[:, 1], 0, 1)[:, None]
        cols = (low_col + (top_col - low_col) * up ** 1.3) * rng.uniform(0.86, 1.12)
        mesh.add(verts, cols * (1 - haze) + CANOPY_HAZE * haze, sf)

    def blob(c, rx, ry, top_col, low_col, haze, puffs):
        ball(c, 0.82 * min(rx, ry), low_col * 1.1, low_col, haze)  # the core, dark
        for _ in range(puffs):  # puffs over the upper part of the crown's outline
            u = rng.normal(0, 1, 3)
            u[1] = abs(u[1]) * 0.9 + 0.1
            u /= np.linalg.norm(u)
            pr = rng.uniform(0.26, 0.46) * rx
            p = c + u * np.array([rx, ry, rx]) * (1 - 0.55 * pr / rx)
            k = np.clip(0.5 + 0.5 * u[1], 0, 1)
            ball(p, pr, top_col, low_col + (top_col - low_col) * 0.4 * k, haze)

    def ends(a):
        e = min(a - a0, a1 - a)
        return float(np.clip(e / 12, 0, 1)) ** 0.5

    for row in range(rows):
        haze = 0.22 * row
        a = a0
        while a < a1:
            r0 = radius(a) + row * row_gap + rng.uniform(-1.0, 1.0)
            big = rng.uniform(3.6, 5.6) * (1 + 0.12 * row)
            top = rng.uniform(low, high) + 2.5 * row
            top = -6 + (top + 6) * ends(a)
            d = np.array([np.sin(np.radians(a)), 0.0, np.cos(np.radians(a))])
            c = d * r0 + np.array([0, top - 0.8 * big, 0])
            tint = rng.uniform(0.85, 1.12)
            blob(c, big, 0.8 * big, CANOPY_TOP * tint, CANOPY_GREEN * tint, haze, 14)
            blob(c - np.array([0, 1.25 * big, 0]) + d * 0.6, 0.95 * big, 0.9 * big, CANOPY_GREEN * tint,
                 CANOPY_UNDER, haze, 5)
            if rng.uniform() < 0.11 and ends(a) > 0.9:  # a bare branch above the crowns
                base = c + np.array([0, 0.45 * big, 0])
                lean = rng.normal(0, 0.18, 3) * np.array([1, 0, 1])
                tip = base + np.array([0, rng.uniform(2.5, 4.5), 0]) + lean * 4
                pts = [base + (tip - base) * k / 4 + rng.normal(0, 0.12, 3) for k in range(5)]
                col = DEAD * 1.6 * (1 - haze) + CANOPY_HAZE * haze
                tube(mesh, pts, np.linspace(0.16, 0.03, 5), [col] * 5, sides=4)
                for k in (2, 3):
                    side = rng.normal(0, 1, 3) * np.array([1, 0, 1])
                    side = side / (np.linalg.norm(side) or 1)
                    twig = [pts[k], pts[k] + side * 0.9 + np.array([0, 0.9, 0]),
                            pts[k] + side * 1.6 + np.array([0, 1.9, 0])]
                    tube(mesh, twig, (0.07, 0.04, 0.02), [col] * 3, sides=3)
            # the next crown: about a crown's width along the row, overlapping
            a += np.degrees(big * rng.uniform(1.1, 1.5) / max(r0, 1.0))
    # the wall behind: from 8 below y 0 up to just under the back row's crowns
    back = (rows - 1) * row_gap + 2.5
    angles = np.linspace(a0, a1, int((a1 - a0) / 1.0) + 1)
    verts, cols, faces = [], [], []
    for k, a in enumerate(angles):
        d = np.array([np.sin(np.radians(a)), 0.0, np.cos(np.radians(a))])
        r = radius(a) + back
        top = -BURY + (low + BURY) * ends(a)
        verts += [d * r + np.array([0, -BURY, 0]), d * r + np.array([0, top, 0])]
        cols += [CANOPY_UNDER, CANOPY_GREEN * 0.8]
        if k:
            b = 2 * k
            faces += [(b - 2, b - 1, b), (b - 1, b + 1, b)]
    mesh.add(verts, cols, faces)
    mesh.write(name, "# h002's canopy forest, made by tools/models/make_forest.py from numbers\n")


def understory(name, seed, radius, a0, a1, low, high):
    """The dark woods behind the trees: a band round the level's middle at `radius` (a number, or a function of the
    angle in degrees), from 8 below y 0 up to a ragged top of low treetops and bushes between `low` and `high` (world
    heights: the model stands at the origin), from a0 to a1 degrees (from +z towards +x), sinking at both ends."""
    rng = np.random.default_rng(seed)
    mesh = Mesh()
    steps = int((a1 - a0) / 0.6)
    angles = np.linspace(a0, a1, steps + 1)
    # the top: overlapping rounded crowns with now and then a pointed one
    top = np.full(len(angles), low)
    i = 0
    while i < len(angles):
        w = int(rng.integers(3, 9))
        h = rng.uniform(low, high)
        pointed = rng.uniform() < 0.35
        for j in range(-w, w + 1):
            if 0 <= i + j < len(angles):
                u = abs(j) / (w + 1)
                top[i + j] = max(top[i + j], h - (h - low) * (u if pointed else u * u))
        i += int(rng.integers(2, w + 1))
    ends = np.minimum(angles - a0, a1 - angles)
    top = np.where(ends < 10, -BURY + (top + BURY) * np.clip(ends / 10, 0, 1) ** 0.5, top)
    verts, cols, faces = [], [], []
    for k, (a, t) in enumerate(zip(np.radians(angles), top)):
        r = (radius(np.degrees(a)) if callable(radius) else radius) + rng.uniform(-1.5, 1.5)
        d = np.array([np.sin(a), 0.0, np.cos(a)])
        verts += [d * r + np.array([0, -BURY, 0]), d * r + np.array([0, t, 0])]
        cols += [FIR_UNDER, FIR_GREEN * rng.uniform(0.6, 0.9)]
        if k:
            b = 2 * k
            faces += [(b - 2, b - 1, b), (b - 1, b + 1, b)]
    mesh.add(verts, cols, faces)
    mesh.write(name, "# h001's forest: the dark woods behind the trees, made by tools/models/make_forest.py\n")


if __name__ == "__main__":
    fir("forest_fir_a.obj", 501, height=34, widest=5.5, tiers=15)
    fir("forest_fir_b.obj", 502, height=28, widest=7.0, tiers=13, lean=0.04)
    fir("forest_fir_c.obj", 503, height=32, widest=6.0, tiers=14, lean=0.06, crook=0.05, thin_side=0.45)
    fir("forest_fir_d.obj", 504, height=22, widest=6.0, tiers=11, crook=0.03, thin_side=0.25)
    snag("forest_snag_a.obj", 601, height=34, spread=0.8, depth=4)
    snag("forest_snag_b.obj", 602, height=28, spread=1.1)
    snag("forest_snag_c.obj", 603, height=26, spread=1.0, depth=3, broken=True)
    understory("forest_understory.obj", 701, radius=168, a0=27, a1=309, low=9, high=17)
    # h002's: just behind where its painted treeline band stood (in front of its painted mountains), which runs round
    # all but the side towards h001. The band's corners as (degrees from +z towards +x, distance from the middle).
    band = ((94.6, 67.0), (110.1, 62.4), (125.6, 62.9), (143.5, 64.3), (158.7, 65.5), (173.1, 67.0), (185.8, 70.1),
            (200.6, 71.0), (217.3, 74.3), (230.9, 71.0), (245.9, 71.1), (261.0, 71.2), (276.2, 70.1), (293.0, 66.0),
            (306.2, 71.6), (321.2, 71.8), (336.1, 71.9), (350.9, 70.5), (366.1, 70.5))
    understory("forest_understory_h002.obj", 702, radius=lambda a: 1.0 + np.interp(a, *zip(*band)),
               a0=94.6, a1=366.1, low=5, high=9)
    # h002's canopy forest: where its lighter painted treeline stood (a ring of cards a little behind the band, the
    # trees in their bottom 43%, so up to about 16), as (degrees, distance) corners; the front row 1 inside it.
    ring = ((95.8, 65.7), (111.8, 66.9), (128.5, 69.8), (146.4, 71.4), (161.0, 72.6), (175.6, 73.6), (190.2, 73.6),
            (204.6, 74.9), (220.9, 78.2), (233.8, 75.8), (247.8, 76.8), (261.7, 77.3), (275.6, 77.5), (289.5, 77.2),
            (303.5, 76.6), (317.3, 76.7), (331.3, 76.3), (346.7, 75.5), (361.0, 73.5))
    canopy("forest_canopy_h002.obj", 801, radius=lambda a: np.interp(a, *zip(*ring)) - 1.0,
           a0=95.8, a1=361.0, low=14, high=20)
