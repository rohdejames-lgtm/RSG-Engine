"""The AI map: one tile per page, the tile graph and the 16 m heights (docs/WORLD_FORMAT.md section 8).

The rules are those of src/xrEngine/world/world_ai.h; keep both equal (test_ai.py compares them cell by cell).
Arrays are [cell_x, cell_z]; sides: 0 = -x, 1 = +z, 2 = +x, 3 = -z.
"""
import functools, math, struct, zlib

import numpy as np
from scipy import ndimage

import formats as F

VERSION, CELLS, PAGE = 1, 181, 128
OPEN, GROUND, ABSENT = 0, 1, 255
NO_REGION = 255
HEIGHT_STEP = 16
TILE = struct.Struct("<BB3H8x")  # version, kind, free cells, covers, storeys
FREE_BYTES, EDGE_BYTES = 4096, 92
INFO = struct.Struct("<5I3f16x")
TILE_ENTRY = np.dtype([("first_region", "<u4"), ("free_cells", "<u2"), ("kind", "u1"), ("reserved", "u1")])
REGION = np.dtype([("first_edge", "<u4"), ("centre", "<u2"), ("cells", "<u2")])
EDGE = np.dtype([("to", "<u4"), ("cell", "<u2"), ("cost", "<u2")])
assert (TILE.size, INFO.size, TILE_ENTRY.itemsize, REGION.itemsize, EDGE.itemsize) == (16, 48, 8, 8, 8)
TABLES = ("ai_info", "ai_tiles", "ai_regions", "ai_edges", "ai_heights")


def max_gradient(config, page, step):
    """The limit of world.json's "ai", or None when the world has none. {"max_slope_deg": 45} is the default."""
    d = config.get("ai")
    if d is None:
        return None
    slope = float(d.get("max_slope_deg", 45))
    if page != PAGE or HEIGHT_STEP % step or not 0 < slope < 90 or set(d) - {"max_slope_deg"}:
        raise SystemExit("worldcook: FAILED: the AI map needs pages of 128 m, a sample step that divides 16 m, and max_slope_deg between 0 and 90")
    return float(np.float32(math.tan(math.radians(slope))))


def walkable(field, border, quads, step, limit, around=1):
    """Free cells of a page, with `around` more cells on each side. field has `border` samples on each side of the page."""
    place = (2 * np.arange(-around, CELLS + around) + 1) * quads
    i, rest = border + place // (2 * CELLS), place % (2 * CELLS)
    h = field.astype(np.float64)
    sw, nw, se, ne = (h[np.ix_(i + a, i + b)] for a, b in ((0, 0), (0, 1), (1, 0), (1, 1)))
    upper = rest[None, :] >= rest[:, None]
    slope_x, slope_z = np.where(upper, ne - nw, se - sw) / step, np.where(upper, nw - sw, ne - se) / step
    return slope_x * slope_x + slope_z * slope_z <= limit * limit


def rims(a):
    """The cells along the four sides."""
    return np.stack([a[0], a[:, -1], a[-1], a[:, 0]])


def tile(around, sides):
    """Section ai_tile from walkable(.., around=1), or None when no cell is free. sides: is there a page on that side of the world?"""
    free = around[1:-1, 1:-1]
    outside = np.stack([around[0, 1:-1], around[1:-1, -1], around[-1, 1:-1], around[1:-1, 0]])
    links = rims(free) & outside & np.array(sides, bool)[:, None]
    count = int(free.sum())
    if not count:
        return None
    if count == free.size and links.all():
        return TILE.pack(VERSION, OPEN, count, 0, 0)
    bits = lambda a, size: np.packbits(a.ravel(), bitorder="little").tobytes().ljust(size, b"\0")
    return TILE.pack(VERSION, GROUND, count, 0, 0) + bits(free, FREE_BYTES) + bits(links, EDGE_BYTES)


def unpack(data):
    """(kind, free cells, links over the four sides) of a section, None for a page without one."""
    if data is None:
        return ABSENT, np.zeros((CELLS, CELLS), bool), np.zeros((4, CELLS), bool)
    version, kind, count, covers, storeys = TILE.unpack_from(data)
    if version != VERSION or kind not in (OPEN, GROUND) or storeys or len(data) != TILE.size + (kind == GROUND) * (FREE_BYTES + EDGE_BYTES + 6 * covers):
        raise ValueError("ai tile: version, kind or size")
    if kind == OPEN:
        return kind, np.ones((CELLS, CELLS), bool), np.ones((4, CELLS), bool)
    take = lambda at, size, shape: np.unpackbits(np.frombuffer(data, np.uint8, size, at), bitorder="little")[:math.prod(shape)].reshape(shape).astype(bool)
    free, links = take(TILE.size, FREE_BYTES, (CELLS, CELLS)), take(TILE.size + FREE_BYTES, EDGE_BYTES, (4, CELLS))
    if free.sum() != count or (links & ~rims(free)).any():
        raise ValueError("ai tile: cells and links do not fit")
    return kind, free, links


