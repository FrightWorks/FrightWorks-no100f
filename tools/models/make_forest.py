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

Run with any Python 3 that has numpy and Pillow:
    python tools/models/make_forest.py
Writes reimagined/forest_fir_a.obj ... forest_fir_d.obj and forest_snag_a.obj ... forest_snag_c.obj (game axes: y up,
the foot at the origin; "v x y z r g b" and "f a b c"), which h001.txt's and h002.txt's "model" lines stand round the
grounds, and the band of woods behind them for each level (forest_understory.obj, forest_understory_h002.obj). For
h002 also a canopy forest farther out (forest_canopy_h002_1.obj to _8.obj, parts of one ring), in place of its lighter painted treeline: rows of
broadleaf trees in misty greens, lighter than the firs, each a trunk forking into limbs under a crown of leaf clumps
(textured cards, "vt" and "f a/ta ...", with reimagined/canopy_leaves.png, a picture of leaf clumps the script draws
itself), with now and then a bare branch above them. The build is deterministic (seeded).
"""
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "reimagined")
BURY = 8.0  # how far every trunk goes on below the foot


class Mesh:
    def __init__(self, texture=None):
        self.v, self.c, self.f, self.ft, self.vt = [], [], [], [], []
        self.texture = texture  # a picture beside the file, for faces with picture coordinates

    def add(self, verts, cols, faces, face_uvs=None):
        """face_uvs: for each face, its corners' picture coordinates (indices from uv()), or None for untextured."""
        n = len(self.v)
        self.v += [tuple(p) for p in verts]
        self.c += [tuple(c) for c in cols]
        self.f += [tuple(np.asarray(t) + n) for t in faces]
        self.ft += list(face_uvs) if face_uvs is not None else [None] * len(faces)

    def uv(self, u, v):
        self.vt.append((u, v))
        return len(self.vt) - 1

    def write(self, name, header):
        path = os.path.join(OUT, name)
        with open(path, "w", newline="\n") as out:
            out.write(header)
            if self.texture:
                out.write(f"texture {self.texture}\n")
            for p, c in zip(self.v, np.clip(self.c, 0, 1)):
                out.write(f"v {p[0]:.3f} {p[1]:.3f} {p[2]:.3f} {c[0]:.3f} {c[1]:.3f} {c[2]:.3f}\n")
            for u, v in self.vt:
                out.write(f"vt {u:.4f} {v:.4f}\n")
            for (a, b, c), t in zip(self.f, self.ft):
                if t is None:
                    out.write(f"f {a + 1} {b + 1} {c + 1}\n")
                else:
                    out.write(f"f {a + 1}/{t[0] + 1} {b + 1}/{t[1] + 1} {c + 1}/{t[2] + 1}\n")
        top = max(p[1] for p in self.v)
        print(f"{os.path.relpath(path, ROOT)}: {len(self.f)} triangles, {top:.1f} tall")

    def sectors(self, count, a0, a1):
        """The mesh cut into `count` meshes by angle round the origin (degrees from +z towards +x, a0 to a1), each
        triangle going by its middle: a ring this wide is always partly in view, a part of it mostly isn't, and the
        game leaves out the models a view can't see."""
        v = np.array(self.v)
        parts = []
        mid = np.array([v[list(t)].mean(0) for t in self.f])
        ang = (np.degrees(np.arctan2(mid[:, 0], mid[:, 2])) - a0) % 360
        which = np.clip((ang / (a1 - a0) * count).astype(int), 0, count - 1)
        for k in range(count):
            part = Mesh(self.texture)
            vmap, tmap = {}, {}
            for i in np.flatnonzero(which == k):
                face = []
                for a in self.f[i]:
                    if a not in vmap:
                        vmap[a] = len(part.v)
                        part.v.append(self.v[a])
                        part.c.append(self.c[a])
                    face.append(vmap[a])
                uvs = self.ft[i]
                if uvs is not None:
                    for t in uvs:
                        if t not in tmap:
                            tmap[t] = part.uv(*self.vt[t])
                    uvs = tuple(tmap[t] for t in uvs)
                part.f.append(tuple(face))
                part.ft.append(uvs)
            parts.append(part)
        return parts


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


CANOPY_GREEN = np.array([0.110, 0.200, 0.160])  # the canopy forest: misty greens, lighter than the firs
CANOPY_TOP = np.array([0.135, 0.232, 0.176])
CANOPY_UNDER = np.array([0.040, 0.072, 0.066])
CANOPY_HAZE = np.array([0.200, 0.290, 0.300])  # what the back rows fade towards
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


