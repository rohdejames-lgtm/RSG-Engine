"""The AI map (ai.py, src/xrEngine/world/world_ai.h).

  python test_ai.py                                  a made world with hills, cliffs and a pit: cooker, planted faults, the engine's reader (g++)
  python test_ai.py world WORLD.json X Z NX NZ       the same checks on a window of a real world, e.g. 2 km: -25 -8 16 16
"""
import json, shutil, subprocess, sys, tempfile, unittest
from pathlib import Path

import numpy as np

import ai as A
import formats as F
import worldcook as W
from test_worldcook import digest, run

HERE = Path(__file__).parent
FAULTS = ("free", "rim", "link", "edge", "cost", "height")


def build(folder):
    library = HERE / "_build/worldcook_lzo.dll"
    shutil.copy(library, folder)
    subprocess.run(["g++", "-std=c++17", "-O2", "-Wall", "-Wno-parentheses", "-I", str(HERE / "../../src/xrEngine/world"), str(HERE / "test_ai.cpp"), str(library),
                    "-o", str(folder / "test_ai.exe"), "-static"], check=True)
    return folder / "test_ai.exe"


def cook(world, out, *more):
    r = run("cook", world, out, *more)
    assert r.returncode == 0, r.stdout + r.stderr
    return r.stdout


def pages(out):
    """{page: (entry without its place and sizes, {section: bytes})} and the tables."""
    h, tables = W.read_tables(out)
    found = {}
    for i, e in enumerate(np.frombuffer(tables["pages"], F.PAGE_ENTRY)):
        x, z = h[10] + i % h[12], h[11] + i // h[12]
        with open(out / np.frombuffer(tables["packs"], F.PACK_ENTRY)[e["pack"]]["name"].decode(), "rb") as f:
            f.seek(int(e["offset"]))
            found[x, z] = [e[n].tolist() for n in ("min_y", "max_y", "lod_error", "flags")], W.read_page(f.read(int(e["bytes"])), x, z, e)[1]
    return found, tables


def check(world, plain, folder, window):
    """world: with "ai"; plain: the same without. Returns what was seen."""
    a, b, old, program = folder / "a", folder / "b", folder / "old", build(folder)
    said = cook(world, a, *window)
    cook(world, b, *window, "--workers", 1)
    assert digest(a) == digest(b), "two cooks differ"
    assert "cooked=0" in cook(world, a, *window) and digest(a) == digest(b), "a cook of nothing new changed something"
    r = run("verify", a)
    assert "result=PASS" in r.stdout, r.stdout + r.stderr
    # Without "ai" nothing of it is written, and all else is byte for byte the same.
    cook(plain, old, *window)
    (new, new_tables), (before, tables) = pages(a), pages(old)
    assert not set(A.TABLES) & set(tables) and set(new_tables) == set(tables) | set(A.TABLES)
    assert all(new_tables[k] == tables[k] for k in tables if k not in ("pages", "packs")), "another table changed"
    for p, (entry, parts) in before.items():
        assert (F.KIND["ai_tile"], 0) not in parts
        assert new[p][0] == entry and {k: v for k, v in new[p][1].items() if k[0] != F.KIND["ai_tile"]} == parts, f"another section of page {p} changed"
    read = lambda out, *fault: subprocess.run([str(program), str(out / "world.wmi"), *fault], capture_output=True, text=True)
    r = read(old)
    assert r.returncode == 0 and "ai: none" in r.stdout, r.stdout + r.stderr
    r = read(a)
    assert r.returncode == 0 and "result=PASS" in r.stdout, r.stdout + r.stderr
    faults = []
    for fault in FAULTS:
        bad = read(a, fault)
        assert bad.returncode == 1 and bad.stdout.startswith("FAIL ") and "found no place" not in bad.stdout, f"planted fault {fault}: {bad.stdout}"
        faults.append(f"fault {fault}: {bad.stdout.strip()}")
    return said + "\n".join([r.stdout.strip(), *faults])


