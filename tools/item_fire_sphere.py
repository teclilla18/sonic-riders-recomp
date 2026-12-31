"""blender -b -P item_fire_sphere.py -- <folder of dabori's "Fireball Energy Sphere"> <items folder>: fire-sphere.png, its pattern as a map of the
directions round a ball (512 x 256: once round, top to bottom), what burns deepest inside the most yellow; alpha = where it burns. gx_fire.h lets it flow."""
import os, sys
import bpy
import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree
src, out = sys.argv[sys.argv.index("--") + 1:][:2]
bpy.ops.wm.read_factory_settings(use_empty=True); bpy.ops.import_scene.fbx(filepath=src + "/source/Energysphere.fbx")
o = next(o for o in bpy.data.objects if o.type == "MESH"); m = o.data; W, H, K = 512, 256, 2
img = bpy.data.images.load(src + "/textures/T.png"); w, h = img.size; px = np.array(img.pixels[:], "f4").reshape(h, w, 4)
v = np.array([o.matrix_world @ x.co for x in m.vertices]); mid = (v.max(0) + v.min(0)) / 2; v = v - mid
tri = [t for t in m.calc_loop_triangles() or m.loop_triangles]; uv = m.uv_layers[0].data
bvh = BVHTree.FromPolygons([Vector(x) for x in v], [tuple(t.vertices) for t in tri]); C = np.zeros((H * K, W * K))
for j in range(H * K):
    la = np.pi * (j + .5) / (H * K)
    for i in range(W * K):
        an = 2 * np.pi * (i + .5) / (W * K); d = Vector((np.sin(la) * np.cos(an), np.sin(la) * np.sin(an), np.cos(la))); p, _, n, _ = bvh.ray_cast(Vector((0, 0, 0)), d)
        if p is None: continue
        a, b, c = (Vector(v[k]) for k in tri[n].vertices); q = b - a, c - a, p - a; d00, d01, d11, d20, d21 = q[0] @ q[0], q[0] @ q[1], q[1] @ q[1], q[2] @ q[0], q[2] @ q[1]; e = d00 * d11 - d01 * d01
        s, t = (d11 * d20 - d01 * d21) / e, (d00 * d21 - d01 * d20) / e; u = [uv[k].uv for k in tri[n].loops]; x = u[0] * (1 - s - t) + u[1] * s + u[2] * t
        r = px[min(h - 1, max(0, int(x[1] * h))), min(w - 1, max(0, int(x[0] * w)))]; C[j, i] = r[0] * r[3]
def blur(a, n):
    for _ in range(3):
        for ax in (0, 1): a = sum(np.roll(a, k, ax) for k in range(-n, n + 1)) / (2 * n + 1)
    return a
low = lambda a: a.reshape(H, K, W, K).mean((1, 3)); a = low(C); deep = np.clip((low(blur(C, 3)) - .35) / .55, 0, 1)[..., None]
red, orange, yellow = np.array([.80, .10, .01]), np.array([1, .42, .04]), np.array([1, .86, .36]); f = low(C ** 2)[..., None]
rgb = np.where(deep < .5, red + (orange - red) * deep * 2, orange + (yellow - orange) * (deep * 2 - 1)) * (.75 + .25 * f)
new = bpy.data.images.new("o", W, H, alpha=True); p = np.concatenate([np.clip(rgb, 0, 1), np.clip(a * 1.15, 0, 1)[..., None]], -1)[::-1].astype("f4"); new.alpha_mode = "STRAIGHT"
new.colorspace_settings.name = "Non-Color"; new.pixels = p.ravel(); new.filepath_raw = os.path.join(os.path.abspath(out), "fire-sphere.png"); new.file_format = "PNG"; new.save(); print("covered", float((C > 0).mean()))