WILLOW_GREEN = np.array([0.095, 0.150, 0.115])  # a weeping willow: lighter than the firs, as it stands nearer
WILLOW_TOP = np.array([0.115, 0.175, 0.130])
WILLOW_UNDER = np.array([0.035, 0.055, 0.048])
WILLOW_BARK = np.array([0.075, 0.066, 0.058])


def willow(name, seed, height, width):
    """A weeping willow, `height` tall and about `width` across: a short, thick, leaning trunk forking into four or five
    limbs that rise and arch out under a low dome of lumpy leaf masses, from whose edge and underside curtains of thin
    leafy strands hang down to between a tenth and a half of the height. Each strand is two crossed ribbons with a
    jagged edge (leaves), so the curtain shows from every side, gaps and all."""
    rng = np.random.default_rng(seed)
    mesh = Mesh()
    lean_dir = rng.uniform(0, 2 * np.pi)
    ld = np.array([np.cos(lean_dir), 0.0, np.sin(lean_dir)])
    fork = np.array([0.0, height * 0.32, 0.0]) + ld * height * 0.04
    # the trunk: flared at the foot, a bend half way
    mid = np.array([0.0, height * 0.15, 0.0]) + ld * height * 0.01 + rng.normal(0, 0.008 * height, 3) * [1, 0, 1]
    pts = [np.array([0.0, -BURY, 0.0]), np.array([0.0, 0.0, 0.0]), mid, fork]
    tube(mesh, pts, [height * 0.07, height * 0.075, height * 0.052, height * 0.045],
         [WILLOW_BARK * k for k in (0.6, 0.7, 0.9, 1.0)], sides=7)
    rx, ry = width * 0.42, height * 0.2  # the dome
    centre = np.array([0.0, height * 0.74, 0.0]) + ld * height * 0.03
    # the limbs: up and out to the dome's inside, each with two branches on to its rim
    limbs = int(rng.integers(4, 6))
    phase = rng.uniform(0, 2 * np.pi)
    for k in range(limbs):
        a = phase + 2 * np.pi * k / limbs + rng.uniform(-0.3, 0.3)
        out = np.array([np.cos(a), 0.0, np.sin(a)])
        end = centre + out * rx * rng.uniform(0.35, 0.55) + np.array([0.0, ry * rng.uniform(-0.1, 0.4), 0.0])
        bow = (fork + end) / 2 + out * rx * 0.08 + np.array([0.0, height * 0.03, 0.0])
        tube(mesh, [fork, bow, end], [height * 0.03, height * 0.02, height * 0.012], [WILLOW_BARK] * 3, sides=5)
        for _ in range(2):
            b = out + np.array([-out[2], 0.0, out[0]]) * rng.uniform(-0.6, 0.6)
            tip = centre + b / np.linalg.norm(b) * rx * rng.uniform(0.75, 0.95) - np.array([0.0, ry * 0.3, 0.0])
            tube(mesh, [end, (end + tip) / 2 + np.array([0.0, ry * 0.25, 0.0]), tip],
                 [height * 0.011, height * 0.007, height * 0.003], [WILLOW_BARK] * 3, sides=4)
    # the dome: lumpy, flattened leaf masses over the upper half of an ellipsoid and its rim
    sphere_v, sphere_f = icosphere(2)
    for k in range(26):
        u = rng.normal(0, 1, 3)
        u[1] = abs(u[1]) * 0.8 - 0.1
        u /= np.linalg.norm(u)
        c = centre + u * np.array([rx, ry, rx]) * rng.uniform(0.6, 0.85)
        r = rx * rng.uniform(0.2, 0.3)
        lumps = sphere_v * rng.uniform(0.68, 1.3, (len(sphere_v), 1))  # crinkled: leaves, not a smooth mound
        verts = c + lumps * np.array([r, r * 0.75, r])
        cols = []
        for p, q in zip(verts, sphere_v):
            h = np.clip((p[1] - (centre[1] - ry)) / (2 * ry), 0, 1)
            col = WILLOW_GREEN + (WILLOW_TOP - WILLOW_GREEN) * h
            cols.append((col if q[1] > -0.3 else WILLOW_UNDER) * rng.uniform(0.85, 1.15))
        mesh.add(verts, cols, sphere_f)
    # the curtains: strands from the dome's rim and underside, more of them at the rim
    for _ in range(int(220 * width / 10) + 80):
        a = rng.uniform(0, 2 * np.pi)
        out = np.array([np.cos(a), 0.0, np.sin(a)])
        side = np.array([-out[2], 0.0, out[0]])
        r0 = rx * rng.uniform(0.45, 1.0) ** 0.5 * 1.02
        y0 = centre[1] + ry * 0.35 * np.sqrt(max(0.0, 1 - (r0 / (rx * 1.15)) ** 2)) - ry * 0.25
        y1 = height * rng.uniform(0.1, 0.5) * (0.6 + 0.4 * r0 / rx)
        start = centre * [1, 0, 1] + out * r0 + np.array([0.0, y0, 0.0])
        bulge = rx * rng.uniform(0.03, 0.12)
        sway = rng.normal(0, 0.03 * height, 3) * [1, 0, 1]
        w = width * rng.uniform(0.016, 0.03)
        shade = rng.uniform(0.8, 1.2)
        segs = 9
        for across in (side, out):
            verts, cols, faces = [], [], []
            for i in range(segs + 1):
                t = i / segs
                p = start + np.array([0.0, (y1 - y0) * t, 0.0]) + out * bulge * np.sin(np.pi * min(t * 1.6, 1.0)) \
                    + sway * t * t
                half = w * (1 - 0.65 * t) * (1.0 if i % 2 else 0.55) / 2  # the jagged edge: leaves along it
                col = WILLOW_GREEN * shade * (0.55 + 0.45 * min(t * 3, 1.0)) * (1.0 - 0.25 * t)
                verts += [p - across * half, p + across * half]
                cols += [col, col]
                if i:
                    b = 2 * i
                    faces += [(b - 2, b - 1, b), (b - 1, b + 1, b)]
            verts.append(verts[-1] / 2 + verts[-2] / 2 + np.array([0.0, -w * 0.6, 0.0]))  # the pointed end
            cols.append(cols[-1])
            faces.append((2 * segs, 2 * segs + 1, 2 * segs + 2))
            mesh.add(verts, cols, faces)
    mesh.write(name, "# h001's weeping willows, made by tools/models/make_forest.py from numbers\n")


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


