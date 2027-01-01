"""Buildings, props and plants of the paged world: placements to page sections, models to assets.wmp (docs/WORLD_FORMAT.md section 7).

  python objects.py check WORLD.json OUT      compares a cooked world with the placement files: every row once, in place

world.json: "objects": {"placements": folder of <region>.npz, "models": "H:/Waymark Map", "flora": folder of flora_export.py,
                        "repairs": {"<region>": folder with the repaired <region>.npz and overrides.json}}
Model axes of the sources: x, y flat, z up. Here everything is in game axes: x east, y up, z north."""
import hashlib, importlib.util, json, sys, time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

import formats as F

FLORA = "lib/flora.blend#"
POST_ABOVE, POST_HALF, POST_LOW, POST_HIGH = 6.0, 0.22, -0.5, 3.0  # the post of a tree, as bx_outlands.py built it
ROCK_MATERIAL = "3"  # as the rocks in lib/npz; the library has none for its own
ROW = np.dtype([("x", "<i4"), ("z", "<i4"), ("asset", "<u4"), ("flags", "<u4"), ("pos", "<f8", 3), ("rot", "<f4", 4), ("scale", "<f4"),
                ("id", "<u4"), ("radius", "<f4"), ("low", "<f8", 3), ("high", "<f8", 3), ("fit", "<f4", 9)])


# ---------------------------------------------------------------- trees

def build_tree(low, high):
    """(nodes, order): a no-leaf tree over N >= 2 boxes, split at the middle one along the axis where they are spread most.
    Leaf k is box order[k]. Nodes are in depth-first order: over `count` boxes the first child is the next node, the second
    one is ceil(count / 2) further. So a reverse walk meets children before parents (the engine refits boxes that way)."""
    n = len(low)
    low, high = np.asarray(low, float), np.asarray(high, float)
    middle, nodes, order = low + high, np.zeros(n - 1, F.NODE), np.arange(n)
    start, count, place = np.array([0]), np.array([n]), np.array([0])
    while len(start):  # one level of the tree at a time
        s = np.cumsum(count) - count
        at = np.repeat(start - s, count) + np.arange(count.sum())
        part, seg = order[at], np.repeat(np.arange(len(count)), count)
        nodes["center"][place], nodes["extents"][place] = enclose(np.minimum.reduceat(low[part], s), np.maximum.reduceat(high[part], s))
        m = middle[part]
        axis = (np.maximum.reduceat(m, s) - np.minimum.reduceat(m, s)).argmax(1)
        order[at] = part[np.lexsort((m[np.arange(len(part)), axis[seg]], seg))]
        left = (count + 1) // 2
        nodes["link"][place, 0] = np.where(left >= 2, 1 << 1, start << 1 | 1)
        nodes["link"][place, 1] = np.where(count - left >= 2, left << 1, (start + left) << 1 | 1)
        start, place, count = (np.stack(v, 1).ravel() for v in ((start, start + left), (place + 1, place + left), (left, count - left)))
        start, place, count = start[count >= 2], place[count >= 2], count[count >= 2]
    return nodes, order


def enclose(low, high):
    """Centre and half size as floats, rounded so that the box never gets smaller."""
    centre = ((low + high) / 2).astype(np.float32)
    reach = np.maximum(high - centre.astype(float), centre.astype(float) - low).astype(np.float32)
    return centre, np.nextafter(reach, np.float32(np.inf))


# ---------------------------------------------------------------- models

def load(path):
    with np.load(path, allow_pickle=False) as z:
        return {k: z[k] for k in z.files}


def scan(path):
    """What the shared tables need to know of a model file."""
    data = Path(path).read_bytes()
    with np.load(path, allow_pickle=False) as z:
        mats = [draw_key(m) for m in json.loads(str(z["mats"]))]
        rock = Path(path).stem.startswith("rock_")
        solid = [solid_key(m) for m in json.loads(str(z["cmats"]))] if "cmats" in z.files else [(ROCK_MATERIAL if rock else "0", 0)]
    return hashlib.sha256(data).digest(), mats, solid


def draw_key(m):
    return m["eshader"], m["cshader"], m["tex"], int(bool(m.get("two")))


def solid_key(m):
    return str(m["gamemtl"]), int(bool(m["shadows"])) | int(bool(m["wm"])) << 1


def solid_of(path, z):
    """(vertices, triangles, material of each) of the collision, in model axes."""
    if "CV" in z:
        return z["CV"], z["CI"].reshape(-1, 3), z["CM"]
    if Path(path).stem.startswith("rock_"):
        return z["V"], z["I"].reshape(-1, 3), np.zeros(len(z["M"]), int)
    if float(z["height"]) <= POST_ABOVE:
        return np.zeros((0, 3), np.float32), np.zeros((0, 3), int), np.zeros(0, int)
    side = np.array([[-1, -1], [1, -1], [1, 1], [-1, 1]]) * POST_HALF
    v = np.concatenate([np.c_[side, np.full(4, h)] for h in (POST_LOW, POST_HIGH)])
    t = [f for i in range(4) for j in [(i + 1) % 4] for f in ((i, j, 4 + j), (i, 4 + j, 4 + i))]
    return v, np.array(t), np.zeros(8, int)


