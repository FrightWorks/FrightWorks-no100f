"""Builds the hubs' ground cover, grass tufts, piles of fallen leaves and small stone piles, and stands them round
h002's playground and h001's manor grounds. It uses numbers only: no original model, texture or picture of the game's
is read. The ground heights come from each level's own geometry (vertex positions and material names in its HIP), as
the lamps' places did. The models are shared; each level gets its own block of `model` lines.

Models (game axes: y up, the foot at the origin; "v x y z r g b", "vt u v", "texture PNG", "f a b c" / "f a/a b/b c/c"):
- grass_clump_a ... f: four to seven tufts spread over about a metre. A tuft is 14 to 40 blades, each a curved,
  tapering strip of four segments fanning out from the root, leaning more the farther out it starts. The blades are
  geometry (untextured), darkest at the root and lighter toward the tip, a few dry, straw-coloured ones among them,
  and some clumps carry thin seed stalks. The roots start 4 cm under the foot so slopes show no gap. They sway.
  grass_clump_h001_a ... f are the same clumps recoloured for h001's teal lawn (H001_GRASS): its lawn draws
  blue-green, so the shared yellow-green blades stood out there as olive-brown.
- leaf_pile_a ... c: a low mound of leaves. A dark, untextured dome fills the middle; two or three layers of single
  leaves lie over it, each a small rectangle folded along its midrib and carrying one leaf from leaves.png, turned and
  tilted at random, in the browns, rusts and ochres of autumn, darker the deeper they lie.
- leaf_scatter_a, b: loose leaves lying flat on the ground over about three metres, thinning out from the middle.
- stone_pile_a ... c: a small heap of small stones (30 to 60, a few centimetres to about 18 across) on a low mound,
  with a few loose ones rolled off round it. Each stone is a flattened, lumpy icosphere, turned at random and sunk a
  little into what is under it, in greys from cool to warm, lighter on top and darker underneath. Untextured.
- leaves.png: a 4 x 4 atlas of leaf pictures drawn here (maple, pointed oval, oak and toothed birch shapes, four of
  each), light warm grey with a darker midrib, side veins and edge, transparent around the leaf; the vertex colours
  give each leaf its colour.

Placement (between the "# --- ground cover" markers at the end of reimagined/<level>.txt, rewritten on every run;
the settings that differ per level are in LEVELS). h002:
- Ground: the top-facing triangles of h002's lawn, grass and paths (the rink, sandbox, pipe and benches count as cover
  over them). A spot must have lawn, grass or path on top under it and
  round it, so nothing lands on the ice rink, the sandbox, the slide pipe or off the edge.
- Clear of the fence, benches and other level geometry (0.3), the lamps (0.45), the campfire (1.8) and the new tree
  models' trunks.
- The game's own flat grass-tuft cards (ogsh0002) are hidden under Reimagined (a `hide` line in the block) and a
  clump stands at each place one stood. The pebble patches on the lawn (odto2401, 16 of them, some by the lamps),
  which the relight turns into blue blobs, are hidden too, and a stone pile stands on each one. More clumps gather where grass grows long: along the fence and the path edges, round lamp posts, the rink's walls
  and the trees, with a few out on the open lawn. Leaf piles go on the fallen-leaf patches the level already paints
  (h002's g_leaves), along the inside of the fence and under the trees; loose leaves round them.
h001, the same rules on its own ground:
- Ground: the lawn (ogsh0000, oflg0002) and the stone paths (ofle0101, end_path02); the ocean, the low wall round the
  front lawn, the rink, planters, hedges and benches count as cover. The lawn runs on past the cliffs, so only ground
  within 12 of a path or 6 of a lamp counts as the grounds.
- Its old tuft cards and pebble patches are the same as h002's, hidden the same way, with clumps and stone piles in
  their places. More clumps along the paths' edges, the low wall, the picket fence by the gate, the lamps and the
  trees. Leaf piles on its painted leaf patches (g_leaves, g_leaves2: one pile for each group of them), then along the
  wall, the paths and under the trees.

Run with any Python 3 that has numpy and Pillow, from the repo with its disc files in Disc/:
    python tools/models/make_ground_cover.py [h001] [h002]      (no level named: both)
The build is deterministic (seeded).
"""
import os
import re
import struct
import sys

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "reimagined")
sys.path.insert(0, os.path.join(ROOT, "tools", "debug", "texhunt"))
import gxtex  # noqa: E402  (RenderWare chunk and HIP asset readers)

OLD_TUFTS = "tex1_64x64_eaa9190e2331f413_5"   # the game's flat grass-tuft cards (ogsh0002)
PEBBLES = "tex1_64x64_e5856a36751d84c2_5"  # odto2401: the pebble patches on the lawn (the texture pack's h001 pebbles)
BEGIN = "# --- ground cover (tools/models/make_ground_cover.py; rewritten by it) ---"
END = "# --- end of ground cover ---"


