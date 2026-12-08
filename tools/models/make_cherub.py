"""Builds a new cherub statue for the h001 fountain from numbers only: no original model, texture or picture is read.

The figure is a signed distance field (capsules, ellipsoids and lathed profiles joined with smooth unions), meshed with
marching tetrahedra, decimated in Blender, then given vertex colours: pale stone, a little seeded noise, darker in
crevices (ambient occlusion from ray casts) and greener low down where the fountain keeps it wet.

Run headless from anywhere (Blender 4.2 or later; tested with 5.2):
    blender -b --factory-startup --python tools/models/make_cherub.py -- [preview_dir]
Writes reimagined/cherub.obj (game axes: y up, the statue faces +z, its feet at the origin; "v x y z r g b" and
"f a b c"), which h001.txt's "model" line stands in the fountain. With preview_dir: front, three-quarter, side and back
renders there too. The build is deterministic (seeded noise): the same script gives the same file.

Sizes are in game units (Scooby is about 1.3 tall). The urn's mouth is 1.52 above the feet: where the old statue's jar
let the water out, so the fountain's own spray still comes from it.
"""
import math, os, sys, time
import numpy as np
import bpy, bmesh
from mathutils import Vector
from mathutils.bvhtree import BVHTree

T0 = time.time()
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OBJ = os.path.join(ROOT, "reimagined", "cherub.obj")
ARGS = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
PREVIEWS = ARGS[0] if ARGS else None
VOXEL = float(os.environ.get("CHERUB_VOXEL", "0.004"))
TARGET_TRIS = 30000
MOUTH_Z = 1.52


def log(msg):
    print(f"[{time.time() - T0:6.1f}s] {msg}", flush=True)

# ---- distance primitives (p: (..., 3) points; Blender axes, z up, the figure faces -y) ----


def length(v):
    return np.sqrt((v * v).sum(-1))


def smin(a, b, k):
    h = np.clip(0.5 + 0.5 * (b - a) / k, 0, 1)
    return b * (1 - h) + a * h - k * h * (1 - h)


def smax(a, b, k):
    return -smin(-a, -b, k)


def round_cone(p, a, b, ra, rb):
    """Capsule from a to b whose radius goes from ra to rb (good enough for the gentle tapers used here)."""
    a, b = np.asarray(a, float), np.asarray(b, float)
    ab = b - a
    t = np.clip(((p - a) * ab).sum(-1) / (ab @ ab), 0, 1)
    return length(p - (a + t[..., None] * ab)) - (ra + (rb - ra) * t)


def frame(long_axis, thin_axis):
    """Rows: a unit long axis, the thin axis made perpendicular to it, and their cross product."""
    u = np.asarray(long_axis, float); u /= np.linalg.norm(u)
    w = np.asarray(thin_axis, float); w = w - (w @ u) * u; w /= np.linalg.norm(w)
    return np.stack([u, w, np.cross(u, w)])


def ellipsoid(p, c, r, rot=None):
    q = p - np.asarray(c, float)
    if rot is not None:
        q = q @ rot.T
    r = np.asarray(r, float)
    k0 = length(q / r)
    k1 = length(q / (r * r))
    return k0 * (k0 - 1) / np.maximum(k1, 1e-9)


def lathe(p, centre, profile):
    """Solid of revolution round a vertical axis at centre (x, y): profile is (radius, z) points from the bottom on the
    axis round to the top on the axis. Distance to the closed polygon in the (radius, z) plane, signed."""
    rr = np.hypot(p[..., 0] - centre[0], p[..., 1] - centre[1])
    zz = p[..., 2]
    pts = np.asarray(profile, float)
    d = np.full(rr.shape, np.inf)
    inside = np.zeros(rr.shape, bool)
    for (r0, z0), (r1, z1) in zip(pts, np.roll(pts, -1, axis=0)):
        er, ez = r1 - r0, z1 - z0
        t = np.clip(((rr - r0) * er + (zz - z0) * ez) / max(er * er + ez * ez, 1e-12), 0, 1)
        d = np.minimum(d, np.hypot(rr - r0 - t * er, zz - z0 - t * ez))
        crosses = ((z0 <= zz) & (zz < z1)) | ((z1 <= zz) & (zz < z0))
        inside ^= crosses & (rr < r0 + (zz - z0) / (z1 - z0 + 1e-12) * er)
    return np.where(inside, -d, d)