def draw_mesh(z, ids):
    """(vertices, indices, ranges) in the layout of stock static ground and houses: v_static_color, 32 bytes."""
    count = len(z["M"])
    if not count:
        return np.zeros(0, F.VERTEX), np.zeros(0, "<u2"), np.zeros(0, F.DRAW_RANGE)
    material = np.asarray(ids)[z["M"]]
    face = np.argsort(material, kind="stable")
    material = material[face]
    corner = (face[:, None] * 3 + [0, 2, 1]).ravel()  # other handedness: the winding turns (the level exporter does the same)
    p = z["V"][z["I"].ravel()[corner]][:, [0, 2, 1]].astype(np.float32) + 0  # + 0: no negative zero
    n = z["N"].reshape(-1, 3)[corner][:, [0, 2, 1]].astype(float)
    n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
    uv = z["UV"].reshape(-1, 2)[corner].astype(float) * [1, -1] + [0, 1]
    tri = uv.reshape(-1, 3, 2)
    far = np.abs(tri).max((1, 2)) >= 31.9  # 16 bits reach 32 repeats: such a triangle moves by whole repeats
    tri[far] -= np.round((tri[far].max(1, keepdims=True) + tri[far].min(1, keepdims=True)) / 2)
    texel = np.clip(uv * 1024, -32768, 32767.99)
    whole = np.floor(texel)
    part = np.minimum((texel - whole) * 255 + 0.5, 255).astype(np.uint32)  # unpack_tc_base adds alpha of tangent, binormal
    c = z["C"].reshape(-1, 5)[corner].astype(np.uint32)
    a, b = p.reshape(-1, 3, 3).astype(float), tri
    e, f, g, h = a[:, 1] - a[:, 0], a[:, 2] - a[:, 0], b[:, 1] - b[:, 0], b[:, 2] - b[:, 0]
    det = g[:, 0] * h[:, 1] - h[:, 0] * g[:, 1]
    sign = np.where(det < 0, -1.0, 1.0)
    along = lambda x, y: np.repeat((e * y[:, None] - f * x[:, None]) * sign[:, None], 3, 0)
    tangent, binormal = along(g[:, 1], h[:, 1]), -along(g[:, 0], h[:, 0])
    v = np.zeros(len(p), F.VERTEX)
    v["pos"], v["normal"] = p, direction(n) | c[:, 4] << 24
    v["tangent"], v["binormal"] = part[:, 0] << 24 | np.repeat(det < 0, 3), part[:, 1] << 24
    v["color"] = c[:, 3] << 24 | c[:, 0] << 16 | c[:, 1] << 8 | c[:, 2]
    v["uv"] = whole
    # Corners that are equal in all of this become one vertex; its tangent is the mean.
    _, first, inverse = np.unique(v.view(np.dtype((np.void, 32))).ravel(), return_index=True, return_inverse=True)
    inverse = inverse.ravel()
    by_use = np.argsort(first)  # in the order of use
    rank = np.empty(len(first), np.int64)
    rank[by_use] = np.arange(len(first))
    index, first = rank[inverse], first[by_use]
    mean = lambda x: np.stack([np.bincount(index, x[:, k], len(first)) for k in range(3)], 1)
    n, t, s = n[first], mean(tangent), mean(binormal)
    t -= n * (n * t).sum(1, keepdims=True)
    size = np.linalg.norm(t, axis=1)
    spare = np.where(np.abs(n[:, :1]) < 0.9, [[1.0, 0, 0]], [[0, 0, 1.0]])
    t = np.where(size[:, None] > 1e-12, t, spare - n * (spare * n).sum(1, keepdims=True))
    t /= np.linalg.norm(t, axis=1, keepdims=True)
    side = np.cross(t, n)
    side *= np.where((side * s).sum(1) < 0, -1.0, 1.0)[:, None]
    v = v[first]
    v["tangent"] = v["tangent"] & 0xFF000000 | direction(t)
    v["binormal"] = v["binormal"] & 0xFF000000 | direction(side)
    used, at, faces = np.unique(material, return_index=True, return_counts=True)
    ranges = np.zeros(len(used), F.DRAW_RANGE)
    ranges["material"], ranges["first"], ranges["count"] = used, at * 3, faces * 3
    return v, index.astype("<u2" if len(v) <= 65535 else "<u4"), ranges


def direction(v):
    c = np.floor((np.clip(v, -1, 1) + 1) * 127.5 + 0.5).astype(np.uint32)
    return c[:, 0] << 16 | c[:, 1] << 8 | c[:, 2]


