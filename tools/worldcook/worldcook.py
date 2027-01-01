"""Cooks a heightfield world into pages the engine streams (docs/WORLD_FORMAT.md).

  python worldcook.py cook   WORLD.json OUT [--window X Z NX NZ] [--page 128] [--lods 4] [--workers N]
  python worldcook.py verify OUT                 every checksum, every section unpacked, every shared border equal

--window takes page numbers: the first page and the number of pages. OUT gets world.wmi and one .wmp per region
of 16 x 16 pages, and with "objects" in WORLD.json also assets.wmp: all models, each once (objects.py).
A second run cooks only regions whose input changed; the result is the same as a fresh cook.
"""
import argparse, hashlib, os, struct, sys, time, zlib
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

import ai as A
import formats as F
import objects as O
import page as P
import template as T
from source import Source

REGION = 16
SELF = Path(__file__).parent


def code_hash():
    """A changed cooker cooks everything again."""
    h = hashlib.sha256()
    for name in ("formats.py", "template.py", "page.py", "source.py", "objects.py", "ai.py", "worldcook.py"):
        h.update((SELF / name).read_bytes().replace(b"\r\n", b"\n"))
    return h.digest()


def region_pages(rx, rz, window):
    x0, z0, nx, nz = window
    return [(x, z) for z in range(max(rz * REGION, z0), min((rz + 1) * REGION, z0 + nz))
            for x in range(max(rx * REGION, x0), min((rx + 1) * REGION, x0 + nx))]


_source = None


def start(path):
    global _source
    _source = Source(path)


def pack_name(rx, rz):
    return f"r{rx:+04d}{rz:+04d}.wmp"


def write_pack(path, want, rx, rz, where, blobs):
    """One pack file. blobs: (PAGE_ENTRY without its place, bytes) for each page number of `where`. Returns the finished entries."""
    where = np.asarray(where, "<i4")
    entries = np.zeros(len(where), F.PAGE_ENTRY)
    at = F.PACK_HEADER.size + entries.nbytes + where.nbytes
    temporary = path.with_suffix(".tmp")
    with open(temporary, "wb") as f:
        f.write(bytes(at))
        for k, (e, data) in enumerate(blobs):
            f.write(bytes(-at % F.ALIGN))
            at += -at % F.ALIGN
            entries[k] = e
            entries[k]["offset"] = at
            f.write(data)
            at += len(data)
        head = lambda crc: F.PACK_HEADER.pack(b"WMPACK01", F.VERSION, len(where), rx, rz, crc, 0, want)
        tail = entries.tobytes() + where.tobytes()
        f.seek(0)
        f.write(head(zlib.crc32(head(0) + tail)) + tail)
    os.replace(temporary, path)
    return entries