def regions(free):
    """(region number of each cell, [(centre cell, cells)]): the largest first, of equal ones the one with the lowest cell."""
    label, count = ndimage.label(free)
    label = label.ravel()
    sizes = np.bincount(label, minlength=count + 1)[1:]
    first = np.full(count + 1, label.size)
    np.minimum.at(first, label, np.arange(label.size))
    order = np.lexsort((first[1:], -sizes))[:NO_REGION]
    number = np.full(count + 1, NO_REGION, np.uint8)
    number[order + 1] = np.arange(len(order))
    found = []
    for k in order:
        at = np.flatnonzero(label == k + 1)
        x, z, n = at // CELLS, at % CELLS, len(at)
        off = (x * n - x.sum()) ** 2 + (z * n - z.sum()) ** 2
        found.append((int(at[off.argmin()]), n))
    return number[label].reshape(CELLS, CELLS), found


@functools.lru_cache(1)
def summary_of_open():
    return OPEN, CELLS * CELLS, regions(np.ones((CELLS, CELLS), bool))[1], np.zeros((4, CELLS), np.uint8)


def summary(data):
    """What the tile graph needs of a page: (kind, free cells, regions, region number at each link over the rim)."""
    kind, free, links = unpack(data)
    if kind == OPEN:
        return summary_of_open()
    number, found = regions(free) if kind != ABSENT else (np.full(free.shape, NO_REGION, np.uint8), [])
    return kind, int(free.sum()), found, np.where(links, rims(number), NO_REGION).astype(np.uint8)


def read_section(f, entry):
    """The unpacked section ai_tile of a page in an open pack, None when it has none."""
    f.seek(int(entry["offset"]))
    head = f.read(min(F.ALIGN, int(entry["bytes"])))
    for i in range(F.PAGE_HEADER.unpack_from(head)[2]):
        kind, _, codec, stride, at, stored, raw, _, crc, _ = F.SECTION.unpack_from(head, F.PAGE_HEADER.size + i * F.SECTION.size)
        if kind == F.KIND["ai_tile"]:
            f.seek(int(entry["offset"]) + at)
            data = f.read(stored)
            if zlib.crc32(data) != crc:
                raise ValueError("ai tile: checksum mismatch")
            return F.unpack_section(codec, stride, raw, data)
    return None


def read_pack(path, entries):
    with open(path, "rb") as f:
        return [summary(read_section(f, e)) for e in entries]


def rim_cell(side, along):
    return (along, along * CELLS + CELLS - 1, (CELLS - 1) * CELLS + along, along * CELLS)[side]