def cook_asset(job):
    """(number, page record, asset record, bytes) of one model."""
    import page as P
    number, path, draw_ids, solid_ids = job
    z = load(path)
    v, index, ranges = draw_mesh(z, draw_ids)
    cv, ci, cm = solid_of(path, z)
    sections = []
    add = lambda kind, a: sections.append((F.KIND[kind], 0, a.itemsize, a.tobytes())) if len(a) else None
    add("asset_vb", v)
    add("asset_ib", index)
    add("asset_ranges", ranges)
    corner = np.ascontiguousarray(np.asarray(cv)[:, [0, 2, 1]], "<f4") + np.float32(0)
    tris = np.zeros(len(ci), F.TRI)
    if len(ci):
        ci = ci[:, [0, 2, 1]]
        tris["verts"], tris["data"] = ci, np.asarray(solid_ids, np.uint32)[cm]
        add("mesh_verts", corner.view(np.dtype("V12")).ravel())
        if len(ci) >= 2:
            nodes, order = build_tree(corner[ci].min(1), corner[ci].max(1))
            tris = tris[order]
            add("mesh_nodes", nodes)
        add("mesh_tris", tris)
    points = np.concatenate([v["pos"], corner[np.unique(ci)]]) if len(v) or len(ci) else np.zeros((1, 3))
    low, high = points.min(0), points.max(0)
    data, far, crc = P.assemble(sections, None, number, F.ASSET_Z, (0, 0, 0), F.IS_ASSET, 0, float(low[1]), float(high[1]), 0.0, [0.0] * (F.MAX_LODS - 1))
    e, r = np.zeros(1, F.PAGE_ENTRY), np.zeros(1, F.ASSET)
    e["bytes"], e["far_bytes"], e["header_crc"], e["min_y"], e["max_y"], e["flags"] = len(data), len(data), crc, low[1], high[1], F.IS_ASSET
    r["low"], r["high"], r["vertices"], r["indices"], r["solid_vertices"], r["solid_tris"] = low, high, len(v), len(index), len(corner) if len(ci) else 0, len(tris)
    return number, e[0], r[0], data


# ---------------------------------------------------------------- placements

def quaternion(m):
    """x y z w with rotate(q, v) = v @ m, for rotation matrices m [n, 3, 3] that act on rows."""
    a = lambda i, j: m[:, j, i].astype(float)  # the matrix for columns
    t = np.stack([a(0, 0) - a(1, 1) - a(2, 2), a(1, 1) - a(0, 0) - a(2, 2), a(2, 2) - a(0, 0) - a(1, 1), a(0, 0) + a(1, 1) + a(2, 2)], 1)
    xy, xz, yz = a(0, 1) + a(1, 0), a(0, 2) + a(2, 0), a(1, 2) + a(2, 1)
    wx, wy, wz = a(2, 1) - a(1, 2), a(0, 2) - a(2, 0), a(1, 0) - a(0, 1)
    rows = np.stack([np.stack(r, 1) for r in ((1 + t[:, 0], xy, xz, wx), (xy, 1 + t[:, 1], yz, wy), (xz, yz, 1 + t[:, 2], wz), (wx, wy, wz, 1 + t[:, 3]))], 1)
    q = rows[np.arange(len(m)), t.argmax(1)]
    q /= np.linalg.norm(q, axis=1, keepdims=True)
    return q * np.where(q[:, 3:] < 0, -1, 1)


def matrices(rot, tilt, fit):
    """(turn and lean, the same with the fence fit, rows with a fit); game axes, for row vectors, without the scale."""
    c, s, o, i = np.cos(rot.astype(float)), np.sin(rot.astype(float)), np.zeros(len(rot)), np.ones(len(rot))
    stack = lambda *r: np.stack([np.stack(x, 1) for x in r], 1)
    turn = stack((c, s, o), (-s, c, o), (o, o, i))
    fit, tilt = fit.astype(float), tilt.astype(float)
    fitted = (fit[:, 0] != 1) | (fit[:, 1] != 0)
    lean = (np.abs(tilt).max(1) >= 1e-3) & ~fitted
    x = np.stack([np.cos(tilt[:, 0]), o, np.sin(tilt[:, 0])], 1)
    up = np.cross(x, np.stack([o, np.cos(tilt[:, 1]), np.sin(tilt[:, 1])], 1))
    up /= np.linalg.norm(up, axis=1, keepdims=True)
    rigid = np.where(lean[:, None, None], np.stack([x, np.cross(up, x), up], 1) @ turn, turn)
    full = np.where(fitted[:, None, None], stack((fit[:, 0], o, fit[:, 0] * fit[:, 1]), (o, i, o), (o, o, i)) @ turn, rigid)
    swap = np.ix_(np.arange(len(rot)), [0, 2, 1], [0, 2, 1])
    return rigid[swap], full[swap], fitted


