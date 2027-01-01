"""Binary records of the paged world, version 1. The C++ side is src/xrEngine/world/world_format.h; keep both equal."""
import ctypes, struct, sys, zlib
from pathlib import Path

import numpy as np

VERSION = 1
HALF_SIZE_LIMIT = 16384
MAX_LODS = 4
TREE_UNIT = 64  # steps per metre
RAW, LZO, LZO_PLANES = 0, 1, 2
ALIGN = 4096
EDGE_FILL = 1

KIND = dict(terrain_vb=1, terrain_ib=2, terrain_ranges=3, overlay_vb=4, overlay_ranges=5, heights=6, tree_spans=7,
            tri_materials=8, mesh_verts=16, mesh_tris=17, mesh_nodes=18, instances=19, ai_tile=20, grass=21, sectors=22,
            occluders=23, sound_occluders=24, sound_static=25, particles=26, fog_volumes=27, lights=28, graph_points=29,
            spawns=30, instance_fit=31, instance_nodes=32, asset_vb=33, asset_ib=34, asset_ranges=35)
SLOT_STRIDE = {"mesh_verts": 12, "mesh_tris": 16, "mesh_nodes": 32, "instances": 48}  # other slots are opaque bytes
TABLE = dict(pages=1, packs=2, materials=3, lods=4, indices=5, tris=6, nodes=7, assets=8, asset_pages=9, asset_info=10, asset_materials=11,
             game_materials=12, page_objects=13, ai_info=14, ai_tiles=15, ai_regions=16, ai_edges=17, ai_heights=18)  # 14 to 18: ai.py
IS_ASSET, ASSET_Z, ASSET_PACK = 2, -2147483648, "assets.wmp"  # a model is stored like a page: x = its number, z = ASSET_Z
FITTED, SOLID, POST, CLASS_SHIFT = 1, 2, 4, 8  # Instance.flags: bits 0 to 2, and the class of placements.py from bit 8 on
ID_BITS, REGIONS = 27, 32  # Instance.id = region number << 27 | row

INDEX_HEADER = struct.Struct("<8sIIQII4I2i2I4i6f16sI5I")
TABLE_ENTRY = struct.Struct("<IIQQ")
PACK_HEADER = struct.Struct("<8sIIiiII32s")
PAGE_HEADER = struct.Struct("<IHH2i3iII2ff3fI")
SECTION = struct.Struct("<HHHHIIIIII")
PAGE_ENTRY = np.dtype([("offset", "<u8"), ("pack", "<u4"), ("bytes", "<u4"), ("far_bytes", "<u4"), ("header_crc", "<u4"),
                       ("min_y", "<f4"), ("max_y", "<f4"), ("lod_error", "<f4", 3), ("flags", "<u4")])
PACK_ENTRY = np.dtype([("name", "S32"), ("bytes", "<u8"), ("region_x", "<i4"), ("region_z", "<i4"), ("input_hash", "V16")])
MATERIAL = np.dtype([("name", "S24"), ("game_material", "S56"), ("texture", "S56"), ("detail", "S56")])
LOD = np.dtype([(n, "<u4") for n in ("step", "grid_vertices", "vertices", "first_index", "grid_indices", "skirt_indices",
                                     "index_bytes", "byte_offset")])
VERTEX = np.dtype([("pos", "<f4", 3), ("normal", "<u4"), ("tangent", "<u4"), ("binormal", "<u4"), ("color", "<u4"), ("uv", "<i2", 2)])
NODE = np.dtype([("center", "<f4", 3), ("extents", "<f4", 3), ("link", "<u4", 2)])
SPAN = np.dtype([("low", "<u2"), ("high", "<u2")])
DRAW_RANGE = np.dtype([("material", "<u4"), ("first", "<u4"), ("count", "<u4"), ("skirt_count", "<u4")])
TRI = np.dtype([("verts", "<u4", 3), ("data", "<u4")])
INSTANCE = np.dtype([("asset", "<u4"), ("flags", "<u4"), ("pos", "<f4", 3), ("rot", "<f4", 4), ("scale", "<f4"), ("material_set", "<u4"), ("id", "<u4")])
FIT = np.dtype([("instance", "<u4"), ("matrix", "<f4", 9)])
ASSET = np.dtype([("low", "<f4", 3), ("high", "<f4", 3), ("vertices", "<u4"), ("indices", "<u4"), ("solid_vertices", "<u4"), ("solid_tris", "<u4"),
                  ("uses", "<u4"), ("flags", "<u4"), ("reserved", "<u4", 4)])  # flags: POST