# ---- the figure ----

def cherub(p):
    side = np.sign(p[..., 0])[..., None] * np.array([1, 0, 0]) + np.array([0, 1, 1])
    m = p * side                                              # mirrored: one side's arms, wings and face serve both
    HEAD = np.array([0, -0.01, 0.985])

    # legs: the right one takes the weight, the left knee is bent a little forward (x > 0 is the figure's left)
    d = 1e9                                                   # (finite: smin with inf gives nan)
    for sx, knee_fwd, heel in ((-1, 0.0, 0.0), (1, 0.035, 0.0)):
        d = smin(d, ellipsoid(p, (sx * 0.072, -0.045 - knee_fwd * 0.3, 0.038 + heel), (0.052, 0.082, 0.038)), 0.03)
        d = smin(d, round_cone(p, (sx * 0.07, -0.005, 0.07 + heel), (sx * 0.08, -0.02 - knee_fwd, 0.25),
                               0.05, 0.064), 0.035)
        d = smin(d, round_cone(p, (sx * 0.08, -0.02 - knee_fwd, 0.25), (sx * 0.085, 0.0, 0.44), 0.064, 0.105), 0.035)
    d = smin(d, ellipsoid(m, (0.065, 0.065, 0.47), (0.095, 0.085, 0.09)), 0.03)               # bottom
    # body: hips, round belly, chest
    d = smin(d, ellipsoid(p, (0, -0.01, 0.55), (0.17, 0.15, 0.15)), 0.045)
    d = smin(d, ellipsoid(p, (0, -0.06, 0.60), (0.14, 0.12, 0.13)), 0.035)
    d = smin(d, ellipsoid(p, (0, 0.0, 0.74), (0.155, 0.125, 0.13)), 0.045)
    d = smax(d, -ellipsoid(p, (0, -0.172, 0.58), (0.011, 0.008, 0.011)), 0.006)               # navel
    # neck and head
    d = smin(d, round_cone(p, (0, 0, 0.80), (0, 0, 0.88), 0.07, 0.07), 0.03)
    head = ellipsoid(p, HEAD, (0.15, 0.145, 0.155))
    # the face: carved deep enough to read under the game's soft night light (the face's front is at y = -0.155)
    head = smin(head, ellipsoid(m, (0.066, -0.102, 0.94), (0.056, 0.05, 0.048)), 0.026)       # cheeks
    head = smin(head, ellipsoid(p, (0, -0.116, 0.887), (0.04, 0.036, 0.03)), 0.024)           # chin
    head = smin(head, ellipsoid(m, (0.144, 0.0, 0.96), (0.024, 0.036, 0.042)), 0.012)         # ears
    head = smin(head, ellipsoid(m, (0.05, -0.122, 1.04), (0.05, 0.03, 0.022),
                                frame((1, 0, -0.18), (0, 1, 0))), 0.024)                      # brow, soft
    head = smax(head, -ellipsoid(m, (0.052, -0.178, 1.003), (0.034, 0.048, 0.031)), 0.01)     # eye sockets
    head = smin(head, ellipsoid(m, (0.052, -0.121, 1.0), (0.025, 0.021, 0.021)), 0.004)       # eyeballs
    head = smax(head, -length(m - np.array([0.052, -0.1445, 1.0])) + 0.0075, 0.002)           # pupils, drilled
    head = smin(head, round_cone(p, (0, -0.142, 1.025), (0, -0.163, 0.966), 0.01, 0.015), 0.014)   # nose
    head = smin(head, ellipsoid(m, (0.011, -0.155, 0.959), (0.011, 0.01, 0.009)), 0.008)      # nostril wings
    head = smax(head, -length(m - np.array([0.009, -0.167, 0.953])) + 0.0045, 0.002)          # nostrils
    head = smin(head, ellipsoid(p, (0, -0.15, 0.925), (0.022, 0.009, 0.007)), 0.012)          # upper lip
    head = smin(head, ellipsoid(p, (0, -0.145, 0.906), (0.018, 0.01, 0.008)), 0.012)          # lower lip
    head = smax(head, -ellipsoid(p, (0, -0.166, 0.916), (0.021, 0.016, 0.0035)), 0.004)       # mouth line
    head = smax(head, -length(m - np.array([0.022, -0.15, 0.917])) + 0.0055, 0.005)           # mouth corners
    # hair: curls over the top and back, not over the face (seeded, so the same every build)
    rng = np.random.default_rng(7)
    curls = np.inf
    for i in range(70):
        z = rng.uniform(-0.15, 1.0)
        a = rng.uniform(0, 2 * math.pi)
        dvec = np.array([math.sqrt(1 - z * z) * math.cos(a), math.sqrt(1 - z * z) * math.sin(a), z])
        if dvec[1] < -0.35 and dvec[2] < 0.55:
            continue                                          # leave the face and forehead clear
        c = HEAD + dvec * np.array([0.142, 0.136, 0.148])
        curls = np.minimum(curls, length(p - c) - rng.uniform(0.031, 0.043))
    head = smin(head, curls, 0.009)
    d = smin(d, head, 0.035)
    # arms raised to the urn, chubby
    d = smin(d, round_cone(m, (0.14, 0.0, 0.77), (0.25, -0.02, 0.97), 0.062, 0.05), 0.035)
    d = smin(d, round_cone(m, (0.25, -0.02, 0.97), (0.165, -0.01, 1.20), 0.05, 0.04), 0.025)
    d = smin(d, ellipsoid(m, (0.14, 0.0, 1.26), (0.035, 0.05, 0.055)), 0.02)
    # wings: a fan of long feathers each side under broad coverts, rooted on the shoulder blades, swept back and up
    root = np.array([0.07, 0.13, 0.74])
    wing = 1e9
    for theta, L in ((0, 0.30), (13, 0.36), (26, 0.40), (39, 0.41), (52, 0.38), (65, 0.33), (78, 0.27), (91, 0.20)):
        t = math.radians(theta)
        out = np.array([math.cos(t), 0.5, math.sin(t)])
        out /= np.linalg.norm(out)
        rot = frame(out, (0, 1, -0.3))
        wing = smin(wing, ellipsoid(m, root + out * (L / 2 + 0.02), (L / 2, 0.016, 0.055), rot), 0.02)
    wing = smin(wing, ellipsoid(m, root + np.array([0.12, 0.06, 0.11]), (0.16, 0.035, 0.12),
                                frame((1, 0.45, 0.55), (0, 1, -0.3))), 0.03)
    d = smin(d, wing, 0.03)
    # the urn on the head, hollow at the mouth
    urn = lathe(p, (0, 0), [(0, 1.12), (0.055, 1.12), (0.065, 1.15), (0.045, 1.175), (0.09, 1.21), (0.125, 1.27),
                            (0.12, 1.33), (0.09, 1.39), (0.07, 1.43), (0.072, 1.485), (0.095, MOUTH_Z),
                            (0, MOUTH_Z)])
    urn = smax(urn, -round_cone(p, (0, 0, 1.44), (0, 0, 1.6), 0.05, 0.05), 0.006)
    d = smin(d, urn, 0.012)
    # round plinth: its top at the feet, most of it below in the basin's water
    plinth = lathe(p, (0, 0), [(0, -0.16), (0.17, -0.16), (0.17, -0.03), (0.185, -0.015), (0.16, 0.0), (0, 0.0)])
    return smin(d, plinth, 0.015)


