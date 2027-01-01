"""Reads the world description (JSON) the cooker works from.

{ "heights": "heights.npy",            float32 [x, z]; paths are relative to this file
  "origin_xz_m": [-14490, -14486], "step_m": 2,
  "materials": [{"name", "game_material", "texture", "detail"}, ...],      position = id, 0 = plain ground
  "kinds": [{"bounds_m": [x0, x1, z0, z1], "file": "kind.npy", "map": {"3": 1}}, ...],   uint8 [x, z] per 2 m quad, first match wins
  "roads": "roads.json",               [{"name", "width_m", "material", "line_xz_m": [[x, z], ...]}, ...]
  "ai": {"max_slope_deg": 45},         optional: cook the AI map (ai.py); {} takes the default shown
  "slots": "folder" }                  optional: <page x>_<page z>.<slot name>, e.g. 3_-2.grass
"""
import json
from pathlib import Path

import numpy as np

import formats as F


class Source:
    def __init__(self, path):
        self.path = Path(path).resolve()
        d = self.config = json.loads(self.path.read_text(encoding="utf-8"))
        near = lambda p: self.path.parent / p  # an absolute p stays as it is
        self.heights = np.load(near(d["heights"]), mmap_mode="r")
        assert self.heights.ndim == 2 and self.heights.dtype == np.float32, "heights must be float32 [x, z]"
        self.step = int(d["step_m"])
        self.x0, self.z0 = map(int, d["origin_xz_m"])
        self.x1, self.z1 = (o + (s - 1) * self.step for o, s in zip((self.x0, self.z0), self.heights.shape))
        self.materials = d["materials"]
        self.kinds = []
        for k in d.get("kinds", []):
            look = np.full(256, 255, np.uint8)
            for code, material in k["map"].items():
                assert 0 <= material < len(self.materials)
                look[int(code)] = material
            self.kinds.append((k["bounds_m"], np.load(near(k["file"]), mmap_mode="r"), look))
        self.roads = self.read_roads(near(d["roads"])) if d.get("roads") else []
        self.slots = {}
        if d.get("slots"):
            for f in sorted(near(d["slots"]).iterdir()):
                x, z = map(int, f.stem.split("_"))
                if f.suffix[1:] not in F.KIND or F.KIND[f.suffix[1:]] < 16:
                    raise SystemExit(f"worldcook: {f.name}: no such slot")
                self.slots.setdefault((x, z), {})[f.suffix[1:]] = f

    def check_centred(self, page):
        """The engine's spatial tree is centred on the origin with a half size of 16384 m."""
        box = (self.x0 // page * page, self.z0 // page * page, -(-self.x1 // page) * page, -(-self.z1 // page) * page)
        if max(map(abs, box)) > F.HALF_SIZE_LIMIT:
            raise SystemExit(f"worldcook: FAILED: the world box {box} leaves the engine's limit of {F.HALF_SIZE_LIMIT} m around the origin")
        off = max(abs(self.x0 + self.x1), abs(self.z0 + self.z1)) / 2
        if off > page:
            raise SystemExit(f"worldcook: FAILED: the world is not centred on the origin: its middle is {off:.0f} m off (allowed {page} m)")
        for o in (self.x0, self.z0):
            if o % self.step:
                raise SystemExit("worldcook: FAILED: the height samples do not fall on the page grid")
        return box

    def field(self, x, z, count_x, count_z):
        """Heights from world (x, z) on, edge heights repeated outside. Rounded to 1/1024 m, so page-local values stay exact."""
        ix = np.clip((x - self.x0) // self.step + np.arange(count_x), 0, self.heights.shape[0] - 1)
        iz = np.clip((z - self.z0) // self.step + np.arange(count_z), 0, self.heights.shape[1] - 1)
        part = np.asarray(self.heights[ix[0]:ix[-1] + 1, iz[0]:iz[-1] + 1])[np.ix_(ix - ix[0], iz - iz[0])]
        if not np.isfinite(part).all():
            raise SystemExit(f"worldcook: FAILED: a height near {x},{z} is not a number")
        return (np.round(part.astype(np.float64) * 1024) / 1024).astype(np.float32)

    def quad_kinds(self, x, z, count_x, count_z):
        """Material of every quad from world (x, z) on."""
        out = np.zeros((count_x, count_z), np.uint8)
        free = np.ones(out.shape, bool)
        xs, zs = x + (np.arange(count_x) + 0.5) * self.step, z + (np.arange(count_z) + 0.5) * self.step
        for (x0, x1, z0, z1), kind, look in self.kinds:
            i, j = np.flatnonzero((xs >= x0) & (xs < x1)), np.flatnonzero((zs >= z0) & (zs < z1))
            if not len(i) or not len(j):
                continue
            a, b = ((xs[i] - x0) // 2).astype(int), ((zs[j] - z0) // 2).astype(int)
            i, a, j, b = i[a < kind.shape[0]], a[a < kind.shape[0]], j[b < kind.shape[1]], b[b < kind.shape[1]]
            found = look[np.asarray(kind[a[0]:a[-1] + 1, b[0]:b[-1] + 1])[np.ix_(a - a[0], b - b[0])]]
            at = np.ix_(i, j)
            out[at] = np.where(free[at] & (found != 255), found, out[at])
            free[at] = False
        return out

    def read_roads(self, path):
        """[(material, 4 x 2 corners, counter-clockwise)]: mitred, so that neighbours share an edge (road.py)."""
        out = []
        for road in json.loads(path.read_text(encoding="utf-8")):
            line, edges = np.array(road["line_xz_m"], float), []
            for k, p in enumerate(line):
                d = line[min(k + 1, len(line) - 1)] - line[max(k - 1, 0)]
                s = np.array([-d[1], d[0]]) / np.linalg.norm(d) * road["width_m"] / 2
                edges.append((p - s, p + s))
            out += [(int(road["material"]), np.array([r0, r1, l1, l0])) for (r0, l0), (r1, l1) in zip(edges, edges[1:])]
        return out

    def roads_in(self, x0, z0, x1, z1):
        return [(m, q) for m, q in self.roads if q[:, 0].max() > x0 and q[:, 0].min() < x1 and q[:, 1].max() > z0 and q[:, 1].min() < z1]
