"""What every terrain page of one size shares: index buffers, collision triangles and the collision tree's shape."""
import functools

import numpy as np

import formats as F


def quad_tris(n):
    """Two triangles per quad (x-major), split and wound as in world.wmt: sw nw ne, sw ne se. Normals point up."""
    ix, iz = np.meshgrid(np.arange(n), np.arange(n), indexing="ij")
    sw = (ix * (n + 1) + iz).ravel()
    nw, se = sw + 1, sw + n + 1
    ne = se + 1
    return np.stack([sw, nw, ne, sw, ne, se], 1).reshape(-1, 3).astype(np.uint32)


def rim(n):
    """Grid vertices around the page, so that a wall hung below each step faces outward: south, east, north, west."""
    v = lambda ix, iz: ix * (n + 1) + iz
    k = np.arange(n)
    return np.concatenate([v(k, 0), v(n, k), v(n - k, n), v(0, n - k)])


def skirt_tris(n):
    top = rim(n)
    low = (n + 1) ** 2 + np.arange(4 * n)
    top1, low1 = np.roll(top, -1), np.roll(low, -1)
    return np.stack([top, top1, low, top1, low1, low], 1).reshape(-1, 3).astype(np.uint32)


def skirt_quads(n):
    """The quad each skirt step belongs to (for its material)."""
    k, q = np.arange(n), lambda ix, iz: ix * n + iz
    return np.concatenate([q(k, 0 * k), q(0 * k + n - 1, k), q(n - 1 - k, 0 * k + n - 1), q(0 * k, n - 1 - k)])


@functools.lru_cache(None)
def tree(n, quad_size):
    """(nodes, span index): OPCODE no-leaf nodes over the page's triangles, y left zero; the pyramid slot of each node's y range."""
    nodes = np.zeros(2 * n * n - 1, F.NODE)
    slot = np.zeros(len(nodes), np.int64)
    base, at, w, h = {}, 0, 1, 1
    while True:
        base[w, h] = at
        at += (n // w) * (n // h)
        if w == h == n:
            break
        if w == h:
            h *= 2
        else:
            w *= 2
    made = 1
    stack = [(0, 0, 0, n, n)]
    while stack:
        i, x, z, w, h = stack.pop()
        nodes["center"][i] = ((x + w / 2) * quad_size, 0, (z + h / 2) * quad_size)
        nodes["extents"][i] = (w * quad_size / 2, 0, h * quad_size / 2)
        slot[i] = base[w, h] + x // w * (n // h) + z // h
        if w == h == 1:
            first = 2 * (x * n + z)
            nodes["link"][i] = (first << 1 | 1, (first + 1) << 1 | 1)
            continue
        kids = [(x, z, w // 2, h), (x + w // 2, z, w // 2, h)] if w == h else [(x, z, w, h // 2), (x, z + h // 2, w, h // 2)]
        for side, kid in enumerate(kids):
            nodes["link"][i, side] = (made - i) << 1
            kids[side] = (made, *kid)
            made += 1
        stack += kids[::-1]
    assert made == len(nodes)
    return nodes, slot


def spans(heights, slot):
    """(low, high) of every node of tree() for one page's heights."""
    a, b, c, d = heights[:-1, :-1], heights[1:, :-1], heights[:-1, 1:], heights[1:, 1:]
    low, high = np.minimum(np.minimum(a, b), np.minimum(c, d)), np.maximum(np.maximum(a, b), np.maximum(c, d))
    lows, highs = [low.ravel()], [high.ravel()]
    along_z = True
    while low.size > 1:
        if along_z:
            low, high = np.minimum(low[:, ::2], low[:, 1::2]), np.maximum(high[:, ::2], high[:, 1::2])
        else:
            low, high = np.minimum(low[::2], low[1::2]), np.maximum(high[::2], high[1::2])
        along_z = not along_z
        lows.append(low.ravel())
        highs.append(high.ravel())
    return np.concatenate(lows)[slot], np.concatenate(highs)[slot]


@functools.lru_cache(None)
def lods(quads, quad_size, count):
    """(LOD records, index bytes, per LOD (grid tris, skirt tris, quad of each skirt step))."""
    table, blob, parts = np.zeros(count, F.LOD), b"", []
    for k in range(count):
        n = quads >> k
        grid, skirt = quad_tris(n), skirt_tris(n)
        vertices = (n + 1) ** 2 + 4 * n
        width = 2 if vertices <= 65536 else 4
        table[k] = (quad_size << k, (n + 1) ** 2, vertices, 0, grid.size, skirt.size, width, len(blob))
        blob += np.concatenate([grid, skirt]).astype(f"<u{width}").tobytes()
        blob += bytes(-len(blob) % 4)
        parts.append((grid, skirt, np.repeat(skirt_quads(n), 2)))
    return table, blob, parts