def place(job):
    """The placements of one region file as ROW records, sorted by page, then largest first."""
    path, region, asset_of, low, high, solid, size = job
    z = load(path)
    asset = asset_of[z["model"]]
    have = np.flatnonzero(asset >= 0)
    asset = asset[have]
    rigid, full, fitted = matrices(z["rot"][have], z["tilt"][have], z["fit"][have])
    scale = z["scale"][have].astype(np.float32)
    full = full * scale.astype(float)[:, None, None]
    pos = np.stack([z[k][have].astype(float) for k in "xyz"], 1)
    middle, half = (low + high)[asset] / 2, (high - low)[asset] / 2
    centre, reach = pos + (middle[:, None] @ full)[:, 0], (half[:, None] @ np.abs(full))[:, 0]
    r = np.zeros(len(have), ROW)
    r["x"], r["z"] = np.floor(centre[:, 0] / size), np.floor(centre[:, 2] / size)
    r["asset"], r["pos"], r["rot"], r["scale"] = asset, pos, quaternion(rigid), scale
    r["flags"] = fitted * F.FITTED | solid[asset] * F.SOLID | z["cls"][have].astype(np.uint32) << F.CLASS_SHIFT
    assert len(z["x"]) < 1 << F.ID_BITS
    r["id"], r["radius"] = region << F.ID_BITS | have, np.linalg.norm(reach, axis=1)
    r["low"], r["high"] = centre - reach, centre + reach
    r["fit"] = np.where(fitted[:, None], full.reshape(-1, 9), 0)
    return r[np.lexsort((r["id"], -r["radius"], r["x"], r["z"]))]


