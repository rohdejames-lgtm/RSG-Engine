"""Makes a cooked world a level of the game: a level pack (docs/spawn_overlays.md) with a coarse AI map.

  python levelpack.py make   WORLD.json COOKED PACK --name LEVEL [--start X Z] [--node 8] [--graph 512]
                             [--offset X Y Z] [--link LEVEL X Y Z] [--global-rect X0 Y0 X1 Y1] [--title TEXT] [--grass DIR]
  python levelpack.py verify WORLD.json PACK       reads the pack back and compares it with the heights
  python levelpack.py install|remove PACK GAMEDATA copies the pack's files in, or deletes exactly those files

COOKED holds world.wmi. --grass is the level folder whose grass files (level.details, build_details.dds) the pack takes. Level metres are world metres. Nothing of the game is changed: PACK\\gamedata holds only new files.
The AI map is one node per --node metres, all neighbours joined: enough to run the level, not to lead people on foot.
"""
import argparse, hashlib, json, shutil, struct, sys
from pathlib import Path

import numpy as np

import formats as F
from source import Source

SEED = Path(__file__).parent / "level_seed"  # a 64 m test level: shaders, sun light, one sector
GRASS = ("level.details", "build_details.dds")  # the engine draws the grass of a paged world from these two
GRASS_FROM = (Path(__file__).resolve().parents[4] / "engine-snapshot/RSG-Streaming-Prototype/live-junction-game"
              / "gamedata/levels/wm01_supply_road")
NO_LINK = (1 << 26) - 1
NODE = np.dtype([("links", "u1", 13), ("high", "<u2"), ("low", "<u2"), ("plane", "<u2"), ("xz", "<u4"), ("y", "<u2")])
VERT = np.dtype([("lpos", "<f4", 3), ("gpos", "<f4", 3), ("level", "u1"), ("node", "u1", 3), ("types", "u1", 4),
                 ("edges_at", "<u4"), ("points_at", "<u4"), ("edges", "u1"), ("points", "u1")])
EDGE = np.dtype([("to", "<u2"), ("dist", "<f4")])
POINT = np.dtype([("pos", "<f4", 3), ("node", "<u4"), ("dist", "<f4")])
CROSS = np.dtype([("vertex", "<u2"), ("dist", "<f4")])
AI_HEADER, CROSS_HEADER = struct.Struct("<IIff6f16s"), struct.Struct("<IIII16s16s")
LEVEL_ID = 1  # inside the pack only; the game takes the id of game.ltx


def guid(*parts):
    h = hashlib.sha256()
    for p in parts:
        h.update(p if isinstance(p, bytes) else str(p).encode())
    return h.digest()[:16]


def chunk(i, data):
    return struct.pack("<II", i, len(data)) + data


def chunks(data):
    at = 0
    while at < len(data):
        i, n = struct.unpack_from("<II", data, at)
        assert at + 8 + n <= len(data), "chunk leaves the file"
        yield i, data[at + 8:at + 8 + n]
        at += 8 + n


def pack_plane(nx, ny, nz):
    """pvCompress of xrCore/_compressed_normal.cpp for arrays of upward normals (ny > 0)."""
    sign = (nx < 0) * 0x8000 | (nz < 0) * 0x2000
    w = 126.0 / (np.abs(nx) + ny + np.abs(nz))
    x, y = np.floor(np.abs(nx) * w).astype(np.int64), np.floor(ny * w).astype(np.int64)
    over = x >= 64
    return (sign | np.where(over, 127 - x, x) << 7 | np.where(over, 127 - y, y)).astype(np.uint16)