def crossings(a, b):
    """[(region here, region there, place along the side)]: for each pair that touches, the middle of its longest gap."""
    key = np.where((a != NO_REGION) & (b != NO_REGION), a.astype(int) * 256 + b, -1)
    start = np.r_[0, np.flatnonzero(np.diff(key)) + 1]
    best = {}
    for s, e in zip(start.tolist(), [*start[1:].tolist(), CELLS]):
        k = int(key[s])
        if k >= 0 and (k not in best or e - s > best[k][1] - best[k][0]):
            best[k] = s, e
    return [(k >> 8, k & 255, (s + e - 1) // 2) for k, (s, e) in best.items()]


def cost(points):
    """Length of a line through cells (x, z over both pages), in 0.1 m."""
    steps = [math.sqrt((c - a) ** 2 + (d - b) ** 2) for (a, b), (c, d) in zip(points, points[1:])]
    return int(math.floor(((steps[0] + steps[1]) + steps[2]) * 1280 / CELLS + 0.5))


def graph(pages_x, pages_z, pages):
    """The tables ai_tiles, ai_regions and ai_edges. pages: summaries by z, then x."""
    tiles = np.zeros(len(pages) + 1, TILE_ENTRY)
    tiles["first_region"][1:] = np.cumsum([len(p[2]) for p in pages])
    tiles["kind"][:-1], tiles["free_cells"][:-1] = [p[0] for p in pages], [p[1] for p in pages]
    first = tiles["first_region"].tolist()
    out = [[] for _ in range(first[-1])]
    for i, (_, _, mine, rim) in enumerate(pages):
        for side, j in ((2, i + 1 if (i + 1) % pages_x else None), (1, i + pages_x if i + pages_x < len(pages) else None)):
            if j is None or not mine or not pages[j][2]:
                continue
            there = pages[j]
            for a, b, along in crossings(rim[side], there[3][(side + 2) & 3]):
                here_cell, there_cell = rim_cell(side, along), rim_cell((side + 2) & 3, along)
                put = lambda cell, other: (cell // CELLS + (CELLS if other and side == 2 else 0), cell % CELLS + (CELLS if other and side == 1 else 0))
                c = cost([put(mine[a][0], 0), put(here_cell, 0), put(there_cell, 1), put(there[2][b][0], 1)])
                out[first[i] + a].append((first[j] + b, here_cell, c))
                out[first[j] + b].append((first[i] + a, there_cell, c))
    found = np.zeros(len(out) + 1, REGION)
    found["first_edge"][1:] = np.cumsum([len(e) for e in out])
    if out:
        found["centre"][:-1], found["cells"][:-1] = zip(*[r for p in pages for r in p[2]])
    edges = np.array([e for region in out for e in sorted(region)], EDGE)
    return tiles, found, edges


def coarse_heights(source, x0, z0, count_x, count_z):
    """(lowest, unit, u16 [x, z]) every 16 m from world (x0, z0) on; the lowest and the unit are those of the whole source."""
    low = math.floor(source.heights.min())
    unit = 1 / 64
    while (float(source.heights.max()) - low) / unit > 65534:
        unit *= 2
    ix = np.clip((x0 - source.x0 + np.arange(count_x) * HEIGHT_STEP) // source.step, 0, source.heights.shape[0] - 1)
    iz = np.clip((z0 - source.z0 + np.arange(count_z) * HEIGHT_STEP) // source.step, 0, source.heights.shape[1] - 1)
    rows = np.stack([np.asarray(source.heights[i])[iz] for i in ix]).astype(np.float64)
    return low, unit, np.floor((np.round(rows * 1024) / 1024 - low) / unit + 0.5).astype("<u2")


def tables(source, window, limit, pages):
    """The five index tables."""
    x0, z0, nx, nz = window
    count_x, count_z = nx * PAGE // HEIGHT_STEP + 1, nz * PAGE // HEIGHT_STEP + 1
    low, unit, heights = coarse_heights(source, x0 * PAGE, z0 * PAGE, count_x, count_z)
    info = INFO.pack(VERSION, CELLS, HEIGHT_STEP, count_x, count_z, low, unit, limit)
    return [(name, size, data) for name, size, data in zip(
        TABLES, (INFO.size, TILE_ENTRY.itemsize, REGION.itemsize, EDGE.itemsize, 2), (info, *(a.tobytes() for a in graph(nx, nz, pages)), heights.tobytes()))]


def check_page(data, heights, quads, step, limit):
    """What is wrong with the tile of a page whose own heights are given; its links over the rim go to check_graph."""
    _, free, _ = unpack(data)
    return [] if np.array_equal(free, walkable(heights, 0, quads, step, limit, 0)) else ["AI cells do not follow from the heights"]


def check_graph(tables, pages_x, pages_z, pages):
    """pages: summaries by z, then x. Links that only one side has, and tables that do not follow from the tiles."""
    bad = []
    for i, p in enumerate(pages):
        for side, j in ((2, i + 1 if (i + 1) % pages_x else None), (1, i + pages_x if i + pages_x < len(pages) else None)):
            # a part without a number (more than 255 in a tile) cannot be told from no link here; test_ai.cpp compares the links themselves
            if j is not None and len(p[2]) < NO_REGION and len(pages[j][2]) < NO_REGION and \
                    not np.array_equal(p[3][side] == NO_REGION, pages[j][3][(side + 2) & 3] == NO_REGION):
                bad.append(f"! worldcook: AI links between page {i} and page {j} differ")
    for name, table in zip(TABLES[1:4], graph(pages_x, pages_z, pages)):
        if tables[name] != table.tobytes():
            bad.append(f"! worldcook: table {name} does not follow from the tiles")
    return bad
