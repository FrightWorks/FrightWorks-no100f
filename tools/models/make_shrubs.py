"""Builds new shrubs for h001 from numbers and two painted leaf pictures: no original model, texture or picture of the
game's is read.

A shrub is a dark core with many small leaf clumps on and just under its surface. Each clump is a low icosphere whose
corners are pushed in and out at random, so it reads as a crinkly bunch of leaves. Every clump carries a leaf picture
(projected along the way it faces, at a random offset), and its vertex colours shade it: darker low down and on the
sides of a clump that face into the bush (a cheap ambient occlusion), lighter at the top, a little different from
clump to clump. The vertex colours are scaled by the picture's mean colour, so the picture adds detail but the overall
colour stays the palette's (dark greyish greens, close to the level's hedges at night). The rose bush is a lower,
wider shrub with a rose-leaf picture and rose blooms (small red clumps with a darker heart, untextured) dotted over its
upper half.

The pictures are the generated, seamlessly tiling hedge_leaves.png and rose_bush.png from the texture pack repository
(no100f-texture-pack, texture-pilot/sources/generated; their prompts are beside them there), resized to 512 and saved
as reimagined/shrub_leaves.png and reimagined/rosebush_leaves.png. Without that repository the copies already in
reimagined/ are used.

Run with any Python 3 that has numpy and Pillow:
    python tools/models/make_shrubs.py [generated_sources_dir]
Writes reimagined/shrub.obj, rosebush.obj and the cypresses, and each one's lighter model (game axes: y up, facing +z, the foot at the origin;
"v x y z r g b", "vt u v", "texture PNG" and "f a/a b/b c/c"), which h001.txt's and h002.txt's "model" lines stand
in the levels.
The build is deterministic (seeded): the same script and pictures give the same files.

Every model also comes as a lighter one (shrub_lite.obj, cypress_lite.obj, ...), which the game stands in its place
below Reimagined's high quality: the same clumps in the same places, colours and sizes, each a 20-sided ball in place
of the 80-sided one, on a coarser core, without the clump faces that are wholly inside the core. About a quarter of
the triangles.

Sizes are in game units (Scooby is about 1.3 tall): the shrub is about 1.45 across and 1.07 high, the rose bush about
1.1 across and 0.67 high. Bigger or smaller ones come from the model line's SCALE (the leaves scale with it).
"""
import os, sys
import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "reimagined")
SOURCES = sys.argv[1] if len(sys.argv) > 1 else os.environ.get(
    "SHRUB_SOURCES", r"E:/02_Projects/Recomps/no100f-texture-pack/texture-pilot/sources/generated")
TEX_SIZE = 512
LEAF_TILE = 0.9  # world units (at scale 1) one repeat of a leaf picture covers


def picture(source_name, out_name):
    """The model's picture (resized from the source when it is there) and its mean colour (0..1)."""
    out = os.path.join(OUT, out_name)
    src = os.path.join(SOURCES, source_name)
    if os.path.exists(src):
        Image.open(src).convert("RGB").resize((TEX_SIZE, TEX_SIZE), Image.LANCZOS).save(out, optimize=True)
    elif not os.path.exists(out):
        sys.exit(f"neither {src} nor {out} is there")
    mean = np.asarray(Image.open(out).convert("RGB"), float).reshape(-1, 3).mean(0) / 255
    print(f"{os.path.relpath(out, ROOT)}: mean colour {mean.round(3)}")
    return out_name, mean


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
        self.parts = []  # (verts, cols, faces with global indices, uvs or None)
        self.n = 0

    def add(self, verts, cols, faces, uvs=None):
        self.parts.append((verts, cols, faces + self.n, uvs))
        self.n += len(verts)

    def write(self, path, header, texture):
        with open(path, "w", newline="\n") as out:
            out.write(header)
            out.write(f"texture {texture}\n")
            for verts, cols, _, _ in self.parts:
                # above 1 is fine: the picture multiplies them down before the colour is stored
                for p, col in zip(verts, np.clip(cols, 0, 2)):
                    out.write(f"v {p[0]:.4f} {p[1]:.4f} {p[2]:.4f} {col[0]:.3f} {col[1]:.3f} {col[2]:.3f}\n")
            for verts, _, _, uvs in self.parts:  # one per vertex, so a face's corners share their indices
                for uv in (uvs if uvs is not None else np.zeros((len(verts), 2))):
                    out.write(f"vt {uv[0]:.4f} {uv[1]:.4f}\n")
            tris = 0
            for _, _, faces, uvs in self.parts:
                for a, b, c in faces + 1:
                    out.write(f"f {a}/{a} {b}/{b} {c}/{c}\n" if uvs is not None else f"f {a} {b} {c}\n")
                tris += len(faces)
        print(f"{os.path.relpath(path, ROOT)}: {tris} triangles")