class Mesh:
    def __init__(self):
        self.v, self.c, self.t, self.f = [], [], [], []  # faces: (a, b, c, textured)

    def add(self, verts, cols, faces, uv=None):
        n = len(self.v)
        self.v += [tuple(p) for p in verts]
        self.c += [tuple(c) for c in cols]
        self.t += [tuple(q) for q in uv] if uv is not None else [None] * len(verts)
        self.f += [tuple(int(i) + n for i in tri) + (uv is not None,) for tri in faces]

    def write(self, name, header, texture=None):
        path = os.path.join(OUT, name)
        uv_index, uvs = {}, []
        for i, q in enumerate(self.t):
            if q is not None:
                uv_index[i] = len(uvs)
                uvs.append(q)
        with open(path, "w", newline="\n") as out:
            out.write(header)
            if texture:
                out.write(f"texture {texture}\n")
            for p, c in zip(self.v, np.clip(self.c, 0, 1)):
                out.write(f"v {p[0]:.4f} {p[1]:.4f} {p[2]:.4f} {c[0]:.3f} {c[1]:.3f} {c[2]:.3f}\n")
            for q in uvs:
                out.write(f"vt {q[0]:.4f} {q[1]:.4f}\n")
            for a, b, c, tex in self.f:
                if tex:
                    out.write(f"f {a + 1}/{uv_index[a] + 1} {b + 1}/{uv_index[b] + 1} {c + 1}/{uv_index[c] + 1}\n")
                else:
                    out.write(f"f {a + 1} {b + 1} {c + 1}\n")
        size = np.ptp(np.array(self.v), 0)
        print(f"{os.path.relpath(path, ROOT)}: {len(self.f)} triangles, {size[0]:.2f} x {size[2]:.2f} across, "
              f"{max(p[1] for p in self.v):.2f} tall")


# ---------------------------------------------------------------- grass

GRASS = np.array([0.10, 0.14, 0.065])    # root
TIP = np.array([0.36, 0.46, 0.20])       # tip of a green blade
DRY = np.array([0.52, 0.47, 0.27])       # tip of a dry blade
# h001's clumps: the colours above scaled per channel (green blades, dry ones) to its lawn's teal. Measured in game under
# the same light: the shared tufts drew at r/g 0.82, b/g 0.54, the lawn round them at r/g 0.47, b/g 0.94.
H001_GRASS = (np.array([0.57, 1.0, 1.74]), np.array([0.8, 1.0, 1.3]))


def blade(mesh, rng, root, height, width, azimuth, lean, curl, tip_col, root_col=GRASS, segments=4):
    """One blade: a strip from `root` rising `height`, leaning `lean` (radians from upright) toward `azimuth` and
    bending further over (`curl`) toward its tip, `width` wide at the root, a point at the tip."""
    d = np.array([np.sin(azimuth), 0.0, np.cos(azimuth)])
    side = np.array([d[2], 0.0, -d[0]])
    twist = rng.uniform(-0.6, 0.6)
    pts, cols = [], []
    p = np.array(root, float) - np.array([0, 0.04, 0])
    seg = (height + 0.04) / segments
    for i in range(segments + 1):
        s = i / segments
        a = lean + curl * s * s
        w = width * (1 - s) ** 0.8
        sd = side * np.cos(twist * s) + np.array([0, 0, 0]) + d * np.sin(twist * s) * 0.3
        col = root_col + (tip_col - root_col) * s ** 0.9
        if i == segments:
            pts.append(p)
            cols.append(col)
        else:
            pts += [p - sd * w / 2, p + sd * w / 2]
            cols += [col * 0.97, col * 1.03]
        p = p + seg * np.array([d[0] * np.sin(a), np.cos(a), d[2] * np.sin(a)])
    faces = []
    for i in range(segments - 1):
        a, b, c, e = 2 * i, 2 * i + 1, 2 * i + 2, 2 * i + 3
        faces += [(a, b, e), (a, e, c)]
    k = 2 * (segments - 1)
    faces.append((k, k + 1, k + 2))
    mesh.add(pts, cols, faces)


def tuft(mesh, rng, centre, blades, height, spread, dry=0.12, tint=(1.0, 1.0)):
    for _ in range(blades):
        r = spread * np.sqrt(rng.uniform(0, 1))
        ang = rng.uniform(0, 2 * np.pi)
        root = centre + np.array([r * np.sin(ang), 0, r * np.cos(ang)])
        out = r / max(spread, 1e-6)
        h = height * rng.uniform(0.55, 1.0) * (1.05 - 0.35 * out)
        if rng.uniform() < dry:
            tip = DRY * tint[1]
        else:
            tip = TIP * tint[0] * rng.uniform(0.85, 1.12) * np.array([1, 1, rng.uniform(0.9, 1.1)])
        blade(mesh, rng, root, h, rng.uniform(0.018, 0.032), ang + rng.uniform(-0.5, 0.5),
              0.08 + 0.45 * out + rng.uniform(0, 0.15), rng.uniform(0.2, 0.8), tip, GRASS * tint[0])


def seed_stalk(mesh, rng, centre, height, tint=(1.0, 1.0)):
    ang = rng.uniform(0, 2 * np.pi)
    d = np.array([np.sin(ang), 0, np.cos(ang)])
    lean = rng.uniform(0.05, 0.25)
    top = centre + np.array([0, height, 0]) + d * height * np.sin(lean)
    side = np.array([d[2], 0, -d[0]]) * 0.006
    base = centre - np.array([0, 0.04, 0])
    col_b, col_t = GRASS * tint[0] * 1.4, DRY * tint[1] * 0.9
    mesh.add([base - side, base + side, top - side * 0.5, top + side * 0.5], [col_b, col_b, col_t, col_t],
             [(0, 1, 3), (0, 3, 2)])
    # the head: a few thin spikelets round the top
    for k in range(5):
        a = ang + k * 1.3
        dd = np.array([np.sin(a), 0, np.cos(a)])
        p0 = top - np.array([0, 0.02 * k, 0])
        p1 = p0 + dd * 0.025 + np.array([0, 0.05, 0])
        s2 = np.array([dd[2], 0, -dd[0]]) * 0.008
        mesh.add([p0 - s2, p0 + s2, p1], [col_t] * 3, [(0, 1, 2)])


