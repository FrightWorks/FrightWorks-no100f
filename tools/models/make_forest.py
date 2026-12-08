"""Builds the trees of h001's dark forest (the far woods round the grounds, in place of the painted treeline cards)
from numbers only: no original model, texture or picture of the game's is read.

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
the foot at the origin; "v x y z r g b" and "f a b c"), which h001.txt's "model" lines stand round the grounds. The
build is deterministic (seeded).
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


def understory(name, seed, radius, a0, a1, low, high):
    """The dark woods behind the trees: a band round the level's middle at `radius`, from 8 below y 0 up to a ragged
    top of low treetops and bushes between `low` and `high` (world heights: the model stands at the origin), from
    a0 to a1 degrees (from +z towards +x), sinking at both ends."""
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
        r = radius + rng.uniform(-1.5, 1.5)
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