def heights_at(source, x, z):
    """Heights the cooker uses, on the grid x by z."""
    ix, iz = (np.asarray(v) - o for v, o in ((x, source.x0), (z, source.z0)))
    assert not (ix % source.step).any() and not (iz % source.step).any(), "node grid is off the height samples"
    part = source.heights[np.ix_(ix // source.step, iz // source.step)]
    assert np.isfinite(part).all(), "a height is not a number"
    return (np.round(part.astype(np.float64) * 1024) / 1024).astype(np.float32)


def read_cooked(path):
    h = F.INDEX_HEADER.unpack_from(Path(path).read_bytes())
    assert h[0] == b"WMWORLD1" and h[1] == F.VERSION, "world.wmi has another version"
    return dict(size=h[6], window=h[10:14], source=h[14:18], identity=h[24])


def node_grid(source, cooked, cell):
    """First node centre and counts: whole cells inside both the cooked pages and the heights."""
    x0, z0, nx, nz = (v * cooked["size"] for v in cooked["window"])
    x1, z1 = x0 + nx, z0 + nz
    x0, z0 = (-(-max(a, b) // cell) * cell for a, b in ((x0, source.x0), (z0, source.z0)))
    x1, z1 = (min(a, b) // cell * cell for a, b in ((x1, source.x1), (z1, source.z1)))
    return x0, z0, (x1 - x0) // cell, (z1 - z0) // cell


def make_ai(source, x0, z0, nx, nz, cell):
    """level.ai of version 13 without its GUID, and the ground height of every node."""
    half = cell // 2
    rim_x, rim_z = x0 + half * np.arange(2 * nx + 1), z0 + half * np.arange(2 * nz + 1)
    field = heights_at(source, rim_x, rim_z)
    ground = field[1::2, 1::2]
    low, high = float(np.floor(ground.min())), float(np.ceil(ground.max()) + 1)
    nodes = np.zeros((nx, nz), NODE)
    slope_x = (field[2::2, 1::2] - field[:-2:2, 1::2]).astype(np.float64) / cell
    slope_z = (field[1::2, 2::2] - field[1::2, :-2:2]).astype(np.float64) / cell
    nodes["plane"] = pack_plane(-slope_x, np.ones_like(slope_x), -slope_z)
    nodes["y"] = np.round((ground.astype(np.float64) - low) / (high - low) * 65535)
    nodes["high"] = nodes["low"] = 0xFFFF
    number = np.arange(nx * nz, dtype=np.uint64).reshape(nx, nz)
    nodes["xz"] = number  # row by row along z, as the engine sorts them
    around = np.full((nx + 2, nz + 2), NO_LINK, np.uint64)
    around[1:-1, 1:-1] = number
    k = np.uint64
    left, forward, right, back = around[:-2, 1:-1], around[1:-1, 2:], around[2:, 1:-1], around[1:-1, :-2]
    first = (left | forward << k(26) | (right & k(0xFFF)) << k(52)).astype("<u8")
    last = (right >> k(12) | back << k(14)).astype("<u8")
    nodes["links"][..., :8] = first[..., None].view(np.uint8)
    nodes["links"][..., 8:] = last[..., None].view(np.uint8)[..., :5]
    box = (x0 + half, low, z0 + half, x0 + half + (nx - 1) * cell, high, z0 + half + (nz - 1) * cell)
    head = lambda own: AI_HEADER.pack(13, nx * nz, cell, high - low, *box, own)
    height = low + nodes["y"].astype(np.float64) / 65535 * (high - low)
    return head, nodes.tobytes(), height


def make_graph(name, x0, z0, nx, nz, cell, step, offset, height, level_guid, graph_guid, start):
    """Chunk 4 of a spawn file (version 10): a grid of travel points `step` apart and the cross table. Also the start point."""
    every = step // cell
    gx, gz = max(1, nx // every), max(1, nz // every)
    ix, iz = (np.minimum((np.arange(g) * n + n // 2) // g, n - 1) for g, n in ((gx, nx), (gz, nz)))
    place = lambda i, j: np.stack([x0 + (i + .5) * cell, height[i, j], z0 + (j + .5) * cell], -1)
    i, j = (a.ravel() for a in np.meshgrid(ix, iz, indexing="ij"))
    count, node, at = gx * gz, i * nz + j, place(i, j)
    assert count < 65535 and nx * nz < 1 << 24, "too many travel points or nodes for spawn version 10"
    a, b = (v.ravel() for v in np.meshgrid(np.arange(gx), np.arange(gz), indexing="ij"))
    edges = [[(u * gz + v) for u, v in ((p - 1, q), (p, q + 1), (p + 1, q), (p, q - 1)) if 0 <= u < gx and 0 <= v < gz]
             for p, q in zip(a, b)]
    counts = np.array([len(e) for e in edges])
    verts, table = np.zeros(count, VERT), np.zeros(counts.sum(), EDGE)
    table["to"] = np.concatenate([np.array(e, int) for e in edges])
    table["dist"] = np.linalg.norm(at[np.repeat(np.arange(count), counts)] - at[table["to"]], axis=1)
    points = np.zeros(count, POINT)
    points["pos"], points["node"] = at, node
    verts["lpos"], verts["gpos"], verts["level"] = at, at + offset, LEVEL_ID
    verts["node"] = np.stack([node >> s & 255 for s in (0, 8, 16)], 1)
    verts["edges"], verts["points"] = counts, 1
    verts["edges_at"] = VERT.itemsize * count + EDGE.itemsize * (np.cumsum(counts) - counts)
    verts["points_at"] = VERT.itemsize * count + EDGE.itemsize * counts.sum() + POINT.itemsize * np.arange(count)
    # Every node belongs to the travel point nearest along x and nearest along z
    near_x, near_z = (np.abs(np.arange(n)[:, None] - g[None]).argmin(1) for n, g in ((nx, ix), (nz, iz)))
    cross = np.zeros((nx, nz), CROSS)
    cross["vertex"] = near_x[:, None] * gz + near_z[None]
    flat = np.hypot((np.arange(nx) - ix[near_x])[:, None], (np.arange(nz) - iz[near_z])[None]) * cell
    cross["dist"] = np.hypot(flat, height - height[ix[near_x][:, None], iz[near_z][None]])
    zero = lambda s: s.encode("ascii") + b"\0"
    graph = b"".join((struct.pack("<BHII", 10, count, len(table), count), graph_guid, bytes([1]), zero(name),
                      struct.pack("<3f", *offset), bytes([LEVEL_ID]), zero("level_" + name), level_guid,
                      verts.tobytes(), table.tobytes(), points.tobytes(),
                      CROSS_HEADER.pack(CROSS_HEADER.size + cross.nbytes, 10, cross.size, count, level_guid, graph_guid), cross.tobytes()))
    return graph, at[np.hypot(at[:, 0] - start[0], at[:, 2] - start[1]).argmin()], count


def write_seed(level, y):
    """The renderer wants a level with a sector, a sun and a drawn thing. This one lies `y` metres up, under all ground."""
    def lift(data, offsets):
        data = bytearray(data)
        for at in offsets:
            struct.pack_into("<f", data, at, struct.unpack_from("<f", data, at)[0] + y)
        return bytes(data)
    out = b""
    for i, data in chunks((SEED / "level").read_bytes()):
        if i == 2:  # its texture came with another mod
            data = data.replace(b"wmkmap\\wmkmap_ground", b"detail\\detail_grnd_grass")
        if i == 3:
            data = b"".join(chunk(n, b"".join(chunk(k, lift(part, (8, 20, 32)) if k == 1 else part) for k, part in chunks(visual)))
                            for n, visual in chunks(data))
        out += chunk(i, data)
    (level / "level").write_bytes(out)
    out = b""
    for i, data in chunks((SEED / "level.geom").read_bytes()):
        if i == 9:  # one vertex buffer: count, declaration of 8-byte elements up to stream 255, number of vertices, 32 bytes each
            at = 4
            while struct.unpack_from("<H", data, at)[0] != 255:
                at += 8
            number, = struct.unpack_from("<I", data, at + 8)
            assert at + 12 + number * 32 == len(data)
            data = lift(data, range(at + 16, len(data), 32))
        out += chunk(i, data)
    (level / "level.geom").write_bytes(out)
    for f in ("level.geomx", "level.env_mod", "level.fog_vol", "level.game", "lmap#1_1.dds", "lmap#1_2.dds"):
        shutil.copyfile(SEED / f, level / f)


def write_picture(source, x0, z0, x1, z1, path, side=1024):
    """The PDA map: ground lit from the north-west, north up."""
    from PIL import Image
    take = lambda a, b, o: (o + np.round((a + (np.arange(side) + .5) * (b - a) / side - o) / source.step).astype(int) * source.step)
    x, z = take(x0, x1, source.x0), take(z0, z1, source.z0)
    h = heights_at(source, x, z).astype(np.float64)
    run = (x1 - x0) / side
    light = np.clip(.62 + (np.gradient(h, run, axis=0) - np.gradient(h, run, axis=1)) * .9, .15, 1)
    tint = np.clip((h - h.min()) / max(1, np.ptp(h)), 0, 1)[..., None]
    rgb = (light[..., None] * ((1 - tint) * (112, 122, 84) + tint * (196, 186, 160))).astype(np.uint8)
    path.parent.mkdir(parents=True, exist_ok=True)
    Image.fromarray(np.dstack([rgb, np.full((side, side), 255, np.uint8)]).transpose(1, 0, 2)[::-1].copy(), "RGBA").save(path)


def make(a):
    source, cooked, cell = Source(a.world), read_cooked(a.cooked / "world.wmi"), a.node
    if cooked["source"] != (source.x0, source.z0, source.x1, source.z1):
        raise SystemExit("levelpack: FAILED: the cooked world was made from other heights")
    if cell % (2 * source.step) or a.graph % cell:
        raise SystemExit("levelpack: FAILED: --node must be a multiple of two height steps and divide --graph")
    if a.pack.exists() and not (a.pack / "pack.json").exists() and any(a.pack.iterdir()):
        raise SystemExit("levelpack: FAILED: PACK holds something else")
    for f in GRASS:
        if not (a.grass / f).is_file():
            raise SystemExit(f"levelpack: FAILED: no {f} in {a.grass} (--grass)")
    game = a.pack / "gamedata"
    if game.exists():
        shutil.rmtree(game)
    level, configs = game / "levels" / a.name, game / "configs"
    for d in (level, game / "spawns", configs / "text" / "eng"):
        d.mkdir(parents=True)

    x0, z0, nx, nz = node_grid(source, cooked, cell)
    x1, z1 = x0 + nx * cell, z0 + nz * cell
    head, body, height = make_ai(source, x0, z0, nx, nz, cell)
    level_guid = guid("level", a.name, cooked["identity"], head(bytes(16)), body)
    graph_guid = guid("graph", level_guid, a.graph, a.offset)
    (level / "level.ai").write_bytes(head(level_guid) + body)
    start = a.start or ((x0 + x1) / 2, (z0 + z1) / 2)
    graph, spawn, points = make_graph(a.name, x0, z0, nx, nz, cell, a.graph, a.offset, height, level_guid, graph_guid, start)
    none = struct.pack("<I", 0)
    bare = chunk(0, chunk(0, bytes(2)))  # one entry without a record: the engine warns about a new level with no entries at all
    pack = [struct.pack("<I16s16sII", 10, guid("pack", graph), graph_guid, 0, 1), chunk(0, none) + chunk(1, bare) + chunk(2, b""),
            none, chunk(0, none) + chunk(1, b""), graph]  # no objects, no artefact places, no patrol paths
    (game / "spawns" / f"{a.name}.spawn").write_bytes(b"".join(chunk(i, c) for i, c in enumerate(pack)))

    low, high = float(height.min()), float(height.max())
    write_seed(level, low - 60)
    for f in GRASS:
        shutil.copyfile(a.grass / f, level / f)
    # With the pages open the engine takes only the sector from this file: two triangles under the ground
    corners = np.array([(x0, low - 60, z0), (x0, low - 60, z1), (x1, low - 60, z1), (x1, low - 60, z0)], "<f4")
    (level / "level.cform").write_bytes(struct.pack("<3I6f", 4, 4, 2, x0, low - 64, z0, x1, high + 500, z1) + corners.tobytes()
                                        + np.array([(0, 1, 2, 0), (0, 2, 3, 0)], "<u4").tobytes())
    write = lambda p, text: p.write_text(text, encoding="ascii", newline="\r\n")
    write(level / "level.rsgworld", f'[world]\nindex  = "{(a.cooked / "world.wmi").resolve()}"\noffset = 0, 0, 0\n'
                                    f'spawn  = {spawn[0]:g}, {spawn[2]:g}\n')
    write(level / "level.ltx", f"[map_usage]\nver = 1.0\n\n[level_map]\nbound_rect = {x0}, {z0}, {x1}, {z1}\n"
                               f"texture = map\\map_{a.name}\n\n[sub_level_map]\n")
    write_picture(source, x0, z0, x1, z1, game / "textures" / "map" / f"map_{a.name}.dds")
    note = f"; {a.title}. Made by tools/worldcook/levelpack.py.\n; A game started without this level cannot be loaded with it, or the other way round: start a new game.\n"
    rect = ", ".join(f"{v:g}" for v in a.global_rect)
    write(configs / f"mod_game_{a.name}.ltx",
          f"{note}![levels]\nlevel_{a.name}\n\n[level_{a.name}]\nname     = {a.name}\ncaption  = \"{a.title}\"\n"
          f"offset   = {', '.join(f'{v:.1f}' for v in a.offset)}\nweathers = [default]\nid       = auto\n\n"
          f"![level_maps_single]\n{a.name} =\n\n[{a.name}]\nglobal_rect  = {rect}\nweathers     = atmosfear\nmusic_tracks = fake_start_musics\n")
    where = lambda p: ",".join(f"{v:.2f}" for v in p)
    write(configs / f"mod_spawn_overlays_{a.name}.ltx",
          f"{note}![graph_links]\n{a.name}:{where(spawn)} = {a.link[0]}:{where(map(float, a.link[1:]))}\n")
    write(configs / "text" / "eng" / f"st_{a.name}.xml",
          '<?xml version="1.0" encoding="windows-1251"?>\n<string_table>\n' + "".join(
              f'<string id="{p}{a.name}"><text>{a.title}</text></string>\n' for p in ("", "ui_st_")) + "</string_table>\n")
    files = {p.relative_to(game).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(game.rglob("*")) if p.is_file()}
    info = dict(name=a.name, title=a.title, world=str((a.cooked / "world.wmi").resolve()), identity=cooked["identity"].hex(), node_m=cell,
                nodes=nx * nz, grid=[x0, z0, nx, nz], travel_points=points, travel_step_m=a.graph, start=[round(float(v), 3) for v in spawn],
                offset=list(a.offset), level_guid=level_guid.hex(), graph_guid=graph_guid.hex(), files=files)
    (a.pack / "pack.json").write_text(json.dumps(info, indent=1), encoding="utf-8")
    print(f"levelpack: name={a.name} nodes={nx * nz} travel_points={points} start={where(spawn)} files={len(files)} "
          f"bytes={sum(p.stat().st_size for p in game.rglob('*') if p.is_file())}")


def verify(a):
    """Reads the files the way the engine does and compares them with the heights and with each other."""
    info, source = json.loads((a.pack / "pack.json").read_text(encoding="utf-8")), Source(a.world)
    game, name, bad = a.pack / "gamedata", info["name"], []
    check = lambda ok, text: ok or bad.append(text)
    for f, want in info["files"].items():
        check((game / f).is_file() and hashlib.sha256((game / f).read_bytes()).hexdigest() == want, f"{f} is missing or changed")
    for f in GRASS:  # also for a pack whose list never had them
        check((game / "levels" / name / f).is_file(), f"no grass file {f}")
    raw = (game / "levels" / name / "level.ai").read_bytes()
    version, count, cell, factor, bx, by, bz, ex, ey, ez, own = AI_HEADER.unpack_from(raw)
    nodes = np.frombuffer(raw, NODE, count, AI_HEADER.size)
    check(version == 13 and len(raw) == AI_HEADER.size + count * 25, "level.ai length")
    row = int(np.floor((ez - bz) / cell + 1.5))
    ix, iz = nodes["xz"] // row, nodes["xz"] % row
    check(bool((np.diff(nodes["xz"].astype(np.int64)) > 0).all()), "nodes are not sorted")
    columns = int(ix.max()) + 1
    x, z = (bx + np.arange(columns) * cell).astype(int), (bz + np.arange(row) * cell).astype(int)
    y = by + nodes["y"] / 65535 * factor
    off = float(np.abs(y - heights_at(source, x, z)[ix, iz]).max())
    check(off < .02, f"a node is {off:.3f} m off the ground")
    packed = [nodes["links"][:, b].astype(np.uint64) for b in range(13)]
    for d, (dx, dz) in enumerate(((-1, 0), (0, 1), (1, 0), (0, -1))):
        at, shift = d * 26 // 8, d * 26 % 8
        link = sum(packed[at + b] << np.uint64(8 * b) for b in range(4)) >> np.uint64(shift) & np.uint64(NO_LINK)
        i, j = ix.astype(np.int64) + dx, iz.astype(np.int64) + dz
        want = np.where((i >= 0) & (i < columns) & (j >= 0) & (j < row), i * row + j, NO_LINK)
        check(bool((link.astype(np.int64) == want).all()), f"links of direction {d}")
    parts = dict(chunks((game / "spawns" / f"{name}.spawn").read_bytes()))
    g = parts[4]
    _, _, graph_guid, objects, levels = struct.unpack("<I16s16sII", parts[0])
    ver, verts, edges, points = struct.unpack_from("<BHII", g)
    check((ver, objects, levels, g[27]) == (10, 0, 1, 1) and g[11:27] == graph_guid, "graph header")
    at = 28 + len(name) + 1 + 12 + 1 + len("level_" + name) + 1
    check(g[at:at + 16] == own, "level GUID in the graph")
    v = np.frombuffer(g, VERT, verts, at + 16)
    at += 16 + v.nbytes
    e = np.frombuffer(g, EDGE, edges, at)
    at += e.nbytes + points * POINT.itemsize
    size, ver, cells, vertices, level_guid, cross_guid = CROSS_HEADER.unpack_from(g, at)
    cross = np.frombuffer(g, CROSS, cells, at + CROSS_HEADER.size)
    check(at + size == len(g) and (cells, vertices) == (count, verts) and level_guid == own and cross_guid == graph_guid, "cross table header")
    node = v["node"].astype(int) @ (1, 256, 65536)
    check(bool((cross["vertex"][node] == np.arange(verts)).all()), "a travel point's node belongs to another point")
    check(float(np.abs(v["lpos"][:, 1] - y[node]).max()) < .01, "a travel point is off its node")
    pairs = set(zip(np.repeat(np.arange(verts), v["edges"]).tolist(), e["to"].tolist()))
    check(all((q, p) in pairs for p, q in pairs) and v["edges"].sum() == edges, "one-way travel edge")
    seen, todo = {0}, [0]
    near = {}
    for p, q in pairs:
        near.setdefault(p, []).append(q)
    while todo:
        for q in near.get(todo.pop(), ()):
            if q not in seen:
                seen.add(q)
                todo.append(q)
    check(len(seen) == verts, "travel points are not all joined")
    print("\n".join(["! levelpack: " + b for b in bad] + [
        f"levelpack: verify name={name} nodes={count} travel_points={verts} edges={edges} largest_height_error_m={off:.4f} result={'FAIL' if bad else 'PASS'}"]))
    return 1 if bad else 0


def install(a):
    info = json.loads((a.pack / "pack.json").read_text(encoding="utf-8"))
    if not (a.gamedata / "configs").is_dir():
        raise SystemExit("levelpack: FAILED: GAMEDATA has no configs folder")
    for f in info["files"]:
        to = a.gamedata / f
        if a.command == "remove":
            to.unlink(missing_ok=True)
        else:
            to.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(a.pack / "gamedata" / f, to)
    if a.command == "remove":
        folder = a.gamedata / "levels" / info["name"]
        if folder.is_dir() and not any(folder.iterdir()):
            folder.rmdir()
    print(f"levelpack: {a.command} name={info['name']} files={len(info['files'])}. Saves of the other state do not load: start a new game.")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="command", required=True)
    m = sub.add_parser("make")
    m.add_argument("world")
    m.add_argument("cooked", type=Path)
    m.add_argument("pack", type=Path)
    m.add_argument("--name", required=True)
    m.add_argument("--title")
    m.add_argument("--start", type=float, nargs=2, metavar=("X", "Z"))
    m.add_argument("--node", type=int, default=8)
    m.add_argument("--graph", type=int, default=512)
    m.add_argument("--offset", type=float, nargs=3, default=(40000., 0., 40000.), metavar=("X", "Y", "Z"))
    m.add_argument("--link", nargs=4, default=("k01_darkscape", "501.00", "-2.18", "-129.84"), metavar=("LEVEL", "X", "Y", "Z"))
    m.add_argument("--global-rect", type=float, nargs=4, default=(2070, 1600, 2086, 1616), metavar=("X0", "Y0", "X1", "Y1"))
    m.add_argument("--grass", type=Path, default=GRASS_FROM, metavar="DIR")
    v = sub.add_parser("verify")
    v.add_argument("world")
    v.add_argument("pack", type=Path)
    for c in ("install", "remove"):
        s = sub.add_parser(c)
        s.add_argument("pack", type=Path)
        s.add_argument("gamedata", type=Path)
    a = p.parse_args()
    if a.command == "make":
        if not a.name.replace("_", "").isalnum() or a.name != a.name.lower():
            raise SystemExit("levelpack: FAILED: --name takes small letters, digits and _")
        a.title = a.title or a.name
        a.offset = tuple(a.offset)
    return dict(make=make, verify=verify).get(a.command, install)(a)


if __name__ == "__main__":
    sys.exit(main())
