"""Describes the map team's v5 world for the cooker: python export_v5.py "X:\\Waymark Outlands Supermap" OUTDIR
Writes OUTDIR/world.json and roads.json; heights and kind grids are referred to where they are."""
import json, sys
from pathlib import Path

X, out = Path(sys.argv[1]), Path(sys.argv[2])
sys.path.insert(0, str(X / "walk-piece/tool-v11"))
sys.dont_write_bytecode = True
import road

MATERIALS = [  # id = position; textures of r4_junction_material.h
    ("ground", "materials\\grass", "detail\\detail_grnd_grass", "detail\\detail_grnd_earth"),
    ("asphalt", "materials\\asphalt", "grnd\\grnd_asphalt2", "detail\\detail_grnd_grass"),
    ("concrete", "materials\\concrete", "crete\\crete_beton_4", "detail\\detail_grnd_earth"),
    ("dirt", "materials\\earth", "detail\\detail_grnd_earth", "detail\\detail_grnd_grass"),
    ("gravel", "materials\\gravel", "detail\\detail_grnd_earth", "detail\\detail_grnd_grass"),
]
ids = {m[0]: i for i, m in enumerate(MATERIALS)}
world = X / "world-tool/v5/world"
report = json.loads((world / "report.json").read_text(encoding="utf-8"))
kinds = []
for s in json.loads((world / "placement.json").read_text(encoding="utf-8"))["sources"]:
    f = Path(s["height_file"])
    d = (f if f.is_absolute() else X / f).parent
    if s["id"].startswith("wm") and (d / "kind.npy").exists():
        names = json.loads((d / "meta.json").read_text(encoding="utf-8"))["kinds"]
        # Every other kind (grass, water, floors ...) stays plain ground, as in road.py.
        kinds.append({"region": s["id"], "bounds_m": s["bounds_m"], "file": str(d / "kind.npy"),
                      "map": {code: ids[n] for code, n in names.items() if n in ids}})
out.mkdir(parents=True, exist_ok=True)
roads = [{"name": n, "width_m": w, "material": ids["asphalt"], "line_xz_m": [[float(p[0]), float(p[1])] for p in line]} for n, w, line in road.roads(X)]
(out / "roads.json").write_text(json.dumps(roads), encoding="utf-8")
(out / "world.json").write_text(json.dumps({
    "heights": str(world / "heights.npy"), "heights_sha256": report["heights_sha256"], "origin_xz_m": report["origin_xz_m"], "step_m": report["step_m"],
    "materials": [dict(zip(("name", "game_material", "texture", "detail"), m)) for m in MATERIALS],
    "kinds": kinds, "roads": "roads.json"}, indent=1), encoding="utf-8")
print(f"regions with ground kinds {len(kinds)}, roads {len(roads)}")