def frame(d):
    """Two unit vectors perpendicular to d and to each other."""
    a = np.array([0.0, 1.0, 0.0]) if abs(d[1]) < 0.9 else np.array([1.0, 0.0, 0.0])
    t1 = np.cross(d, a)
    t1 /= np.linalg.norm(t1)
    return t1, np.cross(d, t1)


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


def lite_name(name):
    """A model's lighter file: shrub.obj -> shrub_lite.obj (the game looks for this name)."""
    stem, ext = os.path.splitext(name)
    return stem + "_lite" + ext


def leafy_shrub(mesh, rng, radii, centre_y, clumps, clump_r, greens, gap, mean, lite=False):
    """A shrub: a dark core ellipsoid plus `clumps` leaf clumps over it. Returns the clump centres (bush space).
    Colours are the palette's divided by the picture's mean colour (the picture multiplies them back).
    lite: the lighter model (see the top of the file). It draws the same random numbers, so its clumps match."""
    radii = np.asarray(radii, float)
    centre = np.array([0.0, centre_y, 0.0])
    top = centre_y + radii[1]
    # the core: fills the gaps between clumps with shadowed leaves; its picture projected from above and the side
    # (an icosphere's vertices start with the coarser one's, so the lite models take the first of each random draw)
    cv, cf = icosphere(1 if lite else 2)
    core = cv * radii * 0.86
    core += cv * radii * 0.04 * rng.uniform(-1, 1, (162, 1))[:len(cv)]
    shade = 0.45 + 0.25 * np.clip((core[:, 1] + radii[1]) / (2 * radii[1]), 0, 1)
    core_uv = np.stack([core[:, 0] + 0.5 * core[:, 1], core[:, 2] + 0.5 * core[:, 1]], 1) / LEAF_TILE
    mesh.add(core + centre, np.outer(shade, greens[0] / mean), cf, core_uv)
    # the clumps
    lv, lf = icosphere(0 if lite else 1)
    pts = surface_points(rng, clumps, radii * 0.93, gap)
    for p in pts:
        r = clump_r * rng.uniform(0.75, 1.25)
        jitter = rng.uniform(0.72, 1.18, (42, 1))[:len(lv)]
        verts = lv * r * jitter
        world = verts + p + centre
        out = p / np.linalg.norm(p)
        n = lv
        # ambient occlusion: the side of the clump facing into the bush and the low ones are darker
        facing = np.clip(0.5 + 0.5 * (n @ out), 0, 1)
        height = np.clip((world[:, 1] - (centre_y - radii[1])) / (top - (centre_y - radii[1])), 0, 1)
        ao = 0.38 + 0.42 * facing + 0.28 * height
        base = greens[rng.integers(1, len(greens))] * rng.uniform(0.85, 1.12) / mean
        tip = np.clip(n[:, 1], 0, 1)[:, None] * 0.12  # sunlit tops of the leaves a touch lighter
        cols = np.outer(ao, base) + tip * base
        t1, t2 = frame(out)
        uv = np.stack([verts @ t1, verts @ t2], 1) / LEAF_TILE + rng.uniform(0, 1, 2)
        faces = lf
        if lite:  # without the faces wholly inside the core (0.8: inside its pushed-in corners too)
            inside = np.linalg.norm((verts + p) / (radii * 0.80), axis=1) < 1
            faces = lf[~inside[lf].all(1)]
        mesh.add(world, cols, faces, uv)
    return pts + centre


# Dark, greyish greens, close to the level's hedges under the night light (brighter, purer greens stood out).
GREENS = np.array([
    (0.07, 0.11, 0.08),  # the core's
    (0.14, 0.23, 0.15),
    (0.12, 0.20, 0.13),
    (0.16, 0.25, 0.16),
    (0.13, 0.22, 0.16),
    (0.15, 0.21, 0.13),
])
ROSE_GREENS = np.array([
    (0.06, 0.10, 0.07),
    (0.12, 0.19, 0.12),
    (0.10, 0.17, 0.11),
    (0.14, 0.21, 0.13),
])
ROSE_REDS = np.array([(0.46, 0.06, 0.08), (0.52, 0.08, 0.10), (0.40, 0.04, 0.08), (0.55, 0.12, 0.14)])


