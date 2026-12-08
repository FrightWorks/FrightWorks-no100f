"""Builds new shrubs for h001 from numbers only: no original model, texture or picture is read.

A shrub is a dark core with many small leaf clumps on and just under its surface. Each clump is a low icosphere whose
corners are pushed in and out at random, so it reads as a crinkly bunch of leaves. Colours are baked in: greens that
vary from clump to clump, darker low down and on the sides of a clump that face into the bush (a cheap ambient
occlusion), lighter at the top. The rose bush is a lower, wider shrub with rose blooms (small red clumps with a darker
heart) dotted over its upper half.

Run with any Python 3 that has numpy:
    python tools/models/make_shrubs.py
Writes reimagined/shrub.obj and reimagined/rosebush.obj (game axes: y up, facing +z, the foot at the origin;
"v x y z r g b" and "f a b c"), which h001.txt's "model" lines stand in the level. The build is deterministic (seeded):
the same script gives the same files.

Sizes are in game units (Scooby is about 1.3 tall): the shrub is about 1.2 across and 1.0 high, the rose bush about
0.9 across and 0.6 high. Bigger or smaller ones come from the model line's SCALE.
"""
import math, os
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "reimagined")


def icosphere(subdiv):
    """Unit icosphere: (vertices (n, 3), faces (m, 3))."""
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


class Mesh:
    def __init__(self):
        self.v, self.c, self.f = [], [], []
        self.n = 0

    def add(self, verts, cols, faces):
        self.v.append(verts)
        self.c.append(cols)
        self.f.append(faces + self.n)
        self.n += len(verts)

    def write(self, path, header):
        v, c, f = np.concatenate(self.v), np.concatenate(self.c), np.concatenate(self.f)
        with open(path, "w", newline="\n") as out:
            out.write(header)
            for p, col in zip(v, np.clip(c, 0, 1)):
                out.write(f"v {p[0]:.4f} {p[1]:.4f} {p[2]:.4f} {col[0]:.3f} {col[1]:.3f} {col[2]:.3f}\n")
            for a, b, cc in f:
                out.write(f"f {a + 1} {b + 1} {cc + 1}\n")
        print(f"{os.path.relpath(path, ROOT)}: {len(f)} triangles")


def surface_points(rng, count, radii, min_gap):
    """Points spread over an ellipsoid's upper part (y >= -0.35 of its height), no two closer than min_gap."""
    pts = []
    tries = 0
    while len(pts) < count and tries < count * 200:
        tries += 1
        d = rng.normal(size=3)
        d /= np.linalg.norm(d)
        if d[1] < -0.35:
            continue
        p = d * radii
        if all(np.linalg.norm(p - q) >= min_gap for q in pts):
            pts.append(p)
    return np.array(pts)


def leafy_shrub(mesh, rng, radii, centre_y, clumps, clump_r, greens, gap):
    """A shrub: a dark core ellipsoid plus `clumps` leaf clumps over it. Returns the clump centres (bush space)."""
    radii = np.asarray(radii, float)
    centre = np.array([0.0, centre_y, 0.0])
    top = centre_y + radii[1]
    # the core: fills the gaps between clumps with shadowed leaves
    cv, cf = icosphere(2)
    core = cv * radii * 0.86
    core += cv * radii * 0.04 * rng.uniform(-1, 1, (len(cv), 1))
    shade = 0.45 + 0.25 * np.clip((core[:, 1] + radii[1]) / (2 * radii[1]), 0, 1)
    mesh.add(core + centre, np.outer(shade, greens[0]), cf)
    # the clumps
    lv, lf = icosphere(1)
    pts = surface_points(rng, clumps, radii * 0.93, gap)
    for p in pts:
        r = clump_r * rng.uniform(0.75, 1.25)
        jitter = rng.uniform(0.72, 1.18, (len(lv), 1))
        verts = lv * r * jitter
        world = verts + p + centre
        out = p / np.linalg.norm(p)
        n = lv
        # ambient occlusion: the side of the clump facing into the bush and the low ones are darker
        facing = np.clip(0.5 + 0.5 * (n @ out), 0, 1)
        height = np.clip((world[:, 1] - (centre_y - radii[1])) / (top - (centre_y - radii[1])), 0, 1)
        ao = 0.38 + 0.42 * facing + 0.28 * height
        base = greens[rng.integers(1, len(greens))] * rng.uniform(0.85, 1.12)
        tip = np.clip(n[:, 1], 0, 1)[:, None] * 0.12  # sunlit tops of the leaves a touch lighter
        cols = np.outer(ao, base) + tip * base
        mesh.add(world, cols, lf)
    return pts + centre


GREENS = np.array([
    (0.10, 0.20, 0.08),  # the core's
    (0.20, 0.38, 0.14),
    (0.16, 0.33, 0.12),
    (0.24, 0.42, 0.16),
    (0.18, 0.36, 0.17),
    (0.22, 0.35, 0.11),
])
ROSE_GREENS = np.array([
    (0.08, 0.17, 0.07),
    (0.16, 0.30, 0.11),
    (0.13, 0.27, 0.10),
    (0.19, 0.33, 0.12),
])
ROSE_REDS = np.array([(0.62, 0.06, 0.09), (0.70, 0.10, 0.12), (0.55, 0.04, 0.10), (0.75, 0.16, 0.18)])


def shrub():
    rng = np.random.default_rng(1601)
    mesh = Mesh()
    leafy_shrub(mesh, rng, (0.60, 0.50, 0.60), 0.48, 150, 0.15, GREENS, 0.085)
    mesh.write(os.path.join(OUT, "shrub.obj"),
               "# h001's round shrub: made by tools/models/make_shrubs.py from numbers only\n")


def rosebush():
    rng = np.random.default_rng(2608)
    mesh = Mesh()
    radii = np.array([0.46, 0.30, 0.46])
    centres = leafy_shrub(mesh, rng, radii, 0.28, 90, 0.11, ROSE_GREENS, 0.07)
    # blooms: on the clumps of the upper half, each a red clump with a darker heart pushed into it
    bv, bf = icosphere(1)
    upper = [p for p in centres if p[1] > 0.28 + 0.05]
    order = rng.permutation(len(upper))
    for i in order[:18]:
        p = upper[i]
        out = (p - np.array([0, 0.28, 0])) / np.linalg.norm(p - np.array([0, 0.28, 0]))
        at = p + out * 0.07
        r = rng.uniform(0.055, 0.075)
        verts = bv * r * rng.uniform(0.85, 1.12, (len(bv), 1))
        verts[:, 1] *= 0.8
        red = ROSE_REDS[rng.integers(len(ROSE_REDS))]
        shade = 0.55 + 0.45 * np.clip(0.5 + 0.5 * (bv @ out), 0, 1)
        mesh.add(verts + at, np.outer(shade, red), bf)
        heart = bv * r * 0.45 + at + out * r * 0.62
        mesh.add(heart, np.tile(red * 0.45, (len(bv), 1)), bf)
    mesh.write(os.path.join(OUT, "rosebush.obj"),
               "# h001's rose bush: made by tools/models/make_shrubs.py from numbers only\n")


if __name__ == "__main__":
    shrub()
    rosebush()