# ---- meshing: marching tetrahedra over the grid, vertices shared through their grid edge ----

def mesh_field():
    lo = np.array([-0.57, -0.25, -0.17])
    hi = np.array([0.57, 0.45, MOUTH_Z + 0.02])
    n = np.ceil((hi - lo) / VOXEL).astype(int) + 1
    nx, ny, nz = n
    jj, kk = np.meshgrid(lo[1] + VOXEL * np.arange(ny), lo[2] + VOXEL * np.arange(nz), indexing="ij")
    f = np.empty((nx, ny, nz))
    for i in range(nx):                                      # a slab at a time: the field is heavy
        f[i] = cherub(np.stack([np.full_like(jj, lo[0] + VOXEL * i), jj, kk], -1))
    log(f"field {tuple(n)}")
    corner = [(c & 1, (c >> 1) & 1, (c >> 2) & 1) for c in range(8)]
    ci_parts, cv_parts = [], []
    for i0 in range(0, nx - 1, 32):                          # the cubes near the surface, in slabs of 32
        i1 = min(i0 + 32, nx - 1)
        vals = np.stack([f[i0 + dx:i1 + dx, dy:ny - 1 + dy, dz:nz - 1 + dz] for dx, dy, dz in corner], -1)
        near = (vals.min(-1) < 0) & (vals.max(-1) >= 0)
        ci_parts.append(np.argwhere(near) + [i0, 0, 0])
        cv_parts.append(vals[near])
    ci, cv = np.concatenate(ci_parts), np.concatenate(cv_parts)
    gid = np.stack([((ci[:, 0] + dx) * ny + ci[:, 1] + dy) * nz + ci[:, 2] + dz for dx, dy, dz in corner], -1)
    tets = [(0, 1, 3, 7), (0, 3, 2, 7), (0, 2, 6, 7), (0, 6, 4, 7), (0, 4, 5, 7), (0, 5, 1, 7)]
    edges_a, edges_b = [], []
    for t in tets:
        g = gid[:, t]; v = cv[:, t]
        inside = v < 0
        code = (inside * (1 << np.arange(4))).sum(-1)
        for c in range(1, 15):
            sel = code == c
            if not sel.any():
                continue
            ins = [i for i in range(4) if c >> i & 1]
            out = [i for i in range(4) if not c >> i & 1]
            gs = g[sel]
            if len(ins) == 1 or len(out) == 1:
                a = ins[0] if len(ins) == 1 else out[0]
                b, cc, dd = [i for i in range(4) if i != a]
                tris = [((a, b), (a, cc), (a, dd))]
            else:
                a, b = ins; cc, dd = out
                tris = [((a, cc), (a, dd), (b, dd)), ((a, cc), (b, dd), (b, cc))]
            for tri in tris:                                  # three corners per triangle, interleaved
                edges_a.append(np.stack([gs[:, e0] for e0, _ in tri], 1).ravel())
                edges_b.append(np.stack([gs[:, e1] for _, e1 in tri], 1).ravel())
    ea = np.concatenate(edges_a); eb = np.concatenate(edges_b)
    lo_id, hi_id = np.minimum(ea, eb), np.maximum(ea, eb)
    key = lo_id * (nx * ny * nz) + hi_id
    uniq, inv = np.unique(key, return_inverse=True)
    ua, ub = uniq // (nx * ny * nz), uniq % (nx * ny * nz)
    flat = f.ravel()
    fa, fb = flat[ua], flat[ub]
    t = np.clip(fa / (fa - fb + 1e-12), 0, 1)[:, None]
    def pos(ids):
        k = ids % nz; j = (ids // nz) % ny; i = ids // (ny * nz)
        return lo + VOXEL * np.stack([i, j, k], -1)
    verts = pos(ua) * (1 - t) + pos(ub) * t
    faces = inv.reshape(-1, 3)
    faces = faces[(faces[:, 0] != faces[:, 1]) & (faces[:, 1] != faces[:, 2]) & (faces[:, 0] != faces[:, 2])]
    return verts, faces


def build_object(verts, faces):
    me = bpy.data.meshes.new("cherub")
    me.from_pydata(verts.tolist(), [], faces.tolist())
    me.update()
    log("mesh built")
    ob = bpy.data.objects.new("cherub", me)
    bpy.context.scene.collection.objects.link(ob)
    bm = bmesh.new(); bm.from_mesh(me)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-6)
    bmesh.ops.dissolve_degenerate(bm, edges=bm.edges, dist=1e-7)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(me); bm.free()
    log("cleaned")
    bpy.context.view_layer.objects.active = ob
    ob.select_set(True)
    sm = ob.modifiers.new("smooth", "SMOOTH"); sm.factor = 0.5; sm.iterations = 2
    bpy.ops.object.modifier_apply(modifier=sm.name)
    dec = ob.modifiers.new("decimate", "DECIMATE")
    dec.ratio = min(1.0, TARGET_TRIS / max(len(ob.data.polygons), 1))
    bpy.ops.object.modifier_apply(modifier=dec.name)
    me = ob.data
    bm = bmesh.new(); bm.from_mesh(me)
    bmesh.ops.triangulate(bm, faces=bm.faces)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(me); bm.free()
    for poly in me.polygons:
        poly.use_smooth = True
    return ob