def shrub(lite=False):
    tex, mean = picture("hedge_leaves.png", "shrub_leaves.png")
    rng = np.random.default_rng(1601)
    mesh = Mesh()
    leafy_shrub(mesh, rng, (0.60, 0.50, 0.60), 0.48, 150, 0.15, GREENS, 0.085, mean, lite)
    mesh.write(os.path.join(OUT, lite_name("shrub.obj") if lite else "shrub.obj"),
               "# h001's round shrub: made by tools/models/make_shrubs.py from numbers and a painted leaf picture\n", tex)


def rosebush(lite=False):
    tex, mean = picture("rose_bush.png", "rosebush_leaves.png")
    rng = np.random.default_rng(2608)
    mesh = Mesh()
    radii = np.array([0.46, 0.30, 0.46])
    centres = leafy_shrub(mesh, rng, radii, 0.28, 90, 0.11, ROSE_GREENS, 0.07, mean, lite)
    # blooms: on the clumps of the upper half, each a red clump with a darker heart pushed into it (untextured)
    bv, bf = icosphere(0 if lite else 1)
    upper = [p for p in centres if p[1] > 0.28 + 0.05]
    order = rng.permutation(len(upper))
    for i in order[:18]:
        p = upper[i]
        out = (p - np.array([0, 0.28, 0])) / np.linalg.norm(p - np.array([0, 0.28, 0]))
        at = p + out * 0.07
        r = rng.uniform(0.055, 0.075)
        verts = bv * r * rng.uniform(0.85, 1.12, (42, 1))[:len(bv)]
        verts[:, 1] *= 0.8
        red = ROSE_REDS[rng.integers(len(ROSE_REDS))]
        shade = 0.55 + 0.45 * np.clip(0.5 + 0.5 * (bv @ out), 0, 1)
        mesh.add(verts + at, np.outer(shade, red), bf)
        heart = bv * r * 0.45 + at + out * r * 0.62
        mesh.add(heart, np.tile(red * 0.45, (len(bv), 1)), bf)
    mesh.write(os.path.join(OUT, lite_name("rosebush.obj") if lite else "rosebush.obj"),
               "# h001's rose bush: made by tools/models/make_shrubs.py from numbers and a painted leaf picture\n", tex)


CYPRESS_GREENS = np.array([
    (0.05, 0.09, 0.08),  # the core's
    (0.10, 0.18, 0.15),
    (0.09, 0.16, 0.13),
    (0.12, 0.20, 0.16),
    (0.10, 0.17, 0.15),
])
# The game's cypress, at scale 1: 11.43 tall, its foliage from 1.31 up, widest (1.25) at 4.81. Its outline as
# (height, radius) pairs, the radius as a share of the widest.
CYPRESS_H = 11.43     # the tip
CYPRESS_BASE = 1.31   # where the foliage starts (the trunk below)
CYPRESS_OUTLINE = ((1.31, 0.24), (2.0, 0.62), (2.71, 0.85), (3.8, 0.97), (4.81, 1.0), (6.5, 0.88),
                   (8.34, 0.68), (10.2, 0.36), (11.43, 0.0))
CYPRESS_R = 1.25      # set by cypress() for each width


def cypress_radius(y):
    """The foliage's radius at height y: rounded at the bottom, widest a third of the way up, a point at the top."""
    if y <= CYPRESS_BASE or y >= CYPRESS_H:
        return 0.0
    ys, rs = zip(*CYPRESS_OUTLINE)
    return CYPRESS_R * float(np.interp(y, ys, rs))