def grass_clump(name, seed, tufts, height, spread, stalks=0, dry=0.12, tint=(1.0, 1.0), level="h002"):
    rng = np.random.default_rng(seed)
    mesh = Mesh()
    centres = [np.zeros(3)]
    while len(centres) < tufts:
        r, a = spread * np.sqrt(rng.uniform(0.1, 1)), rng.uniform(0, 2 * np.pi)
        c = np.array([r * np.sin(a), 0, r * np.cos(a)])
        if min(np.linalg.norm(c - q) for q in centres) > 0.16:
            centres.append(c)
    for i, c in enumerate(centres):
        s = 1.0 if i == 0 else rng.uniform(0.55, 0.9)
        tuft(mesh, rng, c, int(rng.integers(22, 50) * s) + 10, height * s, rng.uniform(0.05, 0.11) * (0.6 + 0.4 * s), dry,
             tint)
    for _ in range(stalks):
        seed_stalk(mesh, rng, centres[int(rng.integers(len(centres)))], height * rng.uniform(1.25, 1.6), tint)
    mesh.write(name, f"# {level}'s grass: a clump of {tufts} tufts, made by tools/models/make_ground_cover.py\n")


# ---------------------------------------------------------------- leaves

CELL = 128
ATLAS = 4


def leaf_picture():
    """The 4 x 4 atlas of leaf pictures (RGBA): the leaf's tip at the top of its cell, the stem at the bottom."""
    n = CELL
    img = np.zeros((n * ATLAS, n * ATLAS, 4))
    rng = np.random.default_rng(7)
    yy, xx = np.mgrid[0:n, 0:n]
    x = (xx + 0.5) / n * 2 - 1
    y = 1 - (yy + 0.5) / n * 2       # +y up: the tip
    for cell in range(ATLAS * ATLAS):
        kind = cell % 4
        ph = rng.uniform(0, 6.3)
        if kind == 0:   # maple: five pointed lobes round a centre a little below the middle
            cx, cy = 0.0, -0.12
            r = np.hypot(x - cx, y - cy)
            t = np.arctan2(y - cy, x - cx) - np.pi / 2
            edge = 0.78 * (0.5 + 0.5 * np.abs(np.cos(2.5 * t)) ** 0.55) + 0.03 * np.sin(28 * t + ph)
            inside = r < edge
            dist = edge - r
        else:
            s = (y + 0.86) / 1.74       # 0 at the base, 1 at the tip
            sc = np.clip(s, 0, 1)
            if kind == 1:   # pointed oval
                w = 0.42 * np.sin(np.pi * sc) ** 0.75 * (1 - 0.25 * sc)
            elif kind == 2:  # oak: rounded lobes down each side
                w = 0.40 * np.sin(np.pi * sc) ** 0.6 * (1 + 0.28 * np.sin(2 * np.pi * 3.5 * sc + ph))
            else:            # toothed, rounder base (birch-like)
                w = 0.46 * np.sin(np.pi * sc ** 0.8) ** 0.7 * (1 - 0.15 * sc) + 0.025 * np.abs(np.sin(40 * sc + ph))
            inside = (np.abs(x) < w) & (s > 0) & (s < 1)
            dist = w - np.abs(x)
        stem = (np.abs(x) < 0.025) & (y < -0.55) & (y > -1)
        alpha = (inside | stem).astype(float)
        tone = 0.86 + 0.06 * np.sin(5 * x + 3 * y + ph)
        tone = tone * (1 - 0.22 * np.exp(-np.abs(x) / 0.025))                       # midrib
        veins = np.abs(((y - 0.9 * np.abs(x)) * 4.5 + ph) % 1 - 0.5) < 0.06         # side veins
        tone = tone * np.where(veins & inside, 0.88, 1.0)
        tone = tone * (0.78 + 0.22 * np.clip(dist / 0.12, 0, 1))                   # darker edge
        tone = tone * (1 + 0.06 * rng.standard_normal((n, n)))
        tone = np.where(stem & ~inside, 0.7, tone)
        rgb = np.stack([tone * 1.0, tone * 0.93, tone * 0.82], -1)
        mean = rgb[alpha > 0].mean(0)
        rgb = np.where(alpha[..., None] > 0, rgb, mean)     # fill round the leaf so mipmaps don't fringe dark
        i, j = cell % ATLAS, cell // ATLAS
        img[j * n:(j + 1) * n, i * n:(i + 1) * n, :3] = rgb
        img[j * n:(j + 1) * n, i * n:(i + 1) * n, 3] = alpha
    out = Image.fromarray((np.clip(img, 0, 1) * 255).astype(np.uint8), "RGBA")
    out.save(os.path.join(OUT, "leaves.png"))
    print("reimagined/leaves.png: 4 x 4 leaves, 512 x 512")


AUTUMN = np.array([
    (0.34, 0.20, 0.09),   # brown
    (0.44, 0.17, 0.07),   # rust
    (0.50, 0.33, 0.10),   # ochre
    (0.52, 0.43, 0.16),   # dull yellow
    (0.42, 0.34, 0.21),   # dry tan
    (0.22, 0.13, 0.07),   # dark brown
    (0.36, 0.36, 0.14),   # faded yellow-green
])
WEIGHTS = np.array([3, 2, 2, 1, 2, 2, 0.6])
WEIGHTS = WEIGHTS / WEIGHTS.sum()