ASSET_MATERIAL = np.dtype([("shader", "S56"), ("compiler", "S24"), ("texture", "S108"), ("flags", "<u4")])  # flags: 1 = two-sided
GAME_MATERIAL = np.dtype([("name", "S56"), ("flags", "<u4"), ("reserved", "<u4")])  # name: a number is the id in gamemtl.xr; flags: 1 no shadow, 2 no wallmark
PAGE_OBJECTS = np.dtype([("low", "<f4", 3), ("high", "<f4", 3), ("count", "<u4"), ("solid", "<u4"), ("solid_vertices", "<u4"), ("solid_tris", "<u4"),
                         ("draw_tris", "<u4"), ("reserved", "<u4")])
assert (TRI.itemsize, INSTANCE.itemsize, FIT.itemsize, ASSET.itemsize, ASSET_MATERIAL.itemsize, GAME_MATERIAL.itemsize, PAGE_OBJECTS.itemsize) == (16, 48, 40, 64, 192, 64, 48)
assert (INDEX_HEADER.size, PACK_HEADER.size, PAGE_HEADER.size, SECTION.size) == (144, 64, 64, 32)
assert (PAGE_ENTRY.itemsize, PACK_ENTRY.itemsize, MATERIAL.itemsize, VERTEX.itemsize, NODE.itemsize) == (48, 64, 192, 32, 32)

_lib = None


def lzo():
    global _lib
    if _lib is None:
        path = Path(__file__).parent / "_build" / ("worldcook_lzo.dll" if sys.platform == "win32" else "worldcook_lzo.so")
        if not path.exists():
            raise SystemExit(f"worldcook: {path} is missing; run native/build.cmd (Windows) or native/build.sh (Linux)")
        _lib = ctypes.CDLL(str(path))
        _lib.cook_compress.restype = _lib.cook_decompress.restype = ctypes.c_size_t
        _lib.cook_compress.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t]
        _lib.cook_decompress.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t]
    return _lib


def compress(data):
    room = ctypes.create_string_buffer(len(data) + len(data) // 16 + 67)
    size = lzo().cook_compress(room, data, len(data))
    if not size:
        raise RuntimeError("LZO compression failed")
    return room.raw[:size]


def decompress(data, size):
    room = ctypes.create_string_buffer(size)
    if lzo().cook_decompress(room, size, data, len(data)) != size:
        raise ValueError("decompression failed")
    return room.raw


def pack_section(data, stride):
    """(codec, stored bytes): the smallest of raw, LZO and byte planes + LZO."""
    if not data:
        return RAW, b""
    best = (RAW, data)
    tries = [(LZO, data)]
    if stride > 1:
        tries.append((LZO_PLANES, np.frombuffer(data, np.uint8).reshape(-1, stride).T.tobytes()))
    for codec, source in tries:
        out = compress(source)
        if len(out) < len(best[1]) * 0.97:
            best = codec, out
    return best


def unpack_section(codec, stride, raw, stored):
    if codec == RAW:
        return stored
    if codec not in (LZO, LZO_PLANES):
        raise ValueError("unknown codec")
    data = decompress(stored, raw)
    return data if codec == LZO else np.frombuffer(data, np.uint8).reshape(stride, -1).T.tobytes()


def crc_zeroed(data, at):
    """CRC-32 of data with the 4 bytes at `at` taken as zero."""
    return zlib.crc32(memoryview(data)[at + 4:], zlib.crc32(b"\0\0\0\0", zlib.crc32(memoryview(data)[:at])))


INDEX_CRC_AT, PACK_CRC_AT, PAGE_CRC_AT = 24, 24, 60
