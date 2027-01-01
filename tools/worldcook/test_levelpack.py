"""python test_levelpack.py: a small made-up world becomes a level pack, is read back, installed and removed again."""
import json, subprocess, sys, tempfile
from pathlib import Path

import numpy as np

HERE = Path(__file__).parent


def run(script, *args, ok=True):
    r = subprocess.run([sys.executable, "-B", str(HERE / script), *map(str, args)], capture_output=True, text=True)
    assert (r.returncode == 0) == ok, r.stdout + r.stderr
    return r.stdout


def main():
    with tempfile.TemporaryDirectory() as t:
        t = Path(t)
        x, z = np.meshgrid(np.arange(513) * .02, np.arange(513) * .03, indexing="ij")
        np.save(t / "heights.npy", (40 * np.sin(x) * np.cos(z)).astype(np.float32))
        text = lambda n: dict(name=n, game_material="materials\\grass", texture="a\\b", detail="a\\c")
        (t / "world.json").write_text(json.dumps(dict(heights="heights.npy", origin_xz_m=[-512, -512], step_m=2, materials=[text("ground")])))
        run("worldcook.py", "cook", t / "world.json", t / "cooked", "--workers", 1)
        grass = ("level.details", "build_details.dds")
        (t / "grass").mkdir()
        for f in grass:
            (t / "grass" / f).write_text(f)
        make = lambda pack: run("levelpack.py", "make", t / "world.json", t / "cooked", t / pack, "--name", "small_world", "--graph", 128,
                                "--grass", t / "grass")
        assert "nodes=16384 travel_points=64 " in make("pack")
        assert "result=PASS" in run("levelpack.py", "verify", t / "world.json", t / "pack")
        make("again")
        a, b = (json.loads((t / p / "pack.json").read_text()) for p in ("pack", "again"))
        assert a == b, "two runs differ"
        game = t / "game" / "gamedata"
        (game / "configs").mkdir(parents=True)
        (game / "configs" / "own.ltx").write_text("x")
        run("levelpack.py", "install", t / "pack", game)
        assert len([p for p in game.rglob("*") if p.is_file()]) == len(a["files"]) + 1
        for f in grass:
            assert (game / "levels" / "small_world" / f).read_text() == f, f"{f} was not installed"
        run("levelpack.py", "remove", t / "pack", game)
        assert [p.name for p in game.rglob("*") if p.is_file()] == ["own.ltx"]
        for f in grass:  # gone from the pack and from its list: verify must still miss it
            path, listed = t / "again" / "gamedata" / "levels" / "small_world" / f, t / "again" / "pack.json"
            info = json.loads(listed.read_text())
            del info["files"][f"levels/small_world/{f}"]
            listed.write_text(json.dumps(info))
            path.unlink()
            assert f"no grass file {f}" in run("levelpack.py", "verify", t / "world.json", t / "again", ok=False)
            make("again")
        f = t / "pack" / "gamedata" / "levels" / "small_world" / "level.ai"
        data = bytearray(f.read_bytes())
        data[200] ^= 1
        f.write_bytes(data)
        assert "result=FAIL" in run("levelpack.py", "verify", t / "world.json", t / "pack", ok=False)
    print("test_levelpack: PASS")


if __name__ == "__main__":
    main()
