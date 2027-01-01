"""python test_objects.py   Objects of the paged world: cooked, read back, compared with the placements; planted faults are found."""
import hashlib, json, shutil, subprocess, sys, tempfile, unittest
from pathlib import Path

import numpy as np

import formats as F
import objects as O
import worldcook as W

HERE = Path(__file__).parent
REPAIR = '''import json, os
def model_file(out, path):
    f = out + '/overrides.json'; o = json.load(open(f)) if os.path.isfile(f) else {}
    return out + '/' + o[path] if path in o else MAP + path
'''


def run(tool, *a, where=HERE):
    r = subprocess.run([sys.executable, "-B", str(where / tool), *map(str, a)], capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def box_model(path, size, solid=True, **more):
    """A box standing on the ground; twelve triangles, corners outward and counter-clockwise, z up."""
    v = np.array([[x, y, z] for x in (-.5, .5) for y in (-.5, .5) for z in (0, 1)], np.float32) * size
    quads = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
    i = np.array([t for a, b, c, d in quads for t in ((a, b, c), (a, c, d))], np.int32)
    n = np.cross(v[i[:, 1]] - v[i[:, 0]], v[i[:, 2]] - v[i[:, 0]])
    n /= np.linalg.norm(n, axis=1, keepdims=True)
    d = dict(V=v, I=i.ravel(), N=np.repeat(n, 3, 0).astype(np.float32), UV=np.random.default_rng(1).random((36, 2)).astype(np.float32) * 50,
             C=np.random.default_rng(2).integers(0, 256, (36, 5), np.uint8), M=np.repeat([0, 1], 6).astype(np.int32),
             mats=json.dumps([dict(eshader="s", cshader="default", tex="t\\" + k, two=False) for k in "ba"]))
    if solid:
        d.update(CV=v, CI=i, CM=np.repeat([1, 0], 6), cmats=json.dumps([dict(gamemtl=m, shadows=False, wm=True) for m in ("3", "13")]))
    path.parent.mkdir(parents=True, exist_ok=True)
    np.savez(path, **d, **more)


def hit(origin, ray, verts, tris):
    """Distance to each triangle, inf where the ray misses."""
    a, b, c = (verts[tris["verts"][:, k]].astype(float) for k in range(3))
    e, f = b - a, c - a
    p = np.cross(ray, f)
    det = (e * p).sum(1)
    with np.errstate(all="ignore"):
        u = ((origin - a) * p).sum(1) / det
        q = np.cross(origin - a, e)
        v, t = (ray * q).sum(1) / det, (f * q).sum(1) / det
    return np.where((np.abs(det) > 1e-12) & (u >= -1e-9) & (v >= -1e-9) & (u + v <= 1 + 1e-9) & (t > 0), t, np.inf)


def walk(origin, ray, verts, tris, nodes):
    """Nearest hit through the tree, and the number of triangles tested."""
    best, tested, stack = np.inf, 0, [0]
    while stack:
        i = stack.pop()
        low, high = (nodes["center"][i].astype(float) + s * nodes["extents"][i].astype(float) for s in (-1, 1))
        with np.errstate(all="ignore"):
            a, b = (low - origin) / ray, (high - origin) / ray
        if np.nanmax(np.minimum(a, b)) > np.nanmin(np.maximum(a, b)) or np.nanmin(np.maximum(a, b)) < 0:
            continue
        for link in map(int, nodes["link"][i]):
            if link & 1:
                best, tested = min(best, hit(origin, ray, verts, tris[link >> 1:(link >> 1) + 1])[0]), tested + 1
            else:
                stack.append(i + (link >> 1))
    return best, tested


class Objects(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        t = self.dir = Path(self.temporary.name)
        x = np.arange(513)[:, None] / 30
        np.save(t / "heights.npy", (9 * np.sin(x) + 5 * np.cos(x.T)).astype(np.float32))
        box_model(t / "map/lib/npz/house.npz", (9, 14, 6))
        box_model(t / "map/lib/npz/motel.npz", (20, 8, 4))
        box_model(t / "fix/out/lib/npz/motel.npz", (20, 8, 5))
        box_model(t / "map/lib/npz/paper.npz", (1, 1, 1), solid=False, CV=np.zeros((0, 3), "f4"), CI=np.zeros((0, 3), "i4"), CM=np.zeros(0, "i4"), cmats="[]")
        box_model(t / "flora/pine.npz", (3, 3, 12), solid=False, height=12.0)
        box_model(t / "flora/rock_a.npz", (4, 3, 2), solid=False, height=5.0)
        (t / "fix/repair.py").write_text(REPAIR.replace("MAP +", repr(str(t / "map") + "/") + " +"))
        (t / "fix/out/overrides.json").write_text(json.dumps({"lib/npz/motel.npz": "lib/npz/motel.npz"}))
        for name, seed in (("a_east", 1), ("b_west", 2)):
            self.place(t / "placements" / (name + ".npz"), seed)
        self.place(t / "fix/out/b_west.npz", 3)
        self.write()

    def tearDown(self):
        self.temporary.cleanup()

    def place(self, path, seed, n=300):
        r = np.random.default_rng(seed)
        models = ["lib/npz/house.npz", "lib/npz/motel.npz", "lib/npz/paper.npz", "lib/flora.blend#pine", "lib/flora.blend#rock_a", ""]
        model = np.r_[np.arange(5), r.integers(0, 5, n - 6), 5].astype(np.int32)
        tilt, fit = np.zeros((n, 2), "f4"), np.tile(np.float32([1, 0]), (n, 1))
        tilt[::3], fit[1::7] = r.uniform(-.3, .3, (len(tilt[::3]), 2)), np.c_[r.uniform(.5, 2, len(fit[1::7])), r.uniform(-.3, .3, len(fit[1::7]))]
        path.parent.mkdir(parents=True, exist_ok=True)
        np.savez(path, x=r.uniform(-500, 500, n), y=r.uniform(-5, 20, n), z=r.uniform(-500, 500, n), rot=r.uniform(-9, 9, n).astype("f4"),
                 scale=r.uniform(.5, 2, n).astype("f4"), tilt=tilt, fit=fit, model=model, cls=(model % 4).astype("u1"), light=np.zeros(n, bool),
                 src=np.arange(n), model_names=np.array([m[-5:] for m in models]), model_path=np.array(models), model_found=np.array([m != "" for m in models]))

    def write(self, **change):
        text = lambda m: dict(name=m, game_material=m, texture=m, detail=m)
        what = dict(placements="placements", models=str(self.dir / "map"), flora="flora", repairs={"b_west": "fix/out"},
                    region_numbers={"a_east": 4, "b_west": 9}) | change
        (self.dir / "world.json").write_text(json.dumps(dict(heights="heights.npy", origin_xz_m=[-512, -512], step_m=2, materials=[text("ground")], objects=what)))

    def cook(self, out="cooked", *more, ok=True):
        code, text = run("worldcook.py", "cook", self.dir / "world.json", self.dir / out, *more)
        self.assertEqual(code == 0, ok, text)
        return text

    def check(self):
        return run("objects.py", "check", self.dir / "world.json", self.dir / "cooked")[1]

    def change(self, path, **new):
        z = O.load(path)
        np.savez(path, **(z | {k: f(z[k].copy()) for k, f in new.items()}))

    def page(self, x, z):
        h, t = W.read_tables(self.dir / "cooked")
        k = (z - h[11]) * h[12] + x - h[10]
        e, name = np.frombuffer(t["pages"], F.PAGE_ENTRY)[k], np.frombuffer(t["packs"], F.PACK_ENTRY)["name"]
        with open(self.dir / "cooked" / name[e["pack"]].decode(), "rb") as f:
            f.seek(int(e["offset"]))
            parts = W.read_page(f.read(int(e["bytes"])), x, z, e)[1]
        models = np.frombuffer(t["asset_pages"], F.PAGE_ENTRY)

        def asset(i):
            with open(self.dir / "cooked" / name[models[i]["pack"]].decode(), "rb") as f:
                f.seek(int(models[i]["offset"]))
                return W.read_page(f.read(int(models[i]["bytes"])), i, F.ASSET_Z, models[i])[1]
        return t, parts, asset

    def test_cook_and_faults(self):
        text = self.cook()
        self.assertIn("placements=598 cooked=598 outside=0 no_model=2 models=6 ", text)
        self.assertIn("result=PASS", run("worldcook.py", "verify", self.dir / "cooked")[1])
        self.assertIn("result=PASS", self.check())
        self.cook("single", "--workers", 1)
        digest = lambda d: {f.name: hashlib.sha256(f.read_bytes()).hexdigest() for f in (self.dir / d).iterdir()}
        self.assertEqual(digest("cooked"), digest("single"))
        again = self.cook()
        self.assertIn("cooked=0 ", again)
        self.assertIn("assets=kept", again)
        self.assertEqual(digest("cooked"), digest("single"))
        file = self.dir / "placements/a_east.npz"
        before = file.read_bytes()

        def put(i, by):
            def f(a):
                a[i] += by
                return a
            return f
        for fault, words in ((dict(x=put(7, 0.05)), "from its place"), (dict(rot=put(0, 0.05)), "from its place"), (dict(model=put(1, 1)), "wrong row or model")):  # the files change, the cooked world stays
            self.change(file, **fault)
            text = self.check()
            self.assertIn("result=FAIL", text)
            self.assertIn(words, text)
            file.write_bytes(before)
        z = O.load(file)  # one placement more than was cooked
        rows = len(z["x"])
        np.savez(file, **{k: np.concatenate([v, v[:1]]) if len(v) == rows else v for k, v in z.items()})
        self.assertIn("1 placements are in no page", self.check())
        file.write_bytes(before)
        self.assertIn("result=PASS", self.check())
        self.change(file, y=put(7, 1))  # only its own region is cooked again, and the models stay
        again = self.cook()
        self.assertIn("cooked=1 kept=3", again)
        self.assertIn("assets=kept", again)
        self.assertIn("result=PASS", self.check())
        models = self.dir / "cooked" / F.ASSET_PACK
        data = bytearray(models.read_bytes())
        data[-20] ^= 1
        models.write_bytes(data)
        text = run("worldcook.py", "verify", self.dir / "cooked")[1]
        self.assertIn("checksum mismatch", text)
        self.assertIn("result=FAIL", text)

    def test_repairs_are_not_lost(self):
        self.cook()
        t = W.read_tables(self.dir / "cooked")[1]
        names, info = t["assets"].decode().split("\0")[:-1], np.frombuffer(t["asset_info"], F.ASSET)
        self.assertEqual(names, ["flora/pine", "flora/rock_a", "house", "motel", "motel@fix", "paper"])
        self.assertEqual([float(info["high"][names.index(n)][1]) for n in ("motel", "motel@fix")], [4, 5])
        self.assertTrue((info["uses"] > 0).all())
        (self.dir / "fix/out/overrides.json").write_text(json.dumps({"lib/npz/hotel.npz": "lib/npz/motel.npz"}))
        self.assertIn("repaired models that no placement uses", self.cook(ok=False))
        self.write(repairs={"c_north": "fix/out"})
        self.assertIn("repairs for unknown regions", self.cook(ok=False))

    def test_planted_cooker_faults(self):
        """A cooker with one wrong line: the check, which has its own way to read the sources, must see it."""
        self.cook()
        self.assertIn("models=6 ", self.check())
        faults = (
            ('material = np.asarray(ids)[z["M"]]', 'material = z["M"]', "winding or material"),
            ('material = np.asarray(ids)[z["M"]]', 'material = np.asarray(ids)[z["M"] * 0]', "wrong draw materials"),
            ("np.asarray(solid_ids, np.uint32)[cm]", "np.asarray(cm, np.uint32)", "wrong collision materials"),
            ("np.asarray(solid_ids, np.uint32)[cm]", "np.asarray(solid_ids, np.uint32)[np.zeros(len(cm), int)]", "wrong collision materials"),
            ("        ci = ci[:, [0, 2, 1]]\n", "", "collision triangles differ"),
            ("corner = (face[:, None] * 3 + [0, 2, 1]).ravel()", "corner = (face[:, None] * 3 + [0, 1, 2]).ravel()", "drawn triangles differ"),
            ("* [1, -1] + [0, 1]\n    tri =", "* [1, 1]\n    tri =", "texture coordinates differ"),
            ("c[:, 3] << 24 | c[:, 0] << 16", "c[:, 4] << 24 | c[:, 2] << 16", "light, sun or hemi differ"))
        for number, (right, wrong, words) in enumerate(faults):
            with self.subTest(words, wrong=wrong):
                tool = self.dir / f"tool{number}"
                shutil.copytree(HERE, tool, ignore=shutil.ignore_patterns("level_seed", "__pycache__"))
                text = (tool / "objects.py").read_text(encoding="utf-8")
                self.assertEqual(text.count(right), 1, right)
                (tool / "objects.py").write_text(text.replace(right, wrong), encoding="utf-8")
                shutil.rmtree(self.dir / "cooked")
                code, text = run("worldcook.py", "cook", self.dir / "world.json", self.dir / "cooked", where=tool)
                self.assertEqual(code, 0, text)
                text = self.check()
                self.assertIn(words, text)
                self.assertIn("result=FAIL", text)

    def test_ids_do_not_depend_on_other_files(self):
        def ids():
            a = [np.frombuffer(self.page(x, z)[1].get((F.KIND["instances"], 0), b""), F.INSTANCE) for x in range(-4, 4) for z in range(-4, 4)]
            a = np.concatenate(a)
            return set(a["id"].tolist())
        self.cook()
        before = ids()
        self.assertEqual({i >> F.ID_BITS for i in before}, {4, 9})
        self.place(self.dir / "placements/a_before.npz", 8, 20)  # sorts before the others
        self.assertIn("region a_before has the number None", self.cook(ok=False))
        for number, words in ((32, "has the number 32"), (-1, "has the number -1"), (9, "have the same region number 9")):
            self.write(region_numbers={"a_before": number, "a_east": 4, "b_west": 9})
            self.assertIn(words, self.cook(ok=False))
        self.write(region_numbers={"a_before": 31, "a_east": 4, "b_west": 9})
        self.cook()
        after = ids()
        self.assertEqual({i for i in after if i >> F.ID_BITS != 31}, before)
        self.assertEqual(len(after - before), 19)
        self.assertEqual([O.region_number(n, {}) for n in ("wm01_supply_road", "wm18_red_gorge")], [1, 18])

    def test_index_of_another_cook(self):
        """assets.wmp of this cook next to the index of another one with as many models: its model table must not be used."""
        self.cook()
        good = (self.dir / "cooked/world.wmi").read_bytes()
        house = self.dir / "map/lib/npz/house.npz"
        before = house.read_bytes()
        box_model(house, (9, 14, 60))
        self.cook("other")
        house.write_bytes(before)
        shutil.copy(self.dir / "other/world.wmi", self.dir / "cooked/world.wmi")
        self.assertIn("assets=cooked", self.cook())
        self.assertEqual((self.dir / "cooked/world.wmi").read_bytes(), good)

    def test_posts(self):
        """The post of a tree as bx_outlands.py built it: 0.22 m * scale to each side, along the axes, 0.5 m below to 3 m above the foot."""
        self.cook()
        seen = 0
        for x, z in ((-1, -1), (0, 0), (1, 2)):
            t, parts, asset = self.page(x, z)
            pine = t["assets"].decode().split("\0").index("flora/pine")
            a = np.frombuffer(parts[F.KIND["instances"], 0], F.INSTANCE)
            only = a[(a["asset"] == pine)].copy()
            self.assertTrue((only["flags"] & F.POST > 0).all() and not (a["flags"][a["asset"] != pine] & F.POST).any())
            top = np.frombuffer(parts[F.KIND["instance_nodes"], 0], F.NODE)[0]
            for one in only:
                make = lambda one: O.page_collision({(F.KIND["instances"], 0): one.tobytes()}, asset)[0]
                verts, s = make(one), 0.22 * float(one["scale"])
                want = np.array([one["pos"] + np.float32([i * s, h, k * s]) for h in (-.5, 3) for i, k in ((-1, -1), (1, -1), (1, 1), (-1, 1))])
                self.assertLess(np.abs(verts - want).max(), 1e-4)
                self.assertTrue((np.abs(verts - top["center"]) <= top["extents"] + 1e-4).all())
                wrong = one.copy()
                wrong["flags"] &= ~np.uint32(F.POST)  # planted: scaled in height too
                self.assertGreater(np.abs(make(wrong) - want).max(), 1e-3)
                seen += 1
        self.assertGreater(seen, 2)

    def test_collision_and_drawing(self):
        self.cook()
        rng, tested, all_tris, hits = np.random.default_rng(5), 0, 0, 0
        for x, z in ((-1, -1), (0, 0), (2, -3)):
            _, parts, asset = self.page(x, z)
            verts, tris, nodes = O.page_collision(parts, asset)
            self.assertEqual(O.leaves(nodes), list(range(len(tris))))
            a = np.frombuffer(parts[F.KIND["instances"], 0], F.INSTANCE)
            bent = a.copy()
            bent["rot"][:, 1] *= -1  # planted fault: every object turned the other way
            wrong = O.page_collision(parts | {(F.KIND["instances"], 0): bent.tobytes()}, asset)
            differ = 0
            for _ in range(60):
                origin, to = (rng.uniform((0, -5, 0), (128, 40, 128)) for _ in range(2))
                if rng.random() < .7:  # most of them at an object
                    to = verts[tris["verts"][rng.integers(len(tris))]].mean(0)
                ray = to - origin
                want = hit(origin, ray, verts, tris).min()
                got, count = walk(origin, ray, verts, tris, nodes)
                self.assertEqual(got, want)
                tested, all_tris, hits = tested + count, all_tris + len(tris), hits + np.isfinite(want)
                differ += walk(origin, ray, *wrong)[0] != want
            self.assertGreater(differ, 0)
        self.assertGreater(hits, 20)
        self.assertLess(tested, all_tris / 4)  # about 60 triangles a page here
        t, _, asset = self.page(0, 0)
        names = t["assets"].decode().split("\0")
        for name in names[:-1]:
            p = asset(names.index(name))
            v, i = np.frombuffer(p[F.KIND["asset_vb"], 0], F.VERTEX), np.frombuffer(p[F.KIND["asset_ib"], 0], "<u2").reshape(-1, 3)
            c = v["pos"][i].astype(float)
            face = np.cross(c[:, 1] - c[:, 0], c[:, 2] - c[:, 0])  # like the ground: the normal comes out of the winding
            stored = np.stack([v["normal"] >> s & 255 for s in (16, 8, 0)], 1)[i[:, 0]] / 127.5 - 1
            self.assertTrue(((face * stored).sum(1) > 0).all())
            self.assertEqual(np.frombuffer(p[F.KIND["asset_ranges"], 0], F.DRAW_RANGE)["count"].sum(), i.size)

    @unittest.skipUnless(shutil.which("g++") and sys.platform == "win32", "needs g++")
    def test_engine_reader(self):
        """The reader of the engine as it is (world_format.h) takes the index, and every page and section."""
        self.cook()
        print(read_with_engine(self.dir, self.dir / "cooked"))


def read_with_engine(folder, cooked):
    library = HERE / "_build/worldcook_lzo.dll"
    shutil.copy(library, folder)
    subprocess.run(["g++", "-std=c++17", "-O2", "-I", str(HERE / "../../src/xrEngine/world"), str(HERE / "test_reader.cpp"), str(library),
                    "-o", str(folder / "reader.exe"), "-static"], check=True)
    return subprocess.run([str(folder / "reader.exe"), str(cooked / "world.wmi")], capture_output=True, text=True, check=True).stdout.strip()


if __name__ == "__main__":
    if sys.argv[1:2] == ["reader"]:  # python test_objects.py reader COOKED
        with tempfile.TemporaryDirectory() as t:
            print(read_with_engine(Path(t), Path(sys.argv[2])))
    else:
        unittest.main()