class Objects:
    """All models and placements of a world. The asset numbers do not depend on the cooked window."""

    def __init__(self, source):
        d, near = source.config["objects"], lambda p: source.path.parent / p
        self.regions, self.files, names = [], [], {}
        repairs = {k: near(v) for k, v in d.get("repairs", {}).items()}
        wanted = {}
        self.no_model = 0
        for number, path in enumerate(sorted(near(d["placements"]).glob("*.npz"))):
            repaired = repairs.pop(path.stem, None)
            if repaired is not None:
                spec = importlib.util.spec_from_file_location("repair", repaired.parent / "repair.py")
                module = importlib.util.module_from_spec(spec)
                sys.path.insert(0, str(repaired.parent))
                spec.loader.exec_module(module)
                sys.path.pop(0)
                path = repaired / path.name
                listed = repaired / "overrides.json"
                unused = set(json.loads(listed.read_text())) if listed.exists() else set()
            with np.load(path, allow_pickle=False) as z:
                models, found, count = z["model_path"], z["model_found"], np.bincount(z["model"], minlength=len(z["model_path"]))
            found = np.concatenate([found, models[len(found):] != ""])  # the wm13 repair added models, but not to model_found
            keys = []
            for m, ok, used in zip(map(str, models), found, count):
                if not ok:
                    self.no_model += int(used)
                if not ok or not used:
                    keys.append(None)
                    continue
                if m.startswith(FLORA):
                    name, file = "flora/" + m[len(FLORA):], near(d["flora"]) / (m[len(FLORA):] + ".npz")
                else:
                    name, file = Path(m).stem, near(d["models"]) / m
                    if repaired is not None:
                        own = Path(module.model_file(str(repaired), m))  # an override wins over the library
                        if m in unused:
                            unused.discard(m)
                            name, file = name + "@" + repaired.parent.name, own
                if wanted.setdefault(name, file) != file:
                    raise SystemExit(f"worldcook: FAILED: two model files are called {name}: {wanted[name]} and {file}")
                keys.append(name)
            if repaired is not None and unused:
                raise SystemExit(f"worldcook: FAILED: {path.stem}: repaired models that no placement uses: {sorted(unused)}")
            self.regions.append((path, number, keys))
        if repairs:
            raise SystemExit(f"worldcook: FAILED: repairs for unknown regions: {sorted(repairs)}")
        missing = [str(f) for f in wanted.values() if not f.is_file()]
        if missing:
            raise SystemExit(f"worldcook: FAILED: {len(missing)} model files are missing: {missing[:5]}")
        self.names = sorted(wanted)
        self.files = [str(wanted[n]) for n in self.names]
        self.number = {n: i for i, n in enumerate(self.names)}

    def cook(self, out, size, code, run):
        """Writes the asset pack (or keeps it) and makes self.rows. run: map, or the map of a process pool."""
        import worldcook as W
        scans = list(run(scan, self.files))
        draw, solid = (sorted({k for s in scans for k in s[i]}) for i in (1, 2))
        self.draw, self.solid = draw, solid
        draw_at, solid_at = ({k: i for i, k in enumerate(v)} for v in (draw, solid))
        h = hashlib.sha256(code + repr((F.VERSION, self.names, draw, solid)).encode() + b"".join(s[0] for s in scans))
        path, self.want = out / F.ASSET_PACK, h.digest()
        old, extra = W.read_pack_table(path, None), None
        if old and old[0] == self.want:
            try:
                extra = np.frombuffer(W.read_tables(out)[1]["asset_info"], F.ASSET)
            except (OSError, ValueError, KeyError):
                pass
        self.kept = extra is not None and len(extra) == len(self.names)
        if self.kept:
            self.entries, self.info = old[1].copy(), extra.copy()
        else:
            self.info = np.zeros(len(self.names), F.ASSET)
            jobs = ((i, f, [draw_at[k] for k in s[1]], [solid_at[k] for k in s[2]]) for i, (f, s) in enumerate(zip(self.files, scans)))

            def blobs():
                for i, e, r, data in run(cook_asset, jobs):
                    self.info[i] = r
                    yield e, data
            where = np.stack([np.arange(len(self.names)), np.full(len(self.names), F.ASSET_Z)], 1)
            self.entries = W.write_pack(path, self.want, 0, 0, where, blobs())
        self.bytes = path.stat().st_size
        is_solid = self.info["solid_tris"] > 0
        jobs = [(p, n, np.array([-1 if k is None else self.number[k] for k in keys]), self.info["low"].astype(float),
                 self.info["high"].astype(float), is_solid, size) for p, n, keys in self.regions]
        self.rows = np.concatenate(list(run(place, jobs)))
        self.info["uses"] = np.bincount(self.rows["asset"], minlength=len(self.names))

    def page_table(self, x0, z0, nx, nz):
        """PAGE_OBJECTS of every page of a window, and the rows inside it."""
        r = self.rows
        r = r[(r["x"] >= x0) & (r["x"] < x0 + nx) & (r["z"] >= z0) & (r["z"] < z0 + nz)]
        at, t = (r["z"] - z0) * nx + r["x"] - x0, np.zeros(nx * nz, F.PAGE_OBJECTS)
        low, high = np.full((len(t), 3), np.inf), np.full((len(t), 3), -np.inf)
        np.minimum.at(low, at, r["low"])
        np.maximum.at(high, at, r["high"])
        some = np.isfinite(low[:, 0])
        t["low"][some] = np.nextafter(low[some].astype(np.float32), np.float32(-np.inf))
        t["high"][some] = np.nextafter(high[some].astype(np.float32), np.float32(np.inf))
        add = lambda v: np.bincount(at, v, len(t)).astype(np.uint32)
        info = self.info[r["asset"]]
        t["count"], t["solid"] = add(np.ones(len(r))), add(info["solid_tris"] > 0)
        t["solid_vertices"], t["solid_tris"], t["draw_tris"] = add(info["solid_vertices"]), add(info["solid_tris"]), add(info["indices"] // 3)
        return t, r

    def tables(self, t):
        names = b"".join(n.encode("ascii") + b"\0" for n in self.names)
        draw, solid = np.zeros(len(self.draw), F.ASSET_MATERIAL), np.zeros(len(self.solid), F.GAME_MATERIAL)
        for to, rows in ((draw, self.draw), (solid, self.solid)):
            for record, values in zip(to, rows):
                for field, v in zip(to.dtype.names, values):
                    v = v.encode("ascii") if isinstance(v, str) else v
                    assert not isinstance(v, bytes) or len(v) < to.dtype[field].itemsize, v
                    record[field] = v
        return [("assets", 1, names)] + [(k, a.itemsize, a.tobytes()) for k, a in (
            ("asset_pages", self.entries), ("asset_info", self.info), ("asset_materials", draw), ("game_materials", solid), ("page_objects", t))]


def page_sections(rows, origin):
    """(sections for the far part, sections for the near part) of one page."""
    if not len(rows):
        return [], []
    a = np.zeros(len(rows), F.INSTANCE)
    for k in ("asset", "flags", "rot", "scale", "id"):
        a[k] = rows[k]
    a["pos"] = rows["pos"] - np.array(origin, float)
    section = lambda kind, v: (F.KIND[kind], 0, v.itemsize, v.tobytes())
    far, near = [section("instances", a)], []
    fitted = np.flatnonzero(rows["flags"] & F.FITTED)
    if len(fitted):
        f = np.zeros(len(fitted), F.FIT)
        f["instance"], f["matrix"] = fitted, rows["fit"][fitted]
        far.append(section("instance_fit", f))
    solid = np.flatnonzero(rows["flags"] & F.SOLID)
    if len(solid) >= 2:
        nodes, order = build_tree(rows["low"][solid] - np.array(origin, float), rows["high"][solid] - np.array(origin, float))
        leaf = (nodes["link"] & 1).astype(bool)
        nodes["link"][leaf] = solid[order[nodes["link"][leaf] >> 1]] << 1 | 1
        near.append(section("instance_nodes", nodes))
    return far, near


# ---------------------------------------------------------------- reading

def instance_matrices(a, fit):
    """3 x 3 for row vectors of every instance, scale included. This is what the engine has to do."""
    x, y, z, w = a["rot"].astype(float).T
    m = np.stack([np.stack(r, 1) for r in ((1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)),
                                           (2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)),
                                           (2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)))], 1)
    m *= a["scale"].astype(float)[:, None, None]
    m[fit["instance"]] = fit["matrix"].reshape(-1, 3, 3)
    return m


