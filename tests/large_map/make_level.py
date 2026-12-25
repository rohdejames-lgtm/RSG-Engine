#!/usr/bin/env python3
"""Makes the two large files of a made-up level for tests of large maps: level.ai (version 13) and level.cform.

    make_level.py OUT_FOLDER --nodes 17  [--walkable 0.85] [--tris 2]
    make_level.py --inspect SOME/level.ai

--nodes     wanted AI nodes in millions (1 = like the largest stock level, 17 = just above the old 24 bit
            limit of the path search, 51 = 5 x 5 km fully walkable at 0.7 m)
--walkable  share of the square that gets nodes; the rest are square holes ("buildings") in a regular pattern
--tris      triangles of the collision mesh in millions (flat ground in a grid)
--inspect   reads a level.ai of version 10 or 13 and prints where each of the four links of a node leads
            (cell steps). Run it on a level of the game and on a made-up one: the tables must agree.

The ground is flat at height 0, centred on the origin. Needs numpy. Nothing here starts the game.
The other files a level needs (level, level.geom, level.geomx, the spawn with game graph and cross table) are not
made here; see the test plan in the notes of the large map work.
"""
import argparse, math, os, struct, sys
import numpy as np

CELL = 0.7
LINK_BITS = 26
NO_LINK = (1 << LINK_BITS) - 1
PLANE_UP = 126            # pvCompress of (0, 1, 0)
# link number -> (dx, dz); the order of the node's border in CLevelGraph (contour v1..v4)
STEPS = ((0, -1), (1, 0), (0, 1), (-1, 0))
HEADER = struct.Struct("<IIff6f16s")    # hdrNODES: version, count, cell, height span, box, guid

def holes(side, walkable):
    """True where a cell has a node. Holes: a square of h cells in every 40."""
    h = int(round(40 * math.sqrt(max(0.0, 1.0 - walkable))))
    a = np.arange(side) % 40 >= h
    return a, h

def make_ai(path, nodes_m, walkable):
    side = int(math.ceil(math.sqrt(nodes_m * 1e6 / walkable)))
    keep, h = holes(side, walkable)             # node at (x, z) unless both x and z are in a hole stripe
    row = side                                  # the row length the engine works out from the box below
    half = (side - 1) * CELL / 2
    # number of nodes per column and the node number of every cell, column by column (x is the major key)
    col_nodes = np.where(keep, side, int(keep.sum())).astype(np.int64)
    col_first = np.concatenate(([0], np.cumsum(col_nodes)))
    count = int(col_first[-1])
    assert count < NO_LINK, "more nodes than 26 bit links can name"
    z_all = np.arange(side, dtype=np.int64)
    z_rank_hole = np.cumsum(keep) - 1           # node number inside a hole column, for z with a node

    def ids(x):
        """node number of every z in column x, -1 where there is none"""
        if x < 0 or x >= side:
            return np.full(side, -1, np.int64)
        if keep[x]:
            return col_first[x] + z_all
        return np.where(keep, col_first[x] + z_rank_hole, -1)

    dt = np.dtype([("links", "u1", 13), ("high", "<u2"), ("low", "<u2"), ("plane", "<u2"), ("xz", "<u4"), ("y", "<u2")])
    assert dt.itemsize == 25
    with open(path, "wb") as f:
        box = (-half, 0.0, -half, half, 1.0, half)
        f.write(HEADER.pack(13, count, CELL, 1.0, *box, b"large-map-test-0"))
        for x in range(side):
            here = ids(x)
            mask = here >= 0
            link = [None] * 4
            for n, (dx, dz) in enumerate(STEPS):
                other = ids(x + dx)
                if dz:
                    other = np.roll(other, -dz)
                    other[-1 if dz > 0 else 0] = -1
                link[n] = np.where(other >= 0, other, NO_LINK).astype(np.uint64)[mask]
            packed = link[0] | (link[1] << np.uint64(26)) | ((link[2] & np.uint64(0xFFF)) << np.uint64(52))
            rest = (link[2] >> np.uint64(12)) | (link[3] << np.uint64(14))      # 14 + 26 bits
            out = np.zeros(int(mask.sum()), dt)
            out["links"][:, :8] = packed.astype("<u8").view("u1").reshape(-1, 8)
            out["links"][:, 8:] = rest.astype("<u8").view("u1").reshape(-1, 8)[:, :5]
            out["plane"] = PLANE_UP
            out["xz"] = (x * row + z_all[mask]).astype(np.uint32)
            f.write(out.tobytes())
    print("level.ai: %d nodes (%.1f M), %d x %d cells of %.1f m = %.0f m square, holes of %d in 40, %.2f GB"
          % (count, count / 1e6, side, side, CELL, side * CELL, h, os.path.getsize(path) / 2**30))
    return half

