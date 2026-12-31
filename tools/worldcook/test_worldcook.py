"""python test_worldcook.py : determinism, incremental cooking, refusal of off-centre worlds, rejection of damaged pages."""
import hashlib, json, subprocess, sys, tempfile, unittest
from pathlib import Path

import numpy as np

HERE = Path(__file__).parent


def run(*args):
    return subprocess.run([sys.executable, "-B", str(HERE / "worldcook.py"), *map(str, args)], capture_output=True, text=True)


def digest(folder):
    return {f.name: hashlib.sha256(f.read_bytes()).hexdigest() for f in folder.iterdir()}


class Cook(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.dir = Path(self.temporary.name)
        n = 2 * 1100 + 1  # 4400 m: regions on all four sides of the origin, edge pages partly outside
        x = np.arange(n)[:, None] / 40
        rng = np.random.default_rng(7)
        self.heights = (30 * np.sin(x) + 25 * np.cos(x.T * 1.3) + rng.random((n, n)) * 0.4 - 90).astype(np.float32)
        self.write_world("world.json", (-2200, -2198))

    def tearDown(self):
        self.temporary.cleanup()

    def write_world(self, name, origin):
        np.save(self.dir / "heights.npy", self.heights)
        kind = np.zeros((300, 300), np.uint8)
        kind[20:90, 40:200] = 5
        np.save(self.dir / "kind.npy", kind)
        (self.dir / "roads.json").write_text(json.dumps([{"name": "r", "width_m": 7, "material": 1, "line_xz_m": [[-300, -40], [-150, 10], [200, 30]]}]))
        slots = self.dir / "slots"
        slots.mkdir(exist_ok=True)
        (slots / "-1_0.ai_tile").write_bytes(b"opaque ai" * 100)
        (slots / "-1_0.instances").write_bytes(bytes(96))
        material = lambda m: {"name": m, "game_material": "materials\\" + m, "texture": "t\\" + m, "detail": "d"}
        (self.dir / name).write_text(json.dumps({
            "heights": "heights.npy", "origin_xz_m": origin, "step_m": 2, "materials": [material(m) for m in ("ground", "asphalt", "concrete")],
            "kinds": [{"bounds_m": [-500, 100, -500, 100], "file": "kind.npy", "map": {"5": 2}}], "roads": "roads.json", "slots": "slots"}))

    def cook(self, out, *more):
        r = run("cook", self.dir / "world.json", self.dir / out, *more)
        self.assertEqual(r.returncode, 0, r.stderr)
        return r.stdout

    def test_same_bytes_and_incremental(self):
        self.cook("a")
        self.cook("b", "--workers", 1)
        self.assertEqual(digest(self.dir / "a"), digest(self.dir / "b"))
        r = run("verify", self.dir / "a")
        self.assertIn("result=PASS", r.stdout, r.stdout + r.stderr)
        self.assertIn("cooked=0", self.cook("a"))
        self.assertEqual(digest(self.dir / "a"), digest(self.dir / "b"))
        self.heights[1900, 1900] += 3  # one place, inside one region
        self.write_world("world.json", (-2200, -2198))
        self.assertIn("cooked=1 ", self.cook("a"))
        self.cook("c")
        self.assertEqual(digest(self.dir / "a"), digest(self.dir / "c"))
        pack = next((self.dir / "a").glob("r*.wmp"))
        pack.write_bytes(pack.read_bytes()[:-1])  # cut short: must be cooked again, not kept
        self.assertIn("cooked=1 ", self.cook("a"))
        self.assertEqual(digest(self.dir / "a"), digest(self.dir / "c"))

    def test_off_centre_and_too_large(self):
        for origin, words in (((-1900, -2198), "not centred on the origin"), ((-2200, 15000), "limit of 16384 m")):
            self.write_world("off.json", origin)
            r = run("cook", self.dir / "off.json", self.dir / "off")
            self.assertNotEqual(r.returncode, 0)
            self.assertIn(words, r.stderr)
            self.assertFalse((self.dir / "off").exists())

    def test_damaged_page(self):
        self.cook("a", "--window", -2, -2, 4, 4)
        pack = max((self.dir / "a").glob("r*.wmp"), key=lambda f: f.stat().st_size)
        data = bytearray(pack.read_bytes())
        data[-100] ^= 1
        pack.write_bytes(data)
        r = run("verify", self.dir / "a")
        self.assertEqual(r.returncode, 1)
        self.assertIn("rejected: section", r.stdout)
        self.assertIn("errors=1 ", r.stdout)


if __name__ == "__main__":
    unittest.main()
