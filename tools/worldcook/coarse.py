"""The coarse ground of a cooked world that is always in memory (docs/WORLD_FORMAT.md section 5, point 11).

  python coarse.py WORLD.json OUT [--step 32]     OUT holds world.wmi; writes OUT/world.wmh

Header 48 bytes: "RSGWMH1\\0", world id of the index, first post x z, step, posts in x and z, CRC-32 of what follows.
Then float32 post heights, float32 highest ground of each cell, uint8 material of each cell; rows run along x. World metres.
"""
import argparse, os, struct, zlib
from pathlib import Path

import numpy as np

import formats as F
from source import Source


def main():
    a = argparse.ArgumentParser()
    a.add_argument("world")
    a.add_argument("out")
    a.add_argument("--step", type=int, default=32)
    a = a.parse_args()
    s, out = Source(a.world), Path(a.out)
    with open(out / "world.wmi", "rb") as f:
        h = F.INDEX_HEADER.unpack(f.read(F.INDEX_HEADER.size))
    size, min_x, min_z, pages_x, pages_z, world_id = h[6], *h[10:14], h[24]
    k = a.step // s.step
    if a.step % s.step or size % a.step:
        raise SystemExit("coarse: FAILED: the step must divide a page and be a multiple of the source step")
    nx, nz = pages_x * size // a.step, pages_z * size // a.step
    if nx * nz * 2 > 1 << 22:
        raise SystemExit("coarse: FAILED: too many cells, take a larger step")
    x0, z0 = min_x * size, min_z * size
    fine = s.field(x0, z0, nx * k + 1, nz * k + 1)  # [x, z]
    top = np.full((nx, nz), -np.inf, np.float32)
    for i in range(k + 1):  # the borders belong to both cells
        row = fine[i:i + nx * k:k]
        for j in range(k + 1):
            np.maximum(top, row[:, j:j + nz * k:k], out=top)
    kinds = s.quad_kinds(x0, z0, nx * k, nz * k)[k // 2::k, k // 2::k]
    body = fine[::k, ::k].T.astype("<f4").tobytes() + top.T.astype("<f4").tobytes() + kinds.T.astype(np.uint8).tobytes()
    temporary = out / "world.wmh.tmp"
    temporary.write_bytes(struct.pack("<8s16s2i4I", b"RSGWMH1\0", world_id, x0, z0, a.step, nx + 1, nz + 1, zlib.crc32(body)) + body)
    os.replace(temporary, out / "world.wmh")
    print(f"coarse: {nx} x {nz} cells of {a.step} m, {len(body) / 1e6:.1f} MB, highest {top.max():.1f}, "
          f"most above the posts {np.max(top - np.maximum.reduce([fine[:-1:k, :-1:k], fine[k::k, :-1:k], fine[:-1:k, k::k], fine[k::k, k::k]])):.1f} m")


main()