def cypress(name="cypress.obj", widest=1.25, seed=3116, clumps=210, lite=False):
    """A cypress `widest` across at the most (with its clumps), as tall as the game's. lite: the lighter model, as
    lite_name(name)."""
    global CYPRESS_R
    tex, mean = picture("hedge_leaves.png", "shrub_leaves.png")
    rng = np.random.default_rng(seed)
    grow = max(widest / 0.55 * 0.8, 1.3)  # the clumps' size against the bushes'
    CYPRESS_R = widest - 0.2 * grow       # the clumps stick out past the outline
    tile = LEAF_TILE * grow * 0.7
    mesh = Mesh()
    sides, rings = (12, 20) if lite else (20, 40)
    # the trunk: a brown post into the foliage (untextured)
    tv = []
    for y, r in ((0.0, 0.3 * widest / 1.25), (CYPRESS_BASE + 0.4, 0.22 * widest / 1.25)):
        for k in range(8):
            a = 2 * np.pi * k / 8
            tv.append((r * np.cos(a), y, r * np.sin(a)))
    tf = [(k, (k + 1) % 8, 8 + k) for k in range(8)] + [((k + 1) % 8, 9 + k if k < 7 else 8, 8 + k) for k in range(8)]
    tcol = np.tile((0.16, 0.11, 0.08), (16, 1)) * np.array([[0.7]] * 8 + [[1.0]] * 8)
    mesh.add(np.array(tv), tcol, np.array(tf))
    # the core: a lathe of the profile, a little inside it, dark
    ys = np.linspace(CYPRESS_BASE, CYPRESS_H, rings)
    cv = []
    for y in ys:
        r = cypress_radius(y) * 0.82
        for k in range(sides):
            a = 2 * np.pi * k / sides
            cv.append((r * np.cos(a), y, r * np.sin(a)))
    cv = np.array(cv)
    cf = []
    for i in range(rings - 1):
        for k in range(sides):
            a, b = i * sides + k, i * sides + (k + 1) % sides
            cf += [(a, b, a + sides), (b, b + sides, a + sides)]
    shade = 0.45 + 0.25 * (cv[:, 1] / CYPRESS_H)
    core_uv = np.stack([np.arctan2(cv[:, 2], cv[:, 0]) / (2 * np.pi) * 2 * np.pi * CYPRESS_R / tile,
                        cv[:, 1] / tile], 1)
    mesh.add(cv, np.outer(shade, CYPRESS_GREENS[0] / mean), np.array(cf), core_uv)
    # the clumps: spread over the profile by area, stretched upright, smaller towards the top
    lv, lf = icosphere(0 if lite else 1)
    pts = []
    tries = 0
    while len(pts) < clumps and tries < 200000:
        tries += 1
        y = rng.uniform(CYPRESS_BASE, CYPRESS_H)
        r = cypress_radius(y)
        if rng.uniform(0, CYPRESS_R * 1.2) > r:  # area weighting
            continue
        a = rng.uniform(0, 2 * np.pi)
        p = np.array([r * 0.9 * np.cos(a), y, r * 0.9 * np.sin(a)])
        gap = 0.11 * grow * (0.45 + r / CYPRESS_R)
        if all(np.linalg.norm(p - q) >= gap for q in pts):
            pts.append(p)
    for p in pts:
        local = cypress_radius(p[1]) / CYPRESS_R
        r = 0.16 * grow * (0.5 + 0.6 * local) * rng.uniform(0.8, 1.2)
        verts = lv * r * rng.uniform(0.72, 1.18, (42, 1))[:len(lv)]
        verts[:, 1] *= 1.5
        world = verts + p
        out = np.array([p[0], 0.25 * r, p[2]])
        out /= np.linalg.norm(out)
        facing = np.clip(0.5 + 0.5 * (lv @ out), 0, 1)
        height = np.clip(world[:, 1] / CYPRESS_H, 0, 1)
        ao = 0.40 + 0.42 * facing + 0.22 * height
        base = CYPRESS_GREENS[rng.integers(1, len(CYPRESS_GREENS))] * rng.uniform(0.88, 1.1) / mean
        tip = np.clip(lv[:, 1], 0, 1)[:, None] * 0.1
        t1, t2 = frame(out)
        uv = np.stack([verts @ t1, verts @ t2], 1) / tile + rng.uniform(0, 1, 2)
        faces = lf
        if lite:  # without the faces wholly inside the core (0.78 of the outline: inside the coarse core's flats)
            inside = np.array([np.hypot(q[0], q[2]) < 0.78 * cypress_radius(q[1]) for q in world])
            faces = lf[~inside[lf].all(1)]
        mesh.add(world, np.outer(ao, base) + tip * base, faces, uv)
    mesh.write(os.path.join(OUT, lite_name(name) if lite else name),
               "# h001's cypress: made by tools/models/make_shrubs.py from numbers and a painted leaf picture\n", tex)


if __name__ == "__main__":
    for lite in (False, True):
        shrub(lite)
        rosebush(lite)
        cypress(lite=lite)
        cypress("cypress_medium.obj", widest=0.82, seed=3118, clumps=180, lite=lite)
        cypress("cypress_slim.obj", widest=0.6, seed=3117, clumps=160, lite=lite)
        # h002's small egg-shaped trees are the cypress squashed (about 2.8 tall, 2.4 across): stood at scale 0.24
        cypress("cypress_squat.obj", widest=5.0, seed=3119, clumps=230, lite=lite)