def page_collision(parts, asset):
    """(vertices, triangles, nodes) of a page's objects, page-local, as the engine's loading job has to make them: copy each
    asset's arrays, move the links, then refit the boxes from the last node to the first. asset(number) gives {(kind, lod): bytes}."""
    read = lambda p, kind, t: np.frombuffer(p.get((F.KIND[kind], 0), b""), t)
    a, fit = read(parts, "instances", F.INSTANCE), read(parts, "instance_fit", F.FIT)
    top, m = read(parts, "instance_nodes", F.NODE).copy(), instance_matrices(a, fit)
    solid = np.flatnonzero(a["flags"] & F.SOLID)
    verts, tris, nodes, root = [], [], [top], {}
    nv, nt, nn = 0, 0, len(top)
    for k in solid:
        p = asset(int(a["asset"][k]))
        v = read(p, "mesh_verts", "<f4").reshape(-1, 3) @ m[k] + a["pos"][k]
        t, n = read(p, "mesh_tris", F.TRI).copy(), read(p, "mesh_nodes", F.NODE).copy()
        t["verts"] += nv
        n["link"] += np.where(n["link"] & 1, nt << 1, 0).astype(np.uint32)
        root[k] = (nn, nt, len(n))
        verts.append(v.astype(np.float32)), tris.append(t), nodes.append(n)
        nv, nt, nn = nv + len(v), nt + len(t), nn + len(n)
    if not len(solid):
        return np.zeros((0, 3), np.float32), np.zeros(0, F.TRI), top
    for i, pair in enumerate(top["link"]):
        for side, link in enumerate(pair):
            if link & 1:
                at, first, count = root[int(link) >> 1]
                top["link"][i, side] = (at - i) << 1 if count else first << 1 | 1
    verts, tris, nodes = np.concatenate(verts), np.concatenate(tris), np.concatenate([top] + nodes[1:])
    corner = verts[tris["verts"]].astype(float)
    low, high = corner.min(1), corner.max(1)
    lows, highs = np.zeros((len(nodes), 3)), np.zeros((len(nodes), 3))
    for i in range(len(nodes) - 1, -1, -1):
        kids = [(low[l >> 1], high[l >> 1]) if l & 1 else (lows[i + (l >> 1)], highs[i + (l >> 1)]) for l in map(int, nodes["link"][i])]
        lows[i], highs[i] = np.minimum(kids[0][0], kids[1][0]), np.maximum(kids[0][1], kids[1][1])
    if len(nodes):
        nodes["center"], nodes["extents"] = enclose(lows, highs)
    return verts, tris, nodes


def leaves(nodes):
    """Leaf numbers of a tree, walked from its root; fails on a loop or a link outside."""
    out, stack, seen = [], [0], 0
    while stack:
        i = stack.pop()
        seen += 1
        if i >= len(nodes) or seen > len(nodes):
            raise ValueError("bad tree link")
        for link in map(int, nodes["link"][i]):
            if link & 1:
                out.append(link >> 1)
            elif not link:
                raise ValueError("bad tree link")
            else:
                stack.append(i + (link >> 1))
    return sorted(out)


def check_page(parts, h, entry, info):
    """Faults of one page against the index."""
    read = lambda kind, t: np.frombuffer(parts.get((F.KIND[kind], 0), b""), t)
    a, fit, nodes, bad = read("instances", F.INSTANCE), read("instance_fit", F.FIT), read("instance_nodes", F.NODE), []
    if len(a) != entry["count"]:
        bad.append(f"{len(a)} instances, the index says {entry['count']}")
    if len(a) and (a["asset"].max() >= len(info) or np.abs(np.linalg.norm(a["rot"], axis=1) - 1).max() > 1e-5 or not (a["scale"] > 0).all()):
        return bad + ["an instance with a bad asset, turn or scale"]
    if not np.array_equal(np.flatnonzero(a["flags"] & F.FITTED), fit["instance"]):
        bad.append("fit records do not belong to the flagged instances")
        return bad
    solid = np.flatnonzero(a["flags"] & F.SOLID)
    used = info[a["asset"]]
    if not np.array_equal(solid, np.flatnonzero(used["solid_tris"] > 0)) or len(solid) != entry["solid"] or used["solid_tris"].sum() != entry["solid_tris"]:
        bad.append("solid instances do not fit the assets or the index")
    try:
        if (leaves(nodes) if len(nodes) else []) != (list(solid) if len(solid) > 1 else []):
            bad.append("the instance tree does not hold every solid instance once")
    except ValueError as e:
        bad.append(str(e))
    if len(a):
        m = instance_matrices(a, fit)
        middle, half = (used["low"].astype(float) + used["high"]) / 2, (used["high"].astype(float) - used["low"]) / 2
        centre = (middle[:, None] @ m)[:, 0] + a["pos"] + np.array(h[5:8])
        reach = (half[:, None] @ np.abs(m))[:, 0]
        if ((centre - reach).min(0) < entry["low"] - 0.01).any() or ((centre + reach).max(0) > entry["high"] + 0.01).any():
            bad.append("an instance leaves the object box of the index")
    return bad