def leaf(mesh, rng, centre, normal, size, shade):
    """One leaf at `centre` lying on a surface facing `normal`: a rectangle folded along its midrib, its stem end
    and tip curling up a little, carrying a random atlas cell."""
    normal = normal / np.linalg.norm(normal)
    a = np.array([1.0, 0, 0]) if abs(normal[0]) < 0.9 else np.array([0, 0, 1.0])
    u = np.cross(normal, a)
    u /= np.linalg.norm(u)
    v = np.cross(normal, u)
    ang = rng.uniform(0, 2 * np.pi)
    along = u * np.cos(ang) + v * np.sin(ang)       # stem to tip
    across = np.cross(normal, along)
    tilt = rng.uniform(-0.35, 0.35)                  # a little off the surface
    nrm = normal * np.cos(tilt) + across * np.sin(tilt)
    L, W = size, size * rng.uniform(0.75, 1.0)
    fold, curl = rng.uniform(0.05, 0.25) * W, rng.uniform(0.0, 0.15) * L
    pts = []
    for t, c_ in ((-0.5, curl), (0.5, curl * 0.6)):
        for s, f_ in ((-0.5, fold), (0.0, 0.0), (0.5, fold)):
            pts.append(centre + along * t * L + across * s * W + nrm * (f_ + c_ + 0.004))
    cell = int(rng.integers(ATLAS * ATLAS))
    ci, cj = cell % ATLAS, cell // ATLAS
    m = 0.01
    u0, u1 = (ci + m) / ATLAS, (ci + 1 - m) / ATLAS
    v0, v1 = (cj + m) / ATLAS, (cj + 1 - m) / ATLAS        # v down: v0 is the tip's row
    uv = [(u0, v1), ((u0 + u1) / 2, v1), (u1, v1), (u0, v0), ((u0 + u1) / 2, v0), (u1, v0)]
    col = AUTUMN[rng.choice(len(AUTUMN), p=WEIGHTS)] * rng.uniform(0.85, 1.1) * shade
    cols = [col * 0.92, col, col * 1.05, col * 0.95, col * 1.03, col * 1.08]
    mesh.add(pts, cols, [(0, 1, 4), (0, 4, 3), (1, 2, 5), (1, 5, 4)], uv)


def dome(mesh, radius, height, col, rings=6, segs=18):
    """A low untextured dome (its rim 3 cm under the foot)."""
    pts, cols, faces = [np.array([0, height, 0])], [col * 1.1], []
    for i in range(1, rings + 1):
        r = radius * i / rings
        y = height * (1 - (i / rings) ** 2) - 0.03 * (i == rings)
        for k in range(segs):
            a = 2 * np.pi * k / segs
            pts.append(np.array([r * np.sin(a), y, r * np.cos(a)]))
            cols.append(col * (1.1 - 0.4 * i / rings))
    for k in range(segs):
        faces.append((0, 1 + k, 1 + (k + 1) % segs))
    for i in range(1, rings):
        b0, b1 = 1 + (i - 1) * segs, 1 + i * segs
        for k in range(segs):
            k1 = (k + 1) % segs
            faces += [(b0 + k, b1 + k, b1 + k1), (b0 + k, b1 + k1, b0 + k1)]
    mesh.add(pts, cols, faces)


def leaf_pile(name, seed, radius, height, layers=3, density=1.0):
    rng = np.random.default_rng(seed)
    mesh = Mesh()
    rx, rz = radius * rng.uniform(0.9, 1.1), radius * rng.uniform(0.7, 0.9)
    dome(mesh, radius * 0.82, height * 0.85, np.array([0.15, 0.09, 0.045]))
    size = 0.11
    for layer in range(layers):
        depth = 1 - layer / max(layers - 1, 1)         # 1 = the bottom layer
        count = int(density * 6.5 * np.pi * rx * rz / (size * size) / layers)
        for _ in range(count):
            r = np.sqrt(rng.uniform(0, 1)) * 1.12
            a = rng.uniform(0, 2 * np.pi)
            x, z = rx * r * np.sin(a), rz * r * np.cos(a)
            q = min(r, 1.0)
            y = height * (1 - q * q) * (0.75 + 0.25 * (1 - depth)) + 0.01
            if r > 1:       # a few round the rim, flat on the ground
                y = 0.012
            n = np.array([2 * x / rx ** 2 * height, 1, 2 * z / rz ** 2 * height]) if r <= 1 else np.array([0, 1, 0])
            shade = (0.62 + 0.38 * (1 - depth)) * (0.85 + 0.15 * (y / height))
            leaf(mesh, rng, np.array([x, y, z]), n, size * rng.uniform(0.75, 1.3), shade)
    mesh.write(name, f"# h002's fallen leaves: a pile about {2 * radius:.1f} across, made by "
                     f"tools/models/make_ground_cover.py\n", "leaves.png")


def leaf_scatter(name, seed, radius, count):
    rng = np.random.default_rng(seed)
    mesh = Mesh()
    for _ in range(count):
        r = radius * rng.uniform(0, 1) ** 1.4
        a = rng.uniform(0, 2 * np.pi)
        p = np.array([r * np.sin(a), 0.01 + 0.004 * rng.uniform(), r * np.cos(a)])
        leaf(mesh, rng, p, np.array([rng.uniform(-0.15, 0.15), 1, rng.uniform(-0.15, 0.15)]),
             0.09 * rng.uniform(0.75, 1.3), rng.uniform(0.75, 1.0))
    mesh.write(name, f"# h002's loose leaves over about {2 * radius:.0f} units, made by "
                     f"tools/models/make_ground_cover.py\n", "leaves.png")