def vertex_colours(ob):
    me = ob.data
    bvh = BVHTree.FromObject(ob, bpy.context.evaluated_depsgraph_get())
    rng = np.random.default_rng(3)
    dirs = rng.normal(size=(20, 3)); dirs /= np.linalg.norm(dirs, axis=1, keepdims=True)
    cols = []
    stone = np.array([0.58, 0.63, 0.64])
    moss = np.array([0.36, 0.44, 0.36])
    for v in me.vertices:
        n = v.normal
        hits = total = 0
        for d in dirs:
            dv = Vector(d)
            if dv.dot(n) <= 0.05:
                dv = -dv
            total += 1
            if bvh.ray_cast(v.co + n * 0.003, dv, 0.22)[0] is not None:
                hits += 1
        ao = 1 - hits / total
        p = np.array(v.co)
        grain = 0.94 + 0.06 * math.sin(p[0] * 91 + math.sin(p[2] * 57) * 2) * math.sin(p[1] * 83 + p[2] * 31)
        wet = np.clip((0.35 - p[2]) / 0.5, 0, 1) ** 1.5 * 0.6                 # greener towards the water
        c = (stone * (1 - wet) + moss * wet) * grain * (0.5 + 0.5 * ao)
        cols.append(c)
    return np.array(cols)