def cook_region(job):
    """Writes one pack, or keeps it when its input hash is the same. Returns what the index needs."""
    rx, rz, window, size, lods, out, code, rows, gentle, whole = job
    s, q = _source, _source.step
    n, border = size // q, 1 << (lods - 1)
    pages = region_pages(rx, rz, window)
    x0, z0 = min(p[0] for p in pages), min(p[1] for p in pages)
    nx, nz = max(p[0] for p in pages) - x0 + 1, max(p[1] for p in pages) - z0 + 1
    field = s.field(x0 * size - border * q, z0 * size - border * q, nx * n + 1 + 2 * border, nz * n + 1 + 2 * border)
    kinds = s.quad_kinds(x0 * size, z0 * size, nx * n, nz * n)
    roads = s.roads_in(x0 * size, z0 * size, (x0 + nx) * size, (z0 + nz) * size)
    slots = {p: {k: f.read_bytes() for k, f in s.slots[p].items()} for p in pages if p in s.slots}
    h = hashlib.sha256(code)
    h.update(repr((F.VERSION, rx, rz, x0, z0, nx, nz, size, q, lods, len(s.materials), s.x0, s.z0, s.x1, s.z1)).encode())
    h.update(field.tobytes() + kinds.tobytes())
    for material, quad in roads:
        h.update(struct.pack("<I", material) + quad.tobytes())
    for p in sorted(slots):
        for k in sorted(slots[p]):
            h.update(repr((p, k, len(slots[p][k]))).encode() + slots[p][k])
    if rows is not None:
        rows = rows[np.lexsort((rows["id"], -rows["radius"], rows["x"], rows["z"]))]  # by page, the largest first
        h.update(rows.tobytes())
    if gentle is not None:
        h.update(repr(("ai", A.VERSION, gentle, whole)).encode())
    want = h.digest()
    path = Path(out) / pack_name(rx, rz)
    old = read_pack_table(path)
    if old and old[0] == want:
        try:
            tiles = A.read_pack(path, old[1]) if gentle is not None else None
            return rx, rz, want, path.stat().st_size, old[1], old[2], False, tiles
        except (ValueError, struct.error):  # a damaged tile: cook the pack again
            pass

    def blobs():
        for x, z in pages:
            i, j = (x - x0) * n, (z - z0) * n
            box = (x * size, z * size, (x + 1) * size, (z + 1) * size)
            near = [(m, c - (box[0], box[1])) for m, c in roads if c[:, 0].max() > box[0] and c[:, 0].min() < box[2]
                    and c[:, 1].max() > box[1] and c[:, 1].min() < box[3]]
            flags = F.EDGE_FILL if box[0] < s.x0 or box[1] < s.z0 or box[2] > s.x1 or box[3] > s.z1 else 0
            things = None
            if rows is not None:
                key = rows["z"].astype(np.int64) * 65536 + rows["x"]
                mine = rows[np.searchsorted(key, z * 65536 + x):np.searchsorted(key, z * 65536 + x, "right")]
                things = lambda origin: O.page_sections(mine, origin)
            ground, extra = field[i:i + n + 1 + 2 * border, j:j + n + 1 + 2 * border], slots.get((x, z), {})
            if gentle is not None:
                sides = x > whole[0], z + 1 < whole[1] + whole[3], x + 1 < whole[0] + whole[2], z > whole[1]
                tile = A.tile(A.walkable(ground, border, n, q, gentle), sides)
                extra = {**extra, "ai_tile": tile} if tile else extra
            data, far, crc, low, high, errors = P.cook(x, z, size, q, lods, ground, border, kinds[i:i + n, j:j + n], near, flags, extra, things)
            e = np.zeros(1, F.PAGE_ENTRY)
            e["bytes"], e["far_bytes"], e["header_crc"] = len(data), far, crc
            e["min_y"], e["max_y"], e["lod_error"], e["flags"] = low, high, errors, flags
            yield e[0], data
    entries = write_pack(path, want, rx, rz, pages, blobs())
    return rx, rz, want, path.stat().st_size, entries, np.array(pages, "<i4"), True, A.read_pack(path, entries) if gentle is not None else None


def read_pack_table(path, most=REGION ** 2):
    """(input hash, entries, page numbers) of a pack, or None when it is missing, damaged or cut short."""
    try:
        with open(path, "rb") as f:
            head = f.read(F.PACK_HEADER.size)
            magic, version, count, _, _, crc, _, want = F.PACK_HEADER.unpack(head)
            tail = f.read(count * (F.PAGE_ENTRY.itemsize + 8)) if magic == b"WMPACK01" and version == F.VERSION and (most is None or count <= most) else b""
        if not tail or zlib.crc32(head[:F.PACK_CRC_AT] + bytes(4) + head[F.PACK_CRC_AT + 4:] + tail) != crc:
            return None
        entries = np.frombuffer(tail, F.PAGE_ENTRY, count)
        where = np.frombuffer(tail, "<i4", 2 * count, entries.nbytes).reshape(-1, 2)
        return (want, entries, where) if path.stat().st_size == int((entries["offset"] + entries["bytes"]).max()) else None
    except (OSError, struct.error):
        return None


