"""One page: heights and materials in, page bytes out. No file access, no globals: same input, same bytes."""
import struct, zlib

import numpy as np

import formats as F
import template as T

LIFT = 0.03  # road skins above the ground, metres (road.py)


def direction(v, alpha):
    """rsg_r4::pack_junction_direction: D3DCOLOR, x in red."""
    c = np.floor((np.clip(v, -1, 1) + 1) * 127.5 + 0.5).astype(np.uint32)
    return alpha << 24 | c[..., 0] << 16 | c[..., 1] << 8 | c[..., 2]


def vertices(position, normal, half):
    """Vertex records; tangent and binormal as rsg_r4::pack_junction_triangle makes them."""
    v = np.zeros(len(position), F.VERTEX)
    n = normal / np.linalg.norm(normal, axis=1, keepdims=True)
    axis = np.where(np.abs(n[:, :1]) < 0.9, [[1.0, 0, 0]], [[0, 0, 1.0]])
    t = axis - n * (axis * n).sum(1, keepdims=True)
    t /= np.linalg.norm(t, axis=1, keepdims=True)
    v["pos"], v["color"] = position, 0xFFFFFFFF
    v["normal"], v["tangent"], v["binormal"] = direction(n, 255), direction(t, 0), direction(np.cross(t, n), 0)
    v["uv"] = np.clip(np.floor((position[:, [0, 2]] - half) * 256 + 0.5), -32768, 32767)
    return v