# ---------------------------------------------------------------- stones

def icosphere():
    t = (1 + 5 ** 0.5) / 2
    v = [(-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0), (0, -1, t), (0, 1, t), (0, -1, -t), (0, 1, -t),
         (t, 0, -1), (t, 0, 1), (-t, 0, -1), (-t, 0, 1)]
    f = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6),
         (7, 1, 8), (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10),
         (8, 6, 7), (9, 8, 1)]
    v = [np.array(p, float) / np.linalg.norm(p) for p in v]
    mid = {}

    def m(a, b):
        k = (min(a, b), max(a, b))
        if k not in mid:
            q = v[a] + v[b]
            v.append(q / np.linalg.norm(q))
            mid[k] = len(v) - 1
        return mid[k]
    f2 = []
    for a, b, c in f:
        ab, bc, ca = m(a, b), m(b, c), m(c, a)
        f2 += [(a, ab, ca), (b, bc, ab), (c, ca, bc), (ab, bc, ca)]
    return np.array(v), f2


ICO = icosphere()
STONE = np.array([
    (0.40, 0.39, 0.36), (0.34, 0.33, 0.31), (0.47, 0.45, 0.41), (0.29, 0.28, 0.27),
    (0.43, 0.39, 0.33), (0.36, 0.37, 0.38), (0.38, 0.35, 0.31),
])


def stone(mesh, rng, centre, size):
    """One stone: a lumpy, flattened icosphere about `size` across, its lower part under centre's height."""
    v, f = ICO
    lump = 1 + 0.18 * rng.uniform(-1, 1, len(v))
    scale = size / 2 * np.array([rng.uniform(0.85, 1.3), rng.uniform(0.45, 0.75), rng.uniform(0.8, 1.15)])
    a, tilt = rng.uniform(0, 2 * np.pi), rng.uniform(-0.3, 0.3)
    rot = np.array([[np.cos(a), 0, np.sin(a)], [0, 1, 0], [-np.sin(a), 0, np.cos(a)]])
    rot = rot @ np.array([[1, 0, 0], [0, np.cos(tilt), -np.sin(tilt)], [0, np.sin(tilt), np.cos(tilt)]])
    pts = (v * lump[:, None] * scale) @ rot.T + centre
    base = STONE[int(rng.integers(len(STONE)))] * rng.uniform(0.88, 1.1)
    up = (v @ rot.T)[:, 1]
    shade = (0.62 + 0.38 * (up + 1) / 2) * (1 + 0.06 * rng.standard_normal(len(v)))
    mesh.add(pts, np.outer(shade, base), f)


def stone_pile(name, seed, radius, height, count, loose):
    rng = np.random.default_rng(seed)
    mesh = Mesh()
    sizes = np.sort(rng.uniform(0.05, 0.18, count) ** 1.2 / 0.18 ** 0.2)[::-1]   # big ones first, at the bottom
    for i, sz in enumerate(sizes):
        r = radius * np.sqrt(rng.uniform(0, 1)) * (0.6 + 0.4 * i / count) ** -0.3
        r = min(r, radius)
        a = rng.uniform(0, 2 * np.pi)
        x, z = r * np.sin(a), r * np.cos(a)
        y = height * (1 - (r / radius) ** 2) * (0.55 + 0.45 * i / count) + sz * 0.12
        stone(mesh, rng, np.array([x, y, z]), sz)
    for _ in range(loose):
        r, a = radius * rng.uniform(1.05, 1.9), rng.uniform(0, 2 * np.pi)
        sz = rng.uniform(0.04, 0.11)
        stone(mesh, rng, np.array([r * np.sin(a), sz * 0.12, r * np.cos(a)]), sz)
    mesh.write(name, f"# h002's stones: a small pile of {count} with {loose} loose round it, made by "
                     f"tools/models/make_ground_cover.py\n")


# ---------------------------------------------------------------- placement

LEVELS = {
    "h002": dict(
        ground={"oflg0002", "ogsh0000", "mix_path01", "mix_path02", "end_path01", "end_path02"},
        lawn={"oflg0002", "ogsh0000"},
        cover={"icerink", "tar_sand", "pipe", "wood_4", "rink_side", "metal_dark", "ofle0101", "ople0602"},
        skip={"icerink", "tar_sand"},       # flat, low cover that isn't an obstacle
        leaves=("g_leaves",), fence=("picket_fence",), walls=("rink_side",), paths=(),
        bounds=([-32, -46], [46, 40]), grass=95, piles=20, seed=2026, trees=("cypress", "shrub", "rosebush"),
        clumps="grass_clump_",
        what="h002's lawn and paths"),
    "h001": dict(
        ground={"ogsh0000", "oflg0002", "ofle0101", "end_path02"},
        lawn={"ogsh0000", "oflg0002"},
        cover={"hub-ocean", "owah0001", "h001_rink", "ople0602", "otrh0009", "otrg0003", "otrg0001", "obbe0001",
               "rosebush", "ofl00001", "otrh0002", "owmh0001", "owae0002"},
        skip={"hub-ocean", "h001_rink"},
        leaves=("g_leaves", "g_leaves2"), fence=("picket_fence",), walls=("owah0001",),
        paths=("ofle0101", "end_path02"),
        bounds=([-60, -30], [75, 50]), grass=280, piles=30, seed=2027,
        trees=("cypress", "shrub", "rosebush", "forest_fir", "forest_snag"), clumps="grass_clump_h001_",
        what="h001's lawn and paths round the manor"),
}
LV = LEVELS["h002"]        # the level being placed (main sets it)