CANOPY_TEX = "canopy_leaves.png"  # the canopy's leaf picture, drawn by canopy_leaves()
CANOPY_CELLS = 2  # the picture holds CANOPY_CELLS x CANOPY_CELLS leaf clumps
CANOPY_BACK = 9.0  # how far behind h002's old lighter painted treeline the canopy's front row stands
CANOPY_BARK = np.array([0.080, 0.074, 0.068])


def canopy_leaves():
    """Draws the canopy's leaf picture (reimagined/canopy_leaves.png, 512 square) and returns its leaves' mean colour
    (0..1). Its 2 x 2 cells each hold one clump of leaves as it shows from afar: a dense, wider-than-tall core with 8 to
    12 sprays reaching out from it (twigs with leaves in pairs along them and one at the tip, the ones hanging down
    shorter), so the outline is ragged, with sky between the sprays. The leaves are big for the clump (a tenth of it),
    so the raggedness lasts into the small mipmaps the canopy is drawn with. Lit from above: light on top, down to 40%
    underneath, the core darker, darker leaves drawn under lighter ones. The clear ground round them (alpha 0) carries
    the leaves' own colour, blurred outwards, so the mipmaps don't darken the edges. Drawn at twice the size and scaled
    down (premultiplied)."""
    rng = np.random.default_rng(901)
    size = 1024
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    draw = ImageDraw.Draw(img)
    cell = size // CANOPY_CELLS
    prof = np.sin(np.linspace(0, np.pi, 9)) ** 0.8  # a leaf's width along its length

    def unit(a):
        return np.array([np.cos(a), np.sin(a)])

    for cy in range(CANOPY_CELLS):
        for cx in range(CANOPY_CELLS):
            o = np.array([cx, cy]) * cell
            c0 = np.array([0.5, 0.55]) + rng.normal(0, 0.03, 2)
            leaves = []  # (shade, base point, angle, length), in the cell's units (y down)

            def shade(p, k=1.0):
                return k * (1.0 - 0.6 * np.clip((p[1] - 0.22) / 0.62, 0, 1)) * rng.uniform(0.85, 1.12)

            for _ in range(150):  # the core
                p = c0 + rng.normal(0, 1, 2) * np.array([0.12, 0.08])
                leaves.append((shade(p, 0.8), p, rng.uniform(0, 2 * np.pi), rng.uniform(0.07, 0.1)))
            n = int(rng.integers(8, 13))
            for k in range(n):  # the sprays
                t = 2 * np.pi * (k + rng.uniform(-0.3, 0.3)) / n
                d = unit(t)
                length = rng.uniform(0.22, 0.38) * (0.6 if d[1] > 0.3 else 1.0)
                bend = rng.normal(0, 0.25)
                steps = int(rng.integers(3, 6))
                for i in range(1, steps + 1):
                    u = i / steps
                    q = c0 + d * 0.05 + unit(t + bend * u) * length * u
                    q = np.clip(q, 0.1, 0.9)
                    for side in (-1, 1):
                        if rng.uniform() < 0.85:
                            leaves.append((shade(q), q, t + bend * u + side * rng.uniform(0.5, 1.1),
                                           rng.uniform(0.08, 0.12)))
                leaves.append((shade(q), q, t + bend, rng.uniform(0.09, 0.13)))  # the tip
            for sh, base, a, ln in sorted(leaves, key=lambda v: v[0]):
                ln = min(ln, 0.98 - max(base.max(), 1 - base.min()))  # inside the cell
                length, width = ln * cell, ln * cell * rng.uniform(0.4, 0.55)
                ax, sd = unit(a), unit(a + np.pi / 2)
                t = np.linspace(0.0, 1.0, len(prof))[:, None]
                half = (prof * width / 2)[:, None]
                c = o + base * cell
                pts = np.concatenate([c + t * length * ax + half * sd, (c + t * length * ax - half * sd)[::-1]])
                col = np.array([0.62, 0.86, 0.60]) * sh * np.array([rng.uniform(0.88, 1.12), 1.0,
                                                                     rng.uniform(0.88, 1.12)])
                draw.polygon([tuple(q) for q in pts], fill=tuple(int(v) for v in np.clip(col, 0, 1) * 255) + (255,))
    img = img.convert("RGBa").resize((512, 512), Image.LANCZOS).convert("RGBA")
    px = np.asarray(img, float) / 255
    alpha = px[..., 3:]
    # the clear ground: the leaves' colour blurred outwards
    def blur(a):
        im = Image.fromarray((np.clip(a, 0, 1) * 255).astype(np.uint8))
        return np.asarray(im.filter(ImageFilter.GaussianBlur(10)), float) / 255
    pre = np.stack([blur(px[..., i] * alpha[..., 0]) for i in range(3)], -1)
    wa = blur(alpha[..., 0])[..., None]
    mean = (px[..., :3] * (alpha > 0.5)).reshape(-1, 3).sum(0) / max((alpha > 0.5).sum(), 1)
    ground = np.where(wa > 1e-3, pre / np.maximum(wa, 1e-3), mean)
    px[..., :3] = np.where(alpha > 0.02, px[..., :3], ground)
    Image.fromarray((np.clip(px, 0, 1) * 255 + 0.5).astype(np.uint8), "RGBA").save(os.path.join(OUT, CANOPY_TEX),
                                                                                    optimize=True)
    print(f"reimagined/{CANOPY_TEX}: mean leaf colour {mean.round(3)}")
    return mean