def check_asset(parts, r, draw, solid):
    """Faults of one model of the asset pack."""
    v, rg = (np.frombuffer(parts.get((F.KIND[k], 0), b""), t) for k, t in (("asset_vb", F.VERTEX), ("asset_ranges", F.DRAW_RANGE)))
    index = np.frombuffer(parts.get((F.KIND["asset_ib"], 0), b""), "<u2" if len(v) <= 65535 else "<u4")
    cv, t, n = (np.frombuffer(parts.get((F.KIND[k], 0), b""), d) for k, d in (("mesh_verts", "<f4"), ("mesh_tris", F.TRI), ("mesh_nodes", F.NODE)))
    cv, bad = cv.reshape(-1, 3), []
    if (len(v), len(index), len(cv), len(t)) != tuple(int(r[k]) for k in ("vertices", "indices", "solid_vertices", "solid_tris")):
        return ["sizes differ from the index"]
    if len(index) and (index.max() >= len(v) or rg["count"].sum() != len(index) or rg["material"].max() >= draw):
        bad.append("bad index or draw range")
    if len(t):
        if t["verts"].max() >= len(cv) or t["data"].max() >= solid:
            return bad + ["bad collision triangle"]
        try:
            if len(t) > 1 and leaves(n) != list(range(len(t))):
                bad.append("the collision tree does not hold every triangle once")
        except ValueError as e:
            return bad + [str(e)]
        c = cv[t["verts"]].astype(float)
        if len(n) and (np.abs((c.min((0, 1)) + c.max((0, 1))) / 2 - n["center"][0]).max() > 0.01 or
                       (c.max((0, 1)) > n["center"][0].astype(float) + n["extents"][0]).any()):
            bad.append("the collision tree does not enclose its triangles")
    return bad


def check(world, out):
    """Every placement of the source files is in the page where it belongs, once, and stands where placements.py says."""
    import worldcook as W
    from source import Source
    begun, source = time.perf_counter(), Source(world)
    o, h, t = Objects(source), *W.read_tables(out)
    size, (x0, z0, nx, nz) = h[6], h[10:14]
    pages, packs = np.frombuffer(t["pages"], F.PAGE_ENTRY), np.frombuffer(t["packs"], F.PACK_ENTRY)
    info = np.frombuffer(t["asset_info"], F.ASSET)
    names = t["assets"].decode().split("\0")[:-1]
    bad, got, wheres, mats, origins = [], [], [], [], []
    for k, e in enumerate(pages):
        x, z = x0 + k % nx, z0 + k // nx
        with open(out / packs[e["pack"]]["name"].decode(), "rb") as f:
            f.seek(int(e["offset"]))
            head, parts = W.read_page(f.read(int(e["far_bytes"])), x, z, e, {F.KIND["instances"], F.KIND["instance_fit"]})
        a = np.frombuffer(parts.get((F.KIND["instances"], 0), b""), F.INSTANCE)
        if len(a):
            got.append(a)
            mats.append(instance_matrices(a, np.frombuffer(parts.get((F.KIND["instance_fit"], 0), b""), F.FIT)))
            wheres.append(np.tile([x, z], (len(a), 1)))
            origins.append(np.tile(head[5:8], (len(a), 1)))
    a, m, where, origin = (np.concatenate(v) if v else np.zeros((0, *s)) for v, s in ((got, ()), (mats, (3, 3)), (wheres, (2,)), (origins, (3,))))
    if not len(a):
        a = np.zeros(0, F.INSTANCE)
    order = np.argsort(a["id"])
    a, m, where, origin = a[order], m[order], where[order], origin[order]
    if (np.diff(a["id"].astype(np.int64)) == 0).any():
        bad.append("an id is there twice")
    low, high = info["low"].astype(float), info["high"].astype(float)
    jobs = []
    for path, number, keys in o.regions:
        mine = (a["id"] >> F.ID_BITS) == number
        jobs.append((path, np.array([-1 if k is None else o.number[k] for k in keys]), a[mine], m[mine], where[mine], origin[mine], low, high, size,
                     (x0, z0, nx, nz)))
    if names != o.names:
        bad.append("the model names of the index are not those of the placements")
        jobs = []
    total = worst = 0
    with ProcessPoolExecutor(min(12, len(jobs) or 1)) as pool:
        for faults, line, count, off in pool.map(check_region, jobs):
            bad += faults
            total, worst = total + count, max(worst, off)
            print(line)
    if total != len(a):
        bad.append("instances of unknown regions")
    if worst > 0.02:
        bad.append(f"a model stands {worst:.3f} m from its place")
    print("\n".join("! objects: " + b for b in bad[:20]))
    print(f"objects: check instances={len(a)} no_model={o.no_model} farthest_off={worst:.4f} seconds={time.perf_counter() - begun:.1f} result={'FAIL' if bad else 'PASS'}")
    return 1 if bad else 0