def level_triangles(level):
    hips = [os.path.join(dp, f) for dp, dn, fn in os.walk(os.path.join(ROOT, "Disc", "DATA", "files"))
            for f in fn if f.lower() == level + ".hip"]
    data = open(hips[0], "rb").read()
    tris, mats = [], []
    for aid, typ, aoff, asz, aname in gxtex.hip_assets(data):
        if typ != "BSP ":
            continue
        b = data[aoff:aoff + asz]
        names = []

        def walk(off, end):
            for t, o, s in gxtex.rw_chunks(b, off, end):
                if t == 0x07:
                    nm = [b[o2:o2 + s2].split(b"\0")[0].decode("latin1")
                          for t1, o1, s1 in gxtex.rw_chunks(b, o, o + s) if t1 == 0x06
                          for t2, o2, s2 in gxtex.rw_chunks(b, o1, o1 + s1) if t2 == 0x02]
                    names.append(nm[0].lower() if nm else "")
                elif t == 0x09:
                    o1, s1 = next((o1, s1) for t1, o1, s1 in gxtex.rw_chunks(b, o, o + s) if t1 == 0x01)
                    base, nt, nv = struct.unpack_from("<III", b, o1)
                    if nv == 0:
                        continue
                    V = np.frombuffer(b, "<f4", nv * 3, o1 + 44).reshape(nv, 3)
                    to = o1 + 44 + nv * ((s1 - 44 - nt * 8) // nv)
                    for i in range(nt):
                        m, *vi = struct.unpack_from("<4H", b, to + 8 * i)
                        tris.append(V[vi])
                        mats.append(names[m + base] if m + base < len(names) else "")
                elif t in (0x0B, 0x08, 0x0A):
                    walk(o, o + s)
        walk(0, len(b))
    return np.array(tris), np.array(mats)


def merge(points, r):
    """The points merged into one place per group (each within r of its group's first point), averaged."""
    groups = []
    for c in points:
        for g in groups:
            if np.hypot(c[0] - g[0][0], c[2] - g[0][2]) < r:
                g.append(c)
                break
        else:
            groups.append([c])
    return [np.mean(g, 0) for g in groups]


class Ground:
    def __init__(self, level):
        T, M = level_triangles(level)
        n = np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0])
        up = n[:, 1] / np.maximum(np.linalg.norm(n, axis=1), 1e-9)
        g = np.isin(M, list(LV["ground"] | LV["cover"])) & (np.abs(up) > 0.6)   # the rink, sandbox ... hide the lawn
        self.T, self.M = T[g], M[g]
        if level == "h002":
            lv = T[M == "g_leaves"].mean(1)        # the painted patches: two triangles each, side by side
            self.leaves = (lv[0::2] + lv[1::2]) / 2 if len(lv) >= 2 else np.zeros((0, 3))
        else:                                       # one place for each group of painted patches
            self.leaves = merge(T[np.isin(M, list(LV["leaves"]))].mean(1), 3.0)
        skip = LV["ground"] | LV["skip"] | set(LV["leaves"]) | {"", "owae0303"}
        blk = ~np.isin(M, list(skip)) & (np.abs(up) < 0.6)
        # blockers: points along the upright faces of the fence, benches, posts ... (their xz), near the ground
        bt = T[blk]
        low = bt[:, :, 1].min(1) < 1.0
        bt = bt[low]
        w = np.random.default_rng(1).uniform(0, 1, (len(bt), 6, 3))
        w /= w.sum(2, keepdims=True)
        self.block = np.einsum("tkv,tvc->tkc", w, bt).reshape(-1, 3)[:, [0, 2]]
        self.block = np.concatenate([self.block, bt.reshape(-1, 3)[:, [0, 2]]])
        self.fence = T[np.isin(M, list(LV["fence"]))].reshape(-1, 3)[:, [0, 2]]
        self.rink = T[np.isin(M, list(LV["walls"]))].reshape(-1, 3)[:, [0, 2]]   # walls grass gathers along
        self.paths = T[np.isin(M, list(LV["paths"]))].reshape(-1, 3)[:, [0, 2]]
        # the hidden pebble patches: one place per patch (its triangles' centres within 2.5 averaged)
        self.pebbles = merge(T[M == "odto2401"].mean(1), 2.5)
        # the old tuft cards: their triangles' centres, merged within 0.9 into one place each
        cc = T[M == "ogsh0002"].mean(1)
        self.cards = []
        for c in cc:
            if all(np.hypot(c[0] - q[0], c[2] - q[2]) > 0.9 for q in self.cards):
                self.cards.append(c)

    def at(self, x, z):
        """(height, material) of the ground at x, z, or (None, None)."""
        a, b, c = self.T[:, 0], self.T[:, 1], self.T[:, 2]
        v0, v1 = c[:, [0, 2]] - a[:, [0, 2]], b[:, [0, 2]] - a[:, [0, 2]]
        v2 = np.array([x, z]) - a[:, [0, 2]]
        d00, d01, d11 = (v0 * v0).sum(1), (v0 * v1).sum(1), (v1 * v1).sum(1)
        d20, d21 = (v2 * v0).sum(1), (v2 * v1).sum(1)
        den = d00 * d11 - d01 * d01
        den = np.where(np.abs(den) < 1e-12, 1e-12, den)
        u = (d11 * d20 - d01 * d21) / den
        v = (d00 * d21 - d01 * d20) / den
        hit = (u >= -1e-4) & (v >= -1e-4) & (u + v <= 1 + 1e-4)
        if not hit.any():
            return None, None
        y = a[:, 1] + u * (c[:, 1] - a[:, 1]) + v * (b[:, 1] - a[:, 1])
        i = np.where(hit)[0][np.argmax(y[hit])]
        return float(y[i]), self.M[i]