class Ai(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.dir = Path(self.temporary.name)
        n = 2 * 300 + 1  # 1200 m, the edge pages partly outside
        x, z = np.meshgrid(np.arange(n), np.arange(n), indexing="ij")
        h = 12 * np.sin(x / 23) * np.cos(z / 17) + np.random.default_rng(5).random((n, n)) * 0.5
        h += 40 * ((x // 37 + z // 51) % 2)              # blocks with cliffs round them
        h[100:240, 40:400] = 5                           # flat ground over whole pages
        h[300:365, 300:365] = np.random.default_rng(6).random((65, 65)) * 6  # more small parts than one tile can number
        h[236:301, 236:301] = 6.0 * np.arange(65)[:, None]  # one page too steep everywhere
        self.heights = h.astype(np.float32)
        self.world("world.json", ai={})
        self.world("plain.json")

    def tearDown(self):
        self.temporary.cleanup()

    def world(self, name, **more):
        np.save(self.dir / "heights.npy", self.heights)
        (self.dir / name).write_text(json.dumps({"heights": "heights.npy", "origin_xz_m": [-600, -600], "step_m": 2,
            "materials": [{"name": "ground", "game_material": "g", "texture": "t", "detail": "d"}], **more}))
        return self.dir / name

    def test_all(self):
        text = check(self.dir / "world.json", self.dir / "plain.json", self.dir, ())
        print(text)
        self.assertNotIn(" open=0 ", text)
        self.assertNotIn(" absent=0 ", text)
        self.assertNotIn("unlisted=0 ", text)
        # A change next to a page edge: as a fresh cook, also in the neighbour's links and the tile graph.
        self.heights[300:302, 260:300] += 30
        self.world("world.json", ai={})
        cook(self.dir / "world.json", self.dir / "a")
        cook(self.dir / "world.json", self.dir / "c")
        self.assertEqual(digest(self.dir / "a"), digest(self.dir / "c"))
        self.assertIn("result=PASS", run("verify", self.dir / "a").stdout)
        # Another limit is another world.
        self.world("world.json", ai={"max_slope_deg": 30})
        self.assertIn("kept=0 ", cook(self.dir / "world.json", self.dir / "a"))

    def test_verify_sees_faults(self):
        cook(self.dir / "world.json", self.dir / "a")
        h, tables = W.read_tables(self.dir / "a")
        found = [A.read_pack(self.dir / "a" / p["name"].decode(), np.frombuffer(tables["pages"], F.PAGE_ENTRY)[np.frombuffer(tables["pages"], F.PAGE_ENTRY)["pack"] == k])
                 for k, p in enumerate(np.frombuffer(tables["packs"], F.PACK_ENTRY))]
        self.assertEqual(sum(map(len, found)), h[12] * h[13])
        index = (self.dir / "a" / "world.wmi").read_bytes()
        at = index.index(tables["ai_edges"])
        broken = bytearray(index)
        broken[at + 6] ^= 1  # a cost; the checksum is made good again
        broken[F.INDEX_CRC_AT:F.INDEX_CRC_AT + 4] = F.crc_zeroed(bytes(broken), F.INDEX_CRC_AT).to_bytes(4, "little")
        (self.dir / "a" / "world.wmi").write_bytes(broken)
        r = run("verify", self.dir / "a")
        self.assertEqual(r.returncode, 1)
        self.assertIn("ai_edges does not follow", r.stdout)

    def test_refused(self):
        for more in ({"ai": {"max_slope_deg": 90}}, {"ai": {"slope": 3}}):
            r = run("cook", self.world("bad.json", **more), self.dir / "bad")
            self.assertNotEqual(r.returncode, 0)
            self.assertIn("the AI map needs", r.stderr)
        (self.dir / "slots").mkdir()
        (self.dir / "slots" / "0_0.ai_tile").write_bytes(b"x")
        r = run("cook", self.world("bad.json", ai={}, slots="slots"), self.dir / "bad")
        self.assertIn("slot files named ai_tile", r.stderr)


def real(path, window):
    """A window of a real world, ground only."""
    path = Path(path).resolve()
    d = json.loads(path.read_text(encoding="utf-8"))
    near = lambda p: str(path.parent / p)
    d = {k: v for k, v in d.items() if k not in ("objects", "slots", "ai")}
    d["heights"] = near(d["heights"])
    d["kinds"] = [{**k, "file": near(k["file"])} for k in d.get("kinds", [])]
    if d.get("roads"):
        d["roads"] = near(d["roads"])
    with tempfile.TemporaryDirectory() as t:
        t = Path(t)
        (t / "plain.json").write_text(json.dumps(d))
        (t / "world.json").write_text(json.dumps({**d, "ai": {}}))
        print(check(t / "world.json", t / "plain.json", t, ("--window", *window)))


if __name__ == "__main__":
    if sys.argv[1:2] == ["world"]:
        real(sys.argv[2], sys.argv[3:7])
    else:
        unittest.main()