def lod_error(y, step):
    """|height of the coarse triangles - fine height| at every fine vertex."""
    n = len(y) - 1
    i, f = np.minimum(np.arange(n + 1) // step, n // step - 1), None
    f = (np.arange(n + 1) - i * step) / step
    c = y[::step, ::step]
    fx, fz = f[:, None], f[None, :]
    g = lambda a, b: c[np.ix_(i + a, i + b)]
    sw, nw, ne, se = g(0, 0), g(0, 1), g(1, 1), g(1, 0)
    flat = np.where(fz >= fx, sw + (ne - nw) * fx + (nw - sw) * fz, sw + (se - sw) * fx + (ne - se) * fz)
    return np.abs(flat - y)


def clip(poly, quad):
    """Sutherland-Hodgman on (x, z) against a counter-clockwise convex quad (road.py)."""
    for a, b in zip(quad, np.roll(quad, -1, 0)):
        e = b - a
        side = [e[0] * (p[1] - a[1]) - e[1] * (p[0] - a[0]) for p in poly]
        out = []
        for k, p in enumerate(poly):
            q, s, t = poly[(k + 1) % len(poly)], side[k], side[(k + 1) % len(poly)]
            if s >= 0:
                out.append(p)
            if (s >= 0) != (t >= 0):
                out.append(p + (q - p) * (s / (s - t)))
        poly = out
        if len(poly) < 3:
            return []
    return poly


def overlays(roads, y, normals, tri_kind, quad_size):
    """Road pieces [(material, 4 x 2 local corners)] clipped to the ground triangles. Also marks tri_kind where a road covers the centre."""
    n = len(y) - 1
    found = {}
    for material, quad in roads:
        low, high = np.floor(quad.min(0) / quad_size).astype(int), np.floor(quad.max(0) / quad_size).astype(int)
        edge = np.roll(quad, -1, 0) - quad
        for ix in range(max(low[0], 0), min(high[0], n - 1) + 1):
            for iz in range(max(low[1], 0), min(high[1], n - 1) + 1):
                corner = [(ix, iz), (ix, iz + 1), (ix + 1, iz + 1), (ix + 1, iz)]
                for half, pick in enumerate(((0, 1, 2), (0, 2, 3))):
                    at = np.array([corner[p] for p in pick])
                    tri = at * float(quad_size)
                    d = tri.mean(0) - quad
                    if (edge[:, 0] * d[:, 1] - edge[:, 1] * d[:, 0] >= 0).all():
                        tri_kind[2 * (ix * n + iz) + half] = material
                    poly = clip(list(tri), quad)
                    if not poly:
                        continue
                    solve = np.linalg.inv(np.c_[tri, np.ones(3)])
                    p = np.c_[np.array(poly), np.ones(len(poly))]
                    pos = np.c_[p[:, 0], p @ (solve @ (y[at[:, 0], at[:, 1]].astype(float) + LIFT)), p[:, 1]]
                    nor = p @ (solve @ normals[at[:, 0], at[:, 1]])
                    for k in range(1, len(poly) - 1):
                        u, w = poly[k] - poly[0], poly[k + 1] - poly[0]
                        if abs(u[0] * w[1] - u[1] * w[0]) > 2e-3:
                            found.setdefault(material, []).append((pos[[0, k, k + 1]], nor[[0, k, k + 1]]))
    return found


def cook(px, pz, size, quad_size, lods, field, border, kinds, roads, flags, slots, objects=None):
    """field: world heights with `border` extra samples on each side. Returns (bytes, far bytes, header crc, min y, max y, errors).
    objects: origin -> (sections for the far part, sections after the collision), see objects.page_sections."""
    n = size // quad_size
    inner = field[border:border + n + 1, border:border + n + 1]
    floor = int(np.floor(inner.min()))
    # float32 heights are multiples of 1/1024 m (see source.py), so subtracting whole metres is exact and borders match.
    local = (field - np.float32(floor)).astype(np.float32)
    y = local[border:border + n + 1, border:border + n + 1]
    origin = (px * size, floor, pz * size)
    table, _, parts = T.lods(n, quad_size, lods)

    errors = [lod_error(y, 1 << k) for k in range(1, lods)]
    rim_error = max((max(e[0].max(), e[-1].max(), e[:, 0].max(), e[:, -1].max()) for e in errors), default=0.0)
    skirt = np.float32(np.ceil(2 * rim_error * 4 + 1) / 4)  # both sides of a border may be off by rim_error

    far_objects, near_objects = objects(origin) if objects else ([], [])
    sections = list(far_objects)  # (kind, lod, stride, bytes)
    add = lambda kind, lod, a: sections.append((F.KIND[kind], lod, a.itemsize, a.tobytes()))
    quad_kind = kinds if kinds is not None else np.zeros((n, n), np.uint8)
    tri_kind = np.repeat(quad_kind.ravel(), 2)

    def grid_normals(k):
        s = 1 << k
        at = border + np.arange(0, n + 1, s)
        dx = local[np.ix_(at + s, at)].astype(float) - local[np.ix_(at - s, at)]
        dz = local[np.ix_(at, at + s)].astype(float) - local[np.ix_(at, at - s)]
        v = np.stack([-dx, np.full_like(dx, 2.0 * s * quad_size), -dz], -1)
        return v / np.linalg.norm(v, axis=-1, keepdims=True)

    normals = grid_normals(0)
    skins = overlays(roads, y, normals, tri_kind, quad_size) if roads else {}
    base = int(np.bincount(tri_kind).argmax())
    far = None
    for k in range(lods - 1, -1, -1):
        s, m = 1 << k, n >> k
        ys = y[::s, ::s]
        ix, iz = np.meshgrid(np.arange(m + 1), np.arange(m + 1), indexing="ij")
        pos = np.stack([ix * s * quad_size, ys, iz * s * quad_size], -1).reshape(-1, 3).astype(np.float32)
        nor = (normals if k == 0 else grid_normals(k)).reshape(-1, 3)
        rim = T.rim(m)
        low = pos[rim]
        low[:, 1] -= skirt
        add("terrain_vb", k, vertices(np.concatenate([pos, low]), np.concatenate([nor, nor[rim]]), size // 2))
        # A coarse quad takes the material under its middle; the finest LOD shows roads as skins, not as whole triangles.
        kind = quad_kind if k == 0 else tri_kind.reshape(n, n, 2)[s // 2::s, s // 2::s, 0]
        used = np.unique(kind)
        if len(used) > 1 or used[0] != base:
            grid, wall, wall_quad = parts[k]
            grid_kind, wall_kind = np.repeat(kind.ravel(), 2), kind.ravel()[wall_quad]
            ranges, faces, first = np.zeros(len(used), F.DRAW_RANGE), [], 0
            for r, material in enumerate(used):
                a, b = grid[grid_kind == material], wall[wall_kind == material]
                ranges[r] = (material, first, a.size, b.size)
                first += a.size + b.size
                faces += [a, b]
            width = int(table["index_bytes"][k])
            add("terrain_ib", k, np.concatenate(faces).ravel().astype(f"<u{width}"))
            add("terrain_ranges", k, ranges)
        if k == 1:
            far = len(sections)
    if skins:
        ranges, chunks, first = np.zeros(len(skins), F.DRAW_RANGE), [], 0
        for r, material in enumerate(sorted(skins)):
            pos = np.concatenate([p for p, _ in skins[material]]).astype(np.float32)
            chunks.append(vertices(pos, np.concatenate([q for _, q in skins[material]]), size // 2))
            ranges[r] = (material, first, len(pos), 0)
            first += len(pos)
        add("overlay_vb", 0, np.concatenate(chunks))
        add("overlay_ranges", 0, ranges)
    add("heights", 0, y.astype("<f4").ravel())
    low, high = T.spans(y, T.tree(n, quad_size)[1])
    floor_y = y.min()
    span = np.zeros(len(low), F.SPAN)
    low = np.floor((low.astype(float) - float(floor_y)) * F.TREE_UNIT)
    high = np.ceil((high.astype(float) - float(floor_y)) * F.TREE_UNIT)
    assert low.min() >= 0 and high.max() <= 65535, f"page {px},{pz}: more than 1023 m of height"
    span["low"], span["high"] = low, high
    add("tree_spans", 0, span)
    if (tri_kind != base).any():
        add("tri_materials", 0, tri_kind.astype(np.uint8))
    for name, data in sorted(slots.items(), key=lambda s: F.KIND[s[0]]):
        stride = F.SLOT_STRIDE.get(name, 1)
        assert len(data) % stride == 0, f"page {px},{pz}: slot {name} is not made of {stride}-byte records"
        sections.append((F.KIND[name], 0, stride, data))
    sections += near_objects
    assert len({s[:2] for s in sections}) == len(sections), f"page {px},{pz}: a slot file for a section that the cooker writes itself"
    worst = [float(np.float32(e.max())) for e in errors] + [0.0] * (F.MAX_LODS - lods)
    data, far_bytes, crc = assemble(sections, far, px, pz, origin, flags, base, float(y.min()), float(y.max()), float(skirt), worst)
    return data, far_bytes, crc, float(y.min()) + floor, float(y.max()) + floor, worst


def assemble(sections, far, px, pz, origin, flags, base, low, high, skirt, worst):
    """(page bytes, bytes up to the end of section number `far`, header crc)."""
    at = F.PAGE_HEADER.size + F.SECTION.size * len(sections)
    records, body, far_bytes = b"", [], at
    for i, (kind, lod, stride, data) in enumerate(sections):
        codec, stored = F.pack_section(data, stride)
        pad = -at % 16
        at += pad
        records += F.SECTION.pack(kind, lod, codec, stride, at, len(stored), len(data), len(data) // stride, zlib.crc32(stored), 0)
        body += [bytes(pad), stored]
        at += len(stored)
        if far is not None and i < far:
            far_bytes = at
    head = lambda crc: F.PAGE_HEADER.pack(0x47504D57, F.VERSION, len(sections), px, pz, *origin, flags, base, low, high, skirt, *worst, crc)
    crc = zlib.crc32(head(0) + records)
    return head(crc) + records + b"".join(body), far_bytes, crc