def dist(points, x, z):
    if len(points) == 0:
        return 1e9
    return float(np.sqrt(((points - np.array([x, z])) ** 2).sum(1).min()))


def level_props():
    txt = open(LV["file"]).read()
    head = txt.split(BEGIN)[0]
    lamps = [(float(m[1]), float(m[3])) for m in re.finditer(r"^lamp (\S+) (\S+) (\S+)", head, re.M)]
    fire = [(float(m[1]), float(m[3])) for m in re.finditer(r"^fire (\S+) (\S+) (\S+)", head, re.M)]
    trees = []
    for m in re.finditer(r"^model (\S+) (\S+) (\S+) (\S+) (\S+)(?: (\S+))?", head, re.M):
        if m[1].startswith(LV["trees"]):
            trees.append((float(m[2]), float(m[4]), float(m[6] or 1)))
    return np.array(lamps), np.array(fire), np.array(trees)


def place(ground):
    rng = np.random.default_rng(LV["seed"])
    lamps, fire, trees = level_props()
    tree_xz = trees[:, :2] if len(trees) else np.zeros((0, 2))

    def ok(x, z, clear=0.3, need=None):
        need = need or LV["ground"]
        y, m = ground.at(x, z)
        if y is None or m not in need:
            return None
        for dx, dz in ((0.45, 0), (-0.45, 0), (0, 0.45), (0, -0.45)):
            y2, m2 = ground.at(x + dx, z + dz)
            if y2 is None or abs(y2 - y) > 0.25:
                return None
        if dist(ground.block, x, z) < clear or dist(lamps, x, z) < 0.45 or dist(fire, x, z) < 1.8:
            return None
        for tx, tz, s in trees:
            if np.hypot(x - tx, z - tz) < 0.35 * s:
                return None
        return y

    # where the playground is: within 7 units of the fence, or inside it (lawn ringed by the fence); in h001, the
    # ground near the paths and lamps
    fence_c = ground.fence.mean(0) if len(ground.fence) else np.zeros(2)

    def near_play(x, z):
        if len(ground.paths):
            return dist(ground.paths, x, z) < 12 or dist(lamps, x, z) < 6
        return dist(ground.fence, x, z) < 7 or np.hypot(x - fence_c[0], z - fence_c[1]) < 26

    lines = []
    # stone piles on the hidden pebble patches
    stones = []
    for x, y0, z in ground.pebbles:
        y, m = ground.at(x, z)
        stones.append((x, z, y if y is not None else y0))
    for x, z, y in stones:
        lines.append(f"model stone_pile_{'abc'[int(rng.integers(3))]}.obj {x:.2f} {y:.3f} {z:.2f} "
                     f"{int(rng.integers(360))} {rng.uniform(0.9, 1.15):.2f}")
    n_stones = len(lines)

    def by_stones(x, z, d):
        return any(np.hypot(x - sx, z - sz) < d for sx, sz, _ in stones)

    # grass clumps
    picked = []
    for x, y0, z in ground.cards:          # where the old cards stood
        y, m = ground.at(x, z)
        picked.append((x, z, y if y is not None else y0))
    n_cards = len(picked)
    cand = rng.uniform(*LV["bounds"], (9000 if not len(ground.paths) else 20000, 2))
    for x, z in cand:
        if not near_play(x, z):
            continue
        df, dl = dist(ground.fence, x, z), dist(lamps, x, z)
        dr, dt = dist(ground.rink, x, z), dist(tree_xz, x, z)
        w = 0.08
        w += 1.0 * (0.3 < df < 1.3) + 0.9 * (0.45 < dl < 1.3) + 0.8 * (dr < 1.2) + 0.6 * (dt < 2.5)
        if len(ground.paths):
            w += 0.8 * (0.5 < dist(ground.paths, x, z) < 1.4)    # along the paths' edges
        if rng.uniform() > w / 2.5:
            continue
        if any(np.hypot(x - px, z - pz) < 1.3 for px, pz, _ in picked) or by_stones(x, z, 1.1):
            continue
        y = ok(x, z, need=LV["lawn"])
        if y is None:
            continue
        # at a path's edge counts as an edge too
        picked.append((x, z, y))
        if len(picked) >= n_cards + LV["grass"]:
            break
    names = "abcdef"
    extra = []  # the lines only medium quality and up have: every second grass clump that isn't in an old card's place
    for i, (x, z, y) in enumerate(picked):
        k = names[int(rng.integers(6))]
        (extra if i >= n_cards and (i - n_cards) % 2 else lines).append(
            f"model {LV['clumps']}{k}.obj {x:.2f} {y:.3f} {z:.2f} {int(rng.integers(360))} "
            f"{rng.uniform(0.8, 1.25):.2f} 0.035 {rng.uniform(2.8, 4.2):.1f}")
    n_grass = len(lines) + len(extra) - n_stones
    # leaf piles: on the level's own leaf patches, then along the inside of the fence and under the trees
    piles = []
    for x, y0, z in ground.leaves:
        y, m = ground.at(x, z)
        if y is not None:
            piles.append((x, z, y, "c"))      # the biggest pile, over the painted patch
    cand = rng.uniform(*LV["bounds"], (12000, 2))
    for x, z in cand:
        if len(piles) >= LV["piles"]:
            break
        df, dt = dist(ground.fence, x, z), dist(tree_xz, x, z)
        if len(ground.paths):                 # h001: along the low wall and the paths, under the trees
            dw, dp = dist(ground.rink, x, z), dist(ground.paths, x, z)
            if not (near_play(x, z) and (0.45 < dw < 1.2 or 0.6 < dp < 1.5 or dt < 1.8)):
                continue
        else:
            inside = np.hypot(x - fence_c[0], z - fence_c[1]) < np.hypot(*(ground.fence - fence_c).T).mean()
            if not ((0.45 < df < 1.2 and inside) or (dt < 1.8 and near_play(x, z))):
                continue
        if rng.uniform() > 0.08:
            continue
        if any(np.hypot(x - px, z - pz) < 4.0 for px, pz, _, _ in piles) or by_stones(x, z, 2.0):
            continue
        y = ok(x, z, clear=0.4)
        if y is None:
            continue
        piles.append((x, z, y, "abc"[int(rng.integers(3))]))
    for x, z, y, k in piles:
        lines.append(f"model leaf_pile_{k}.obj {x:.2f} {y:.3f} {z:.2f} {int(rng.integers(360))} "
                     f"{rng.uniform(1.05, 1.2) if k == 'c' else rng.uniform(0.85, 1.2):.2f}")
    # loose leaves round about half the piles
    for x, z, y, k in piles[::2]:
        a = rng.uniform(0, 2 * np.pi)
        sx, sz = x + 1.2 * np.sin(a), z + 1.2 * np.cos(a)
        y2 = ok(sx, sz, clear=0.2)
        if y2 is not None and not by_stones(sx, sz, 2.0):
            lines.append(f"model leaf_scatter_{'ab'[int(rng.integers(2))]}.obj {sx:.2f} {y2:.3f} {sz:.2f} "
                         f"{int(rng.integers(360))} 1.00")
    print(f"placed {n_stones} stone piles, {n_grass} grass clumps ({n_cards} where the old cards stood, "
          f"{len(extra)} only from medium quality up), {len(piles)} leaf piles, "
          f"{len(lines) + len(extra) - n_stones - n_grass - len(piles)} loose drifts")
    return lines, extra