def canopy(name, seed, radius, a0, a1, low, high, rows=3, row_gap=3.5, parts=8):
    """Written as `parts` files, name_1.obj and on, each a part of the ring (Mesh.sectors); a level stands them all at
    its middle. A broadleaf forest seen from afar: `rows` rows of trees round the level's middle, the front row at `radius` (a
    function of the angle in degrees), each further row `row_gap` out, from a0 to a1 degrees (from +z towards +x).
    Crown tops between `low` and `high` (world heights: the model stands at the origin), each row a little higher and
    hazier than the one in front, sinking at both ends.

    Each tree has a trunk that forks into limbs, one to each lobe of its crown. A crown (round oaks, taller ones, a
    few wide spreading ones) is 7 to 12 overlapping, flattened lobes spread over its outline, so it is a broken mass
    rather than a ball, each lobe covered in leaf clumps: cards carrying a clump from the leaf picture, turned mostly
    towards the level's middle (where they are seen from), a little up and out from their lobe and at random, their
    corners shaded darker low down and deep in the crown, with an inner layer of darker clumps.
    Gaps between the clumps show the limbs and the trees behind; a dark wall behind the last row closes the rest.
    Now and then a bare forked branch sticks up out of a crown."""
    rng = np.random.default_rng(seed)
    mesh = Mesh(CANOPY_TEX)
    mean = canopy_leaves()
    step = 1 / CANOPY_CELLS
    cells = [[mesh.uv((i + a) * step, (j + b) * step) for a, b in ((0, 0), (1, 0), (1, 1), (0, 1))]
             for i in range(CANOPY_CELLS) for j in range(CANOPY_CELLS)]
    up = np.array([0.0, 1.0, 0.0])

    def hazed(col, haze):
        return col * (1 - haze) + CANOPY_HAZE * haze

    def tree(foot, d, top, rx, sv, tint, haze):
        """One tree: foot (x, 0, z) on the row, d the way out from the middle, crown top at `top`, crown half-width
        rx, its height over width sv."""
        ry = rx * sv
        inward = -d
        centre = foot + up * (top - ry)
        bottom = top - 2 * ry
        scale = np.array([1.0, 0.7 if sv < 1 else 0.95, 1.0])  # the lobes: flattened, so the crown isn't a ball
        lobes = [(centre + rng.normal(0, 0.1, 3), 0.5 * rx)]
        for _ in range(int(rng.integers(6, 12))):
            u = rng.normal(0, 1, 3)
            u[1] = u[1] * 0.5 + 0.15
            u /= np.linalg.norm(u)
            r = rng.uniform(0.3, 0.45) * rx
            c = centre + u * np.array([rx, ry, rx]) * rng.uniform(0.35, 0.75)
            c[1] = np.clip(c[1], bottom + 0.8 * r * scale[1], top - r * scale[1])
            lobes.append((c, r))
        # trunk and limbs
        fork = centre + np.array([0, -0.55 * ry, 0]) + rng.normal(0, 0.15, 3) * np.array([1, 0, 1])
        rt = 0.2 + 0.03 * rx
        trunk = [foot + up * -BURY, foot + up * (bottom - 2), (foot + up * (bottom - 2) + fork) / 2 +
                 rng.normal(0, 0.12, 3) * np.array([1, 0, 1]), fork]
        bark = hazed(CANOPY_BARK * tint, haze)
        tube(mesh, trunk, [rt * 1.15, rt, rt * 0.85, rt * 0.7], [bark * 0.7, bark * 0.8, bark, bark], sides=5)
        for c, r in lobes:
            end = fork + (c - fork) * 0.85
            mid = (fork + end) / 2 + rng.normal(0, 0.25, 3) + up * 0.3
            start = fork + up * rng.uniform(-0.3, 0.5)
            tube(mesh, [start, mid, end], [rt * 0.55, rt * 0.35, rt * 0.15], [bark] * 3, sides=4)
        # the crown
        for i, (c, r) in enumerate(lobes):
            count = int(np.clip(3.0 * r * r * (0.6 + 0.4 * sv), 10, 90))
            for j in range(int(count * 1.4)):
                inner = j >= count  # the last ones fill the crown's inside, so it doesn't show through
                u = rng.normal(0, 1, 3)
                if u[1] < 0 and rng.uniform() < 0.45:
                    u[1] = -u[1]
                u /= np.linalg.norm(u)
                p = c + u * r * scale * (rng.uniform(0.35, 0.65) if inner else rng.uniform(0.75, 1.12))
                if any(np.linalg.norm((p - oc) / (orr * scale)) < 0.74 for k, (oc, orr) in enumerate(lobes) if k != i):
                    continue  # deep inside another lobe: never seen
                s = r * rng.uniform(1.15, 1.6)
                n = inward + 0.35 * u + 0.3 * up + rng.normal(0, 0.35, 3)
                n /= np.linalg.norm(n)
                tu = up - n * np.dot(up, n)
                tu /= np.linalg.norm(tu)
                ts = np.cross(n, tu)
                a = rng.normal(0, 0.35)
                tu, ts = np.cos(a) * tu + np.sin(a) * ts, np.cos(a) * ts - np.sin(a) * tu
                h = np.clip((p[1] - bottom) / (2 * ry), 0, 1)
                depth = np.clip(np.linalg.norm((p - centre) / (np.array([rx, ry, rx]))), 0, 1.1)
                col = (CANOPY_GREEN + (CANOPY_TOP - CANOPY_GREEN) * h ** 1.1) * (0.5 + 0.5 * depth)
                col = col * tint * rng.uniform(0.85, 1.15)
                hw, hh = ts * s / 2, tu * s / 2
                verts = [p - hw + hh, p + hw + hh, p + hw - hh, p - hw - hh]
                cols = [hazed(col * k, haze) / mean for k in (1.12, 1.12, 0.62, 0.62)]
                uvs = cells[int(rng.integers(len(cells)))]
                mesh.add(verts, cols, [(0, 1, 2), (0, 2, 3)], [(uvs[0], uvs[1], uvs[2]), (uvs[0], uvs[2], uvs[3])])
        return centre, ry

    def ends(a):
        e = min(a - a0, a1 - a)
        return float(np.clip(e / 12, 0, 1)) ** 0.5

    trees = 0
    for row in range(rows):
        haze = 0.2 * row
        a = a0
        while a < a1:
            r0 = radius(a) + row * row_gap + rng.uniform(-1.0, 1.0)
            kind = rng.uniform()
            if kind < 0.55:  # a round oak
                rx, sv = rng.uniform(3.6, 5.4), rng.uniform(0.6, 0.78)
            elif kind < 0.85:  # a taller oval
                rx, sv = rng.uniform(2.6, 3.4), rng.uniform(1.0, 1.25)
            else:  # wide and spreading
                rx, sv = rng.uniform(4.8, 6.2), rng.uniform(0.5, 0.6)
            rx *= 1 + 0.1 * row
            top = rng.uniform(low, high) + 2.5 * row
            e = ends(a)
            top = -6 + (top + 6) * e
            d = np.array([np.sin(np.radians(a)), 0.0, np.cos(np.radians(a))])
            if top > 1.5:
                rx *= max(e, 0.35)
                rx = min(rx, (top + 2) / (2.2 * sv))  # the crown stays off the ground
                tint = rng.uniform(0.85, 1.12) * np.array([1 + rng.normal(0, 0.05), 1.0, 1 + rng.normal(0, 0.05)])
                centre, ry = tree(d * r0, d, top, rx, sv, tint, haze)
                trees += 1
                if rng.uniform() < 0.09 and e > 0.9:  # a bare branch above the crown
                    base = centre + np.array([0, 0.55 * ry, 0])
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
            # the next tree: about a crown's width along the row, the crowns overlapping a little
            a += np.degrees(rx * rng.uniform(1.1, 1.5) / max(r0, 1.0))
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
    print(f"{name}: {trees} trees, {len(mesh.f)} triangles in {parts} files")
    stem, ext = os.path.splitext(name)
    for k, part in enumerate(mesh.sectors(parts, a0, a1)):
        part.write(f"{stem}_{k + 1}{ext}", f"# h002's canopy forest, part {k + 1} of {parts}: made by "
                                           "tools/models/make_forest.py from numbers\n")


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