def make_cform(path, tris_m, half):
    n = max(1, int(math.sqrt(tris_m * 1e6 / 2)))     # n x n squares, two triangles each
    line = np.linspace(-half - 10, half + 10, n + 1, dtype=np.float32)
    with open(path, "wb") as f:
        f.write(struct.pack("<III6f", 4, (n + 1) ** 2, 2 * n * n, line[0], 0.0, line[0], line[-1], 0.0, line[-1]))
        for i in range(n + 1):
            v = np.zeros((n + 1, 3), np.float32)
            v[:, 0] = line[i]
            v[:, 2] = line
            f.write(v.tobytes())
        j = np.arange(n, dtype=np.uint32)
        for i in range(n):
            a = np.uint32(i * (n + 1)) + j
            b = a + np.uint32(n + 1)
            t = np.zeros((n, 2, 4), np.uint32)       # three vertices and the word for material and sector (0)
            t[:, 0, 0], t[:, 0, 1], t[:, 0, 2] = a, a + 1, b
            t[:, 1, 0], t[:, 1, 1], t[:, 1, 2] = a + 1, b + 1, b
            f.write(t.tobytes())
    print("level.cform: %d triangles (%.1f M), %.2f GB" % (2 * n * n, 2 * n * n / 1e6, os.path.getsize(path) / 2**30))

def inspect(path, limit=200000):
    with open(path, "rb") as f:
        version, count, cell, span, *box = HEADER.unpack(f.read(HEADER.size))[:10]
        size = {10: 23, 13: 25}[version]
        raw = np.frombuffer(f.read(size * min(count, limit)), "u1").reshape(-1, size)
    row = int(math.floor((box[5] - box[2]) / cell + 0.001 + 1.5))
    if version == 13:
        bits, xz = 26, raw[:, 19:23].copy().view("<u4")[:, 0]
    else:
        bits, xz = 23, raw[:, 18:22].copy().view("<u4")[:, 0] & 0xFFFFFF     # 12 link bytes, 3 x u16, then xz (3 bytes)
    links = np.zeros((len(raw), 20), "u1")
    links[:, :13 if version == 13 else 12] = raw[:, :13 if version == 13 else 12]
    print("version %d, %d nodes, cell %.2f, row length %d" % (version, count, cell, row))
    for n in range(4):
        offset, shift = (n * bits) // 8, (n * bits) % 8      # as NodeCompressed13::link does
        v = links[:, offset:offset + 4].copy().view("<u4")[:, 0].astype(np.int64)
        v = (v >> shift) & ((1 << bits) - 1)
        ok = v < len(raw)
        dxz = xz[v[ok]].astype(np.int64) - xz[ok].astype(np.int64)
        steps, counts = np.unique(dxz, return_counts=True)
        best = steps[np.argmax(counts)] if len(steps) else None
        where = None if best is None else (int(round(best / row)), int(best - round(best / row) * row))
        print("  link %d: most often to cell step (dx, dz) = %s   [%d of %d links looked at]" % (n, where, counts.max() if len(steps) else 0, int(ok.sum())))

if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("out", nargs="?")
    p.add_argument("--nodes", type=float, default=1.0)
    p.add_argument("--walkable", type=float, default=0.85)
    p.add_argument("--tris", type=float, default=2.0)
    p.add_argument("--inspect")
    a = p.parse_args()
    if a.inspect:
        inspect(a.inspect)
    elif a.out:
        os.makedirs(a.out, exist_ok=True)
        half = make_ai(os.path.join(a.out, "level.ai"), a.nodes, a.walkable)
        make_cform(os.path.join(a.out, "level.cform"), a.tris, half)
    else:
        p.print_help()