def write_block(lines, extra):
    txt = open(LV["file"], newline="").read()
    nl = "\r\n" if "\r\n" in txt else "\n"
    block = (BEGIN + nl + "# stone piles, grass clumps (sway 0.035), leaf piles and loose leaves on " + LV["what"] + ": see the script"
             + nl + f"hide {OLD_TUFTS}   # the game's flat grass-tuft cards: a clump stands in each one's place" + nl
             + f"hide {PEBBLES}   # the pebble patches on the lawn: blue blobs under the relight" + nl
             + nl.join(lines) + nl
             + "quality medium+   # the rest of the grass clumps: not at low quality" + nl + nl.join(extra) + nl
             + "quality all" + nl + END + nl)
    if BEGIN in txt:
        pre, rest = txt.split(BEGIN, 1)
        post = rest.split(END, 1)[1].lstrip("\r\n")
        txt = pre + block + post
    else:
        txt = txt.rstrip("\r\n") + nl + nl + block
    open(LV["file"], "w", newline="").write(txt)
    print(f"{os.path.relpath(LV['file'], ROOT)}: {len(lines) + len(extra)} model lines in the ground cover block")


def main():
    for prefix, tint, level in (("grass_clump_", (1.0, 1.0), "h002"), ("grass_clump_h001_", H001_GRASS, "h001")):
        grass_clump(prefix + "a.obj", 11, 5, 0.45, 0.42, tint=tint, level=level)
        grass_clump(prefix + "b.obj", 12, 6, 0.58, 0.50, stalks=3, tint=tint, level=level)
        grass_clump(prefix + "c.obj", 13, 4, 0.38, 0.34, dry=0.25, tint=tint, level=level)
        grass_clump(prefix + "d.obj", 14, 7, 0.50, 0.60, stalks=2, tint=tint, level=level)
        grass_clump(prefix + "e.obj", 15, 4, 0.66, 0.36, stalks=4, dry=0.2, tint=tint, level=level)
        grass_clump(prefix + "f.obj", 16, 5, 0.32, 0.46, tint=tint, level=level)
    leaf_picture()
    leaf_pile("leaf_pile_a.obj", 21, 0.62, 0.26)
    leaf_pile("leaf_pile_b.obj", 22, 0.42, 0.17)
    leaf_pile("leaf_pile_c.obj", 23, 0.80, 0.30, layers=3, density=0.9)
    leaf_scatter("leaf_scatter_a.obj", 31, 1.5, 70)
    leaf_scatter("leaf_scatter_b.obj", 32, 1.1, 45)
    stone_pile("stone_pile_a.obj", 41, 0.42, 0.16, 45, 9)
    stone_pile("stone_pile_b.obj", 42, 0.32, 0.12, 30, 6)
    stone_pile("stone_pile_c.obj", 43, 0.52, 0.20, 60, 12)
    if "--models-only" in sys.argv:
        return
    global LV
    for level in [a for a in sys.argv[1:] if a in LEVELS] or sorted(LEVELS):
        LV = dict(LEVELS[level], file=os.path.join(OUT, level + ".txt"))
        write_block(*place(Ground(level)))


if __name__ == "__main__":
    main()