def write_index(out, source, window, size, lods, box, results, objects=None, page_objects=None, gentle=None):
    x0, z0, nx, nz = window
    q, n = source.step, size // source.step
    pages, packs = np.zeros(nx * nz, F.PAGE_ENTRY), np.zeros(len(results) + bool(objects), F.PACK_ENTRY)
    tiles = [None] * (nx * nz)
    for k, (rx, rz, want, size_bytes, entries, where, _, ai) in enumerate(results):
        packs[k] = (pack_name(rx, rz).encode(), size_bytes, rx, rz, np.void(want[:16]))
        at = (where[:, 1] - z0) * nx + where[:, 0] - x0
        pages[at] = entries
        pages["pack"][at] = k
        for i, t in zip(at.tolist(), ai or ()):
            tiles[i] = t
    if objects:  # the models are one more pack, the last
        packs[-1] = (F.ASSET_PACK.encode(), objects.bytes, 0, 0, np.void(objects.want[:16]))
        objects.entries["pack"] = len(results)
    materials = np.zeros(len(source.materials), F.MATERIAL)
    for m, d in zip(materials, source.materials):
        for field in F.MATERIAL.names:
            text = d[field].encode("ascii")
            assert len(text) < F.MATERIAL[field].itemsize, f"material text too long: {text}"
            m[field] = text
    lod_table, index_bytes, _ = T.lods(n, q, lods)
    nodes = T.tree(n, q)[0]
    tables = [("pages", F.PAGE_ENTRY.itemsize, pages.tobytes()), ("packs", F.PACK_ENTRY.itemsize, packs.tobytes()),
              ("materials", F.MATERIAL.itemsize, materials.tobytes()), ("lods", F.LOD.itemsize, lod_table.tobytes()),
              ("indices", 1, index_bytes), ("tris", 12, T.quad_tris(n).astype("<u4").tobytes()),
              ("nodes", F.NODE.itemsize, nodes.tobytes())]
    tables += objects.tables(page_objects) if objects else [("assets", 1, b"")]
    if gentle is not None:
        tables += A.tables(source, window, gentle, tiles)
    at = F.INDEX_HEADER.size + F.TABLE_ENTRY.size * len(tables)
    records, body = b"", []
    for name, stride, data in tables:
        pad = -at % 16
        at += pad
        records += F.TABLE_ENTRY.pack(F.TABLE[name], stride, at, len(data) // stride)
        body += [bytes(pad), data]
        at += len(data)
    identity = hashlib.sha256(b"".join([r[2] for r in results] + ([objects.want] if objects else []))).digest()[:16]
    # Heights of the whole source, so that a window has the same box as the full world.
    low, high = float(np.floor(source.heights.min())), float(np.ceil(source.heights.max()))
    head = lambda crc: F.INDEX_HEADER.pack(
        b"WMWORLD1", F.VERSION, F.INDEX_HEADER.size, at, crc, len(tables), size, n, q, lods, x0, z0, nx, nz,
        source.x0, source.z0, source.x1, source.z1, box[0], low - 256, box[1], box[2], high + 1024, box[3], identity, REGION, *[0] * 5)
    rest = records + b"".join(body)
    data = head(zlib.crc32(rest, zlib.crc32(head(0)))) + rest
    temporary = out / "world.tmp"
    temporary.write_bytes(data)
    os.replace(temporary, out / "world.wmi")
    return len(data)


def cook(a):
    begun = time.perf_counter()
    source = Source(a.world)
    size, q = a.page, source.step
    n = size // q
    if n * q != size or n & (n - 1) or not 8 <= n <= 128 or not 1 <= a.lods <= F.MAX_LODS:
        raise SystemExit("worldcook: FAILED: page size / sample step must be a power of two from 8 to 128, 1 to 4 LODs")
    box = source.check_centred(size)
    whole = (box[0] // size, box[1] // size, (box[2] - box[0]) // size, (box[3] - box[1]) // size)
    window = tuple(a.window) if a.window else whole
    if window[2] < 1 or window[3] < 1 or window[0] < whole[0] or window[1] < whole[1] or \
            window[0] + window[2] > whole[0] + whole[2] or window[1] + window[3] > whole[1] + whole[3]:
        raise SystemExit(f"worldcook: FAILED: window {window} leaves the world's pages {whole}")
    gentle = A.max_gradient(source.config, size, q)
    if gentle is not None and any("ai_tile" in s for s in source.slots.values()):
        raise SystemExit("worldcook: FAILED: the world has both \"ai\" and slot files named ai_tile")
    a.out.mkdir(parents=True, exist_ok=True)
    regions = [(rx, rz) for rz in range(window[1] // REGION, (window[1] + window[3] - 1) // REGION + 1)
               for rx in range(window[0] // REGION, (window[0] + window[2] - 1) // REGION + 1)]
    code = code_hash()
    pool = ProcessPoolExecutor(a.workers, initializer=start, initargs=(a.world,)) if a.workers > 1 else None
    if not pool:
        start(a.world)
    try:
        run = (lambda f, jobs: pool.map(f, jobs)) if pool else map
        objects = table = None
        lots = dict.fromkeys(regions)
        if source.config.get("objects"):
            objects = O.Objects(source)
            objects.cook(a.out, size, code, run)
            table, rows = objects.page_table(*window)
            order = np.lexsort((rows["x"] // REGION, rows["z"] // REGION))
            rows = rows[order]
            key = (rows["z"] // REGION).astype(np.int64) * 65536 + rows["x"] // REGION
            lots = {(rx, rz): rows[np.searchsorted(key, rz * 65536 + rx):np.searchsorted(key, rz * 65536 + rx, "right")] for rx, rz in regions}
        results = list(run(cook_region, ((rx, rz, window, size, a.lods, str(a.out), code, lots[rx, rz], gentle, whole) for rx, rz in regions)))
    finally:
        if pool:
            pool.shutdown()
    index = write_index(a.out, source, window, size, a.lods, box, results, objects, table, gentle)
    known = {pack_name(*r) for r in regions}
    stale = [f for f in a.out.glob("r*.wmp") if f.name not in known]
    for f in stale:  # packs of an earlier, larger window of this same output
        f.unlink()
    total = sum(r[3] for r in results)
    count = window[2] * window[3]
    used = sum(int(r[4]["bytes"].sum()) for r in results)
    print(f"worldcook: pages={count} packs={len(results)} cooked={sum(r[6] for r in results)} kept={sum(not r[6] for r in results)} "
          f"removed={len(stale)} bytes={total + index} per_page={used // count} far_per_page={sum(int(r[4]['far_bytes'].sum()) for r in results) // count} "
          f"largest={max(int(r[4]['bytes'].max()) for r in results)} index={index} seconds={time.perf_counter() - begun:.1f}")
    if gentle is not None:
        t = read_tables(a.out)[1]
        tiles = np.frombuffer(t["ai_tiles"], A.TILE_ENTRY)[:-1]
        print(f"ai: open={int((tiles['kind'] == A.OPEN).sum())} ground={int((tiles['kind'] == A.GROUND).sum())} absent={int((tiles['kind'] == A.ABSENT).sum())} "
              f"free={tiles['free_cells'].mean() / A.CELLS ** 2:.4f} regions={len(t['ai_regions']) // A.REGION.itemsize - 1} "
              f"edges={len(t['ai_edges']) // A.EDGE.itemsize} index_bytes={sum(len(t[k]) for k in A.TABLES)}")
    if objects:
        memory = table["solid_tris"] * 16.0 + table["solid_vertices"] * 12.0 + np.maximum(table["solid_tris"].astype(float) - 1, 0) * 32
        worst = int(memory.argmax())
        outside = len(objects.rows) - int(table["count"].sum())
        print(f"objects: placements={len(objects.rows)} cooked={int(table['count'].sum())} outside={outside} no_model={objects.no_model} "
              f"models={len(objects.names)} assets={'kept' if objects.kept else 'cooked'} asset_bytes={objects.bytes} "
              f"most_in_page={int(table['count'].max())} solid_tris={int(table['solid_tris'].sum(dtype=np.int64))} "
              f"collision_memory_per_page={int(memory.mean())} worst={int(memory[worst])} at={window[0] + worst % window[2]},{window[1] + worst // window[2]}")


def read_tables(out):
    """(header, {table name: bytes}); kinds this cooker does not know are skipped."""
    data = (out / "world.wmi").read_bytes()
    h = F.INDEX_HEADER.unpack_from(data)
    if h[0] != b"WMWORLD1" or h[1] != F.VERSION or h[3] != len(data) or F.crc_zeroed(data, F.INDEX_CRC_AT) != h[4]:
        raise ValueError("world.wmi: checksum, version or length mismatch")
    names = {v: k for k, v in F.TABLE.items()}
    tables = {}
    for i in range(h[5]):
        kind, stride, at, count = F.TABLE_ENTRY.unpack_from(data, F.INDEX_HEADER.size + i * F.TABLE_ENTRY.size)
        tables[names.get(kind, kind)] = data[at:at + stride * count]
    return h, tables


def read_index(out):
    h, tables = read_tables(out)
    return h, np.frombuffer(tables["pages"], F.PAGE_ENTRY), np.frombuffer(tables["packs"], F.PACK_ENTRY)


def read_page(data, x, z, entry, only=None):
    """{(kind, lod): bytes} with every checksum checked. only: these kinds, when just the far part was read."""
    h = F.PAGE_HEADER.unpack_from(data)
    end = F.PAGE_HEADER.size + h[2] * F.SECTION.size
    if h[0] != 0x47504D57 or h[1] != F.VERSION or h[3:5] != (x, z) or F.crc_zeroed(data[:end], F.PAGE_CRC_AT) != h[-1] or h[-1] != entry["header_crc"]:
        raise ValueError("header checksum mismatch")
    out = {}
    for i in range(h[2]):
        kind, lod, codec, stride, at, stored, raw, _, crc, _ = F.SECTION.unpack_from(data, F.PAGE_HEADER.size + i * F.SECTION.size)
        if only is not None and kind not in only:
            continue
        part = data[at:at + stored]
        if len(part) != stored or zlib.crc32(part) != crc:
            raise ValueError(f"section {kind} lod {lod}: checksum mismatch")
        out[kind, lod] = F.unpack_section(codec, stride, raw, part)
    return h, out


def verify_pack(job):
    out, name, pages, n, info, step, gentle = job
    bad, rims, tiles = [], [], []
    with open(Path(out) / name, "rb") as f:
        for x, z, entry, things in pages:
            f.seek(int(entry["offset"]))
            try:
                h, parts = read_page(f.read(int(entry["bytes"])), x, z, entry)
            except (ValueError, struct.error) as e:
                bad.append(f"! worldcook: page {x},{z} in {name} rejected: {e}")
                continue
            y = np.frombuffer(parts[F.KIND["heights"], 0], "<f4").reshape(n + 1, n + 1).astype(np.float64) + h[6]
            fine = np.frombuffer(parts[F.KIND["terrain_vb"], 0], F.VERTEX)["pos"][:(n + 1) ** 2, 1] + float(h[6])
            if not np.array_equal(fine, y.ravel()):
                bad.append(f"! worldcook: page {x},{z}: drawn and solid ground differ")
            if things is not None:
                bad += [f"! worldcook: page {x},{z}: {text}" for text in O.check_page(parts, h, things, info)]
            rims.append((x, z, y[0].copy(), y[-1].copy(), y[:, 0].copy(), y[:, -1].copy()))
            if gentle is not None:
                try:
                    tile = parts.get((F.KIND["ai_tile"], 0))
                    bad += [f"! worldcook: page {x},{z}: {text}" for text in A.check_page(tile, y, n, step, gentle)]
                    tiles.append((x, z, A.summary(tile)))
                except (ValueError, struct.error) as e:
                    bad.append(f"! worldcook: page {x},{z}: {e}")
    return bad, rims, tiles


def verify_assets(job):
    out, first, entries, info, draw, solid = job
    bad = []
    with open(Path(out) / F.ASSET_PACK, "rb") as f:
        for k, (e, r) in enumerate(zip(entries, info), first):
            f.seek(int(e["offset"]))
            try:
                parts = read_page(f.read(int(e["bytes"])), k, F.ASSET_Z, e)[1]
                bad += [f"! worldcook: model {k}: {text}" for text in O.check_asset(parts, r, draw, solid)]
            except (ValueError, struct.error) as error:
                bad.append(f"! worldcook: model {k} rejected: {error}")
    return bad, [], []


def verify(a):
    begun = time.perf_counter()
    h, tables = read_tables(a.out)
    pages, packs = np.frombuffer(tables["pages"], F.PAGE_ENTRY), np.frombuffer(tables["packs"], F.PACK_ENTRY)
    info = np.frombuffer(tables.get("asset_info", b""), F.ASSET)
    things = np.frombuffer(tables["page_objects"], F.PAGE_OBJECTS) if len(info) else None
    n, (x0, z0, nx, nz) = h[7], h[10:14]
    gentle = A.INFO.unpack(tables["ai_info"])[7] if "ai_info" in tables else None
    jobs = [[] for _ in packs]
    for i, e in enumerate(pages):
        if e["bytes"]:
            jobs[e["pack"]].append((x0 + i % nx, z0 + i // nx, e, None if things is None else things[i]))
    jobs = [(str(a.out), p["name"].decode(), j, n, info, h[8], gentle) for p, j in zip(packs, jobs) if j]
    models = np.frombuffer(tables.get("asset_pages", b""), F.PAGE_ENTRY)
    lots = [(str(a.out), k, models[k:k + 64], info[k:k + 64], len(tables["asset_materials"]) // F.ASSET_MATERIAL.itemsize,
             len(tables["game_materials"]) // F.GAME_MATERIAL.itemsize) for k in range(0, len(models), 64)]
    if a.workers == 1 or len(jobs) + len(lots) == 1:
        results = [*map(verify_pack, jobs), *map(verify_assets, lots)]
    else:
        with ProcessPoolExecutor(min(a.workers, len(jobs) + len(lots))) as pool:
            results = [*pool.map(verify_pack, jobs), *pool.map(verify_assets, lots)]
    bad = [line for r in results for line in r[0]]
    rims = {(r[0], r[1]): r[2:] for part in results for r in part[1]}
    borders = 0
    for (x, z), (_, east, _, north) in rims.items():
        for other, mine, side in (((x + 1, z), east, 0), ((x, z + 1), north, 2)):
            if other in rims:
                borders += 1
                if not np.array_equal(mine, rims[other][side]):
                    bad.append(f"! worldcook: border of {x},{z} and {other[0]},{other[1]} differs")
    if gentle is not None:
        found = {(x, z): t for r in results for x, z, t in r[2]}
        if len(found) == nx * nz:
            bad += A.check_graph(tables, nx, nz, [found[x0 + i % nx, z0 + i // nx] for i in range(nx * nz)])
        else:
            bad.append(f"! worldcook: AI tiles of {nx * nz - len(found)} pages not read, the tile graph was not checked")
    print("\n".join(bad[:20] + [f"worldcook: verify pages={len(rims)} borders={borders} models={len(models)} errors={len(bad)} "
                                f"seconds={time.perf_counter() - begun:.1f} result={'FAIL' if bad else 'PASS'}"]))
    return 1 if bad else 0


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="command", required=True)
    c = sub.add_parser("cook")
    c.add_argument("world")
    c.add_argument("out", type=Path)
    c.add_argument("--window", type=int, nargs=4, metavar=("X", "Z", "NX", "NZ"))
    c.add_argument("--page", type=int, default=128)
    c.add_argument("--lods", type=int, default=4)
    v = sub.add_parser("verify")
    v.add_argument("out", type=Path)
    for s in (c, v):
        s.add_argument("--workers", type=int, default=max(1, min(24, (os.cpu_count() or 2) - 4)))
    a = p.parse_args()
    return cook(a) if a.command == "cook" else verify(a)


if __name__ == "__main__":
    sys.exit(main())