def export_obj(ob, cols, path):
    me = ob.data
    with open(path, "w", newline="\n") as fh:
        fh.write("# Cherub statue for the h001 fountain, made by tools/models/make_cherub.py from numbers only (no\n")
        fh.write("# original model, texture or picture).\n")
        fh.write("# Game axes: y up, faces +z, feet at the origin, game units. v x y z r g b\n")
        for v, c in zip(me.vertices, cols):
            x, y, z = v.co
            fh.write(f"v {x:.4f} {z:.4f} {-y:.4f} {c[0]:.3f} {c[1]:.3f} {c[2]:.3f}\n")
        for poly in me.polygons:
            a, b, c = poly.vertices
            fh.write(f"f {a + 1} {b + 1} {c + 1}\n")


def render_previews(ob, cols):
    me = ob.data
    attr = me.color_attributes.new("Col", "FLOAT_COLOR", "POINT")
    for i, c in enumerate(cols):
        attr.data[i].color = (*c, 1.0)
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.display.shading.light = "STUDIO"
    scene.display.shading.color_type = "VERTEX"
    scene.display.shading.show_cavity = False
    scene.render.resolution_x, scene.render.resolution_y = 900, 1200
    cam_data = bpy.data.cameras.new("cam"); cam_data.type = "ORTHO"; cam_data.ortho_scale = 1.9
    cam = bpy.data.objects.new("cam", cam_data); scene.collection.objects.link(cam); scene.camera = cam
    views = (("front", 0, 1.9, 0.72), ("side", 90, 1.9, 0.72), ("three-quarter", 35, 1.9, 0.72),
             ("back", 180, 1.9, 0.72), ("face", 0, 0.42, 0.97), ("face-three-quarter", 35, 0.42, 0.97))
    for name, yaw, size, height in views:
        a = math.radians(yaw)
        cam_data.ortho_scale = size
        cam.location = (4 * math.sin(a), -4 * math.cos(a), height)
        cam.rotation_euler = (math.radians(90), 0, a)
        scene.render.filepath = os.path.join(PREVIEWS, f"preview-{name}.png")
        bpy.ops.render.render(write_still=True)


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    verts, faces = mesh_field()
    log(f"field mesh: {len(verts)} vertices, {len(faces)} triangles")
    ob = build_object(verts, faces)
    log(f"decimated: {len(ob.data.vertices)} vertices, {len(ob.data.polygons)} triangles")
    zs = [v.co.z for v in ob.data.vertices]
    log(f"height: {min(zs):.3f} to {max(zs):.3f}")
    cols = vertex_colours(ob)
    log("colours")
    export_obj(ob, cols, OBJ)
    log(f"exported {OBJ}")
    if PREVIEWS:
        render_previews(ob, cols)


main()