MORE_FIRS_BEGIN = "# --- more firs (tools/models/make_forest.py; rewritten by it) ---"
MORE_FIRS_END = "# --- end of more firs ---"


def more_firs(level, seed, band, a0, a1, spacing=3.1, behind=7.0, depth=13.0):
    """Thickens a level's fir forest: more trees between the ones its light file already stands (its forest_fir and
    forest_snag lines outside this block), from `depth` in front of the band (`band`: its distance from the middle,
    a function of the angle in degrees) to `behind` behind it, from a0 to a1 degrees. Poisson-disc spots `spacing`
    apart (from each other and the trees there), thinning out at both ends, never nearer the middle than the trees
    already there at that angle, and kept 4.5 from the level's own trees (its cypress and shrub lines). In front of
    the band a tree stands as low as the lowest of its three nearest neighbours there (on the grass, or at -3 past its
    edge) and about their size; behind the band, at -3, 14 to 19 tall. Mostly firs, a few dead trees. Rewrites the
    block between MORE_FIRS_BEGIN and MORE_FIRS_END at the end of reimagined/<level>.txt."""
    rng = np.random.default_rng(seed)
    path = os.path.join(OUT, f"{level}.txt")
    lines = open(path, encoding="utf-8").read().split("\n")
    if MORE_FIRS_BEGIN in lines:
        i, j = lines.index(MORE_FIRS_BEGIN), lines.index(MORE_FIRS_END)
        lines = lines[:i] + lines[j + 1:]
        while lines and lines[-1] == "" and len(lines) > 1 and lines[-2] == "":
            lines.pop()
    trees, others = [], []
    for line in lines:
        w = line.split()
        if len(w) >= 7 and w[0] == "model" and w[1].startswith(("forest_fir", "forest_snag")):
            trees.append([float(v) for v in w[2:7]])
        elif len(w) >= 5 and w[0] == "model" and w[1].startswith(("cypress", "shrub")):
            others.append([float(w[2]), float(w[4])])
    trees, others = np.array(trees), np.array(others)
    ang = np.degrees(np.arctan2(trees[:, 0], trees[:, 2])) % 360
    rad = np.hypot(trees[:, 0], trees[:, 2])
    heights = {"forest_fir_a": 34, "forest_fir_b": 28, "forest_fir_c": 32, "forest_fir_d": 22,
               "forest_snag_a": 34, "forest_snag_b": 28, "forest_snag_c": 26}
    placed = [tuple(t[[0, 2]]) for t in trees]
    out = []
    for _ in range(40000):
        a = rng.uniform(a0, a1)
        if rng.uniform() > np.clip(min(a - a0, a1 - a) / 15, 0, 1):
            continue  # thinning out at the ends
        near = np.abs((ang - a + 180) % 360 - 180) < 5 if a < 360 else np.abs((ang - (a - 360) + 180) % 360 - 180) < 5
        inner = max(band(a) - depth, rad[near].min() - 0.5 if near.any() else 0)
        r = rng.uniform(inner, band(a) + behind)
        x, z = np.sin(np.radians(a)) * r, np.cos(np.radians(a)) * r
        if min((x - px) ** 2 + (z - pz) ** 2 for px, pz in placed) < spacing ** 2:
            continue
        if len(others) and ((others - [x, z]) ** 2).sum(1).min() < 4.5 ** 2:
            continue
        kind = "forest_snag_" + "abc"[int(rng.integers(3))] if rng.uniform() < 0.1 else \
            "forest_fir_" + "abcd"[int(rng.integers(4))]
        if r > band(a):
            y, scale = -3.0, rng.uniform(17, 22) / heights[kind]
        else:
            k = np.argsort((trees[:, 0] - x) ** 2 + (trees[:, 2] - z) ** 2)[:3]
            y = trees[k, 1].min()
            scale = np.clip(trees[k, 4].mean() * rng.uniform(0.85, 1.15) * 30 / heights[kind], 0.2, 0.85)
        placed.append((x, z))
        out.append(f"model {kind}.obj {x:.1f} {y:.1f} {z:.1f} {int(rng.integers(360))} {scale:.2f} "
                   f"{rng.uniform(0.08, 0.3):.2f} {rng.uniform(5, 8):.1f}")
    while lines and lines[-1] == "":
        lines.pop()
    lines += ["", MORE_FIRS_BEGIN,
              f"# {len(out)} more firs and dead trees among the forest's, {spacing} apart, from {depth:g} in front of the "
              f"treeline band to {behind:g} behind it; every second one only from medium quality up",
              *out[::2], "quality medium+", *out[1::2], "quality all", MORE_FIRS_END, ""]
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))
    print(f"reimagined/{level}.txt: {len(out)} more firs")


if __name__ == "__main__":
    fir("forest_fir_a.obj", 501, height=34, widest=5.5, tiers=15)
    fir("forest_fir_b.obj", 502, height=28, widest=7.0, tiers=13, lean=0.04)
    fir("forest_fir_c.obj", 503, height=32, widest=6.0, tiers=14, lean=0.06, crook=0.05, thin_side=0.45)
    fir("forest_fir_d.obj", 504, height=22, widest=6.0, tiers=11, crook=0.03, thin_side=0.25)
    snag("forest_snag_a.obj", 601, height=34, spread=0.8, depth=4)
    snag("forest_snag_b.obj", 602, height=28, spread=1.1)
    snag("forest_snag_c.obj", 603, height=26, spread=1.0, depth=3, broken=True)
    willow("willow.obj", 651, height=10, width=10)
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
    canopy("forest_canopy_h002.obj", 801, radius=lambda a: np.interp(a, *zip(*ring)) + CANOPY_BACK,
           a0=95.8, a1=361.0, low=15, high=22)
    more_firs("h002", 901, band=lambda a: np.interp(a, *zip(*band)), a0=94.6, a1=366.1)