def check_region(job):
    """(faults, line, instances, farthest off) of one placement file against what was cooked from it."""
    path, number_of, a, m, where, origin, low, high, size, (x0, z0, nx, nz) = job
    z, bad = load(path), []
    want, name = number_of[z["model"]], path.stem
    row = (a["id"] & (1 << F.ID_BITS) - 1).astype(np.int64)
    if len(row) and (row.max() >= len(want) or not np.array_equal(a["asset"], want[row]) or (want[row] < 0).any()):
        return [f"{name}: an instance with a wrong row or model"], name, len(row), 0.0
    at = np.full(len(want), -1)
    at[row] = np.arange(len(row))
    # Only what can reach the window is worth the slow, independent formula.
    reach = np.where(want >= 0, np.maximum(np.abs(low), np.abs(high)).sum(1)[want] * z["scale"] * 2, 0)
    close = (z["x"] > x0 * size - reach) & (z["x"] < (x0 + nx) * size + reach) & (z["z"] > z0 * size - reach) & (z["z"] < (z0 + nz) * size + reach)
    corner = np.array([[i, j, k] for i in (0, 1) for j in (0, 1) for k in (0, 1)], bool)
    inside, off, lost, strayed = 0, 0.0, [], 0
    for i in np.flatnonzero((want >= 0) & (close | (at >= 0))):
        k = want[i]
        box = np.where(corner, high[k], low[k])
        p = reference(box[:, [0, 2, 1]], *(z[f][i] for f in ("x", "y", "z", "rot", "scale", "tilt", "fit")))
        c = (p.min(0) + p.max(0))[[0, 2]] / 2 / size
        page, edge = np.floor(c), np.abs(c - np.round(c)).min() < 1e-6  # on a border both pages are right
        here = x0 <= page[0] < x0 + nx and z0 <= page[1] < z0 + nz
        inside += bool(here)
        if at[i] < 0:
            lost += [i] if here and not edge else []
            continue
        j = at[i]
        strayed += not edge and (page != where[j]).any()
        off = max(off, np.abs(box @ m[j] + a["pos"][j].astype(float) + origin[j] - p).max())
    if lost:
        bad.append(f"{name}: {len(lost)} placements are in no page, the first is row {lost[0]}")
    if strayed:
        bad.append(f"{name}: {strayed} instances are in the wrong page")
    return bad, f"{name}: rows={len(want)} with_model={int((want >= 0).sum())} in_window={inside} cooked={len(row)} farthest_off={off:.4f} m", len(row), off


def reference(v, x, y, z, rot, scale, tilt, fit):
    """Model points (z up) to world (x, y, z): the formula of placements.py, written down a second time on purpose."""
    c, s = np.cos(float(rot)), np.sin(float(rot))
    turn = np.array([[c, s, 0], [-s, c, 0], [0, 0, 1.0]])
    if fit[0] != 1 or fit[1] != 0:
        turn = np.array([[fit[0], 0, float(fit[1]) * float(fit[0])], [0, 1, 0], [0, 0, 1.0]]) @ turn
    elif max(abs(tilt[0]), abs(tilt[1])) >= 1e-3:
        a = np.array([np.cos(float(tilt[0])), 0, np.sin(float(tilt[0]))])
        up = np.cross(a, [0, np.cos(float(tilt[1])), np.sin(float(tilt[1]))])
        up /= np.linalg.norm(up)
        turn = np.array([a, np.cross(up, a), up]) @ turn
    e = float(scale) * v @ turn
    return np.stack([e[:, 0] + x, e[:, 2] + y, e[:, 1] + z], 1)


if __name__ == "__main__":
    if len(sys.argv) != 4 or sys.argv[1] != "check":
        sys.exit(__doc__)
    sys.exit(check(Path(sys.argv[2]), Path(sys.argv[3])))
