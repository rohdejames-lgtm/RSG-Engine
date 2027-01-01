r"""Trees, bushes and rocks of flora.blend as model files like those in lib\npz, for objects.py. Runs inside Blender:

  set BLENDER_USER_RESOURCES=<a folder whose scripts\addons holds io_scene_xray>
  blender -b "H:\Waymark Map\lib\flora.blend" --python-exit-code 1 --python flora_export.py -- OUTDIR

Writes OUTDIR\<name>.npz: V, I, N, UV, C (light rgb, sun, hemi), M, mats, and height (flora_height, metres). The far picture
of a tree is not exported. The .blend is only read. Collision (a post) is made by objects.py."""
import json, os, re, sys

import bpy
import numpy as np

out = sys.argv[sys.argv.index("--") + 1]
os.makedirs(out, exist_ok=True)
bpy.ops.preferences.addon_enable(module="io_scene_xray")


def get(items, name, width, kind):
    a = np.empty(len(items) * width, kind)
    items.foreach_get(name, a)
    return a.reshape(-1, width) if width > 1 else a


def colour(me, name, missing):
    layer = me.color_attributes.get(name) if name else None
    if layer is None:
        return np.full((len(me.loops), 3), missing, np.uint8)
    assert layer.domain == "CORNER", me.name
    return np.rint(get(layer.data, "color_srgb", 4, "f4")[:, :3] * 255).astype(np.uint8)


made = 0
for c in bpy.data.collections:
    roots = [o for o in c.objects if o.parent is None]
    if len(roots) != 1:
        print("FLORA skipped, no single root:", c.name)
        continue
    parts = sorted((o for o in c.objects if o.parent == roots[0] and o.type == "MESH"), key=lambda o: o.name.lower())
    if not parts and roots[0].type == "MESH":  # rocks: one mesh, no parts
        parts = roots
    V, I, N, UV, C, M, mats, first = [], [], [], [], [], [], [], 0
    for o in parts:
        me = o.data
        me.calc_loop_triangles()
        assert len(me.loops) == 3 * len(me.polygons) and len(me.materials) == 1, (c.name, o.name)
        m = me.materials[0]
        x = m.xray
        node = next((n for n in m.node_tree.nodes if n.bl_idname == "ShaderNodeTexImage" and n.image), None)
        mat = dict(eshader=x.eshader, cshader=x.cshader, tex=re.sub(r"\.\d\d\d$", "", node.name) if node else "", two=bool(x.flags_twosided))
        if mat not in mats:
            mats.append(mat)
        V.append(get(me.vertices, "co", 3, "f4"))
        I.append(get(me.loops, "vertex_index", 1, "i4") + first)
        N.append(get(me.corner_normals, "vector", 3, "f4"))
        UV.append(get((me.uv_layers.get(x.uv_texture) or me.uv_layers[0]).data, "uv", 2, "f4"))
        C.append(np.concatenate([colour(me, x.light_vert_color, 0), colour(me, x.sun_vert_color, 255)[:, :1], colour(me, x.hemi_vert_color, 255)[:, :1]], 1))
        M.append(np.full(len(me.polygons), mats.index(mat), "i4"))
        first += len(me.vertices)
    if not parts:
        print("FLORA skipped, no mesh:", c.name)
        continue
    np.savez_compressed(os.path.join(out, c.name + ".npz"), V=np.concatenate(V), I=np.concatenate(I), N=np.concatenate(N), UV=np.concatenate(UV),
                        C=np.concatenate(C), M=np.concatenate(M), mats=json.dumps(mats), height=float(roots[0].get("flora_height", 5)))
    made += 1
print("FLORA written", made)
