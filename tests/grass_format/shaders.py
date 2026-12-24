#!/usr/bin/env python3
"""Compiles every grass vertex shader against every mix of old and new files.

    shaders.py ANOMALY/db/shaders.db0 WORKDIR [GAMEDATA/shaders of a modded install] [mod folders ...]

Needs WORKDIR/hlslc.exe (hlslc.cpp) beside Microsoft's d3dcompiler_47.dll, and the
command that starts Windows programs in $WINE. With WORKDIR/gpu.exe (gpu.cpp) and a
Direct3D 11 device the shaders are also run. The folders are read only.
"""
import ctypes
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.realpath(__file__))
REPO = HERE + "/../.."
sys.path.insert(0, HERE + "/../gpu_rays")
import db_extract  # noqa: E402

BEFORE = "8161e324"  # the engine's files before both formats were supported
DECEMBER = "dfff52bb"  # and before upstream changed the format on 17 December 2026


def unpack(archive, out):
    lzo = ctypes.CDLL("liblzo2.so.2")
    with open(archive, "rb") as f:
        for name, ptr, real, packed in list(db_extract.files(f)):
            name = name.lower()
            if not name.startswith("shaders/r3/") or name.endswith("/") or not real:
                continue
            f.seek(ptr)
            data = f.read(packed)
            if real != packed:
                buf, size = ctypes.create_string_buffer(real), ctypes.c_size_t(real)
                assert not lzo.lzo1x_decompress_safe(data, ctypes.c_size_t(packed), buf, ctypes.byref(size), None)
                data = buf.raw
            put(out, name[len("shaders/r3/"):], data)


def put(root, rel, data):
    path = os.path.join(root, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def overlay(target, *sources):
    """Later sources win, as mods do over the engine's files."""
    for source in sources:
        for folder, _, names in os.walk(source):
            for name in names:
                path = os.path.join(folder, name)
                with open(path, "rb") as f:
                    put(target, os.path.relpath(path, source).lower(), f.read())


def git_shaders(commit, out):
    names = subprocess.run(["git", "-C", REPO, "ls-tree", "-r", "--name-only", commit, "gamedata/shaders/r3"],
                           capture_output=True, text=True, check=True).stdout.split()
    for name in names:
        data = subprocess.run(["git", "-C", REPO, "show", commit + ":" + name], capture_output=True, check=True).stdout
        put(out, name[len("gamedata/shaders/r3/"):], data)


COMMON = "SMAP_size=2048;USE_HWSMAP=1;USE_HWSMAP_PCF=1;USE_SJITTER=1;USE_BRANCHING=1;USE_VTF=1;USE_SUNFILTER=1;" \
    "USE_DX11=1;SKIN_NONE=1;SM_4_1=1;SM_5=1;INT_RENDER_NVIDIA=1;SSFX_SSR_QUALITY=2;SSFX_WATER_QUALITY=2;" \
    "SSFX_WATER_PARALLAX=1;SSFX_IL_QUALITY=32;SSFX_AO_QUALITY=4;SSFX_POM_REFINE=0;SSFX_TERRA_POM_REFINE=0;" \
    "SSFX_SSS_DIR_QUALITY=12;SSFX_SSS_OMNI_QUALITY=4;SSFX_MODEXE=1;SHADER_BUS=1"
OPTIONS = {
    "": "",
    "+static sun": ";USE_R2_STATIC_SUN=1",
    "+benders": ";SSFX_INT_GRASS=8",
    "+msaa": ";USE_MSAA=1;MSAA_SAMPLES=4;MSAA_ALPHATEST_DX10_1=1;ISAMPLE=0;SSFX_INT_GRASS=8",
}


def win(path):
    return "Z:" + os.path.realpath(path)


def compile_all(work, jobs):
    with open(work + "/jobs.txt", "w") as f:
        f.write("\n".join("|".join(j) for j in jobs))
    # A file and not a pipe: Wine's own services may keep a pipe open long after the compiler ends.
    with open(work + "/results.txt", "w") as f:
        subprocess.run(["nice", "-n", "19"] + os.environ["WINE"].split() + [work + "/hlslc.exe", win(work + "/jobs.txt")],
                       stdout=f, stderr=subprocess.DEVNULL, cwd=work)
    with open(work + "/results.txt", errors="replace") as f:
        out = f.read()
    results = {}
    for line in out.splitlines():
        part = line.split("|", 2)
        if len(part) == 3:
            results[part[0]] = (part[1], part[2])
    missing = [j[0] for j in jobs if j[0] not in results]
    assert not missing, ("no answer for", missing[:5])
    return results


def reads_grass(path):
    with open(path, "rb") as f:
        return b"v_detail" in f.read()


def engine_format(result):
    """What CDetail::DetectFormat makes of a compiled vertex shader."""
    for var in result[1].split("|")[2].split(", "):
        if var.startswith("array ") and "unused" not in var and "class 1 columns 4" in var:
            return "old"
    return "new"


def consistent(result):
    """The vertex data and the blades must be of the format the engine selects."""
    ins, resources, _ = result[1].split("|")
    old = engine_format(result) == "old"
    elements = {"POSITION0:float", "TEXCOORD0:" + ("int" if old else "float"), "TEXCOORD1:int", "TEXCOORD2:float"}
    used = {e for e in ins.split()[1:] if "(unused)" not in e and not e.startswith("SV_")}
    provided = {"POSITION0", "TEXCOORD0", "TEXCOORD1", "TEXCOORD2", "SV_InstanceID0"}
    names = {e.split(":")[0] for e in ins.split()[1:]}
    wrong = {"TEXCOORD2:float"} if old else {"TEXCOORD1:int"}  # filled for the other format
    return used <= elements - wrong and names <= provided and ("detail_buffer" in resources) == (not old)


def main():
    archive, work = sys.argv[1:3]
    modded = sys.argv[3] if len(sys.argv) > 3 else None
    mods = sys.argv[4:]
    trees = work + "/trees"
    shutil.rmtree(trees, ignore_errors=True)
    unpack(archive, trees + "/anomaly")
    git_shaders(BEFORE, trees + "/before")
    git_shaders(DECEMBER, trees + "/december")
    engine = REPO + "/gamedata/shaders/r3"
    a = trees + "/anomaly"

    # name: (layers, expected to compile)
    cases = {
        "Anomaly's own files, no engine files": [a],
        "Anomaly + engine": [a, engine],
        "Anomaly's shaders + engine's common_iostructs.h": [a, None],
        "engine's shaders + Anomaly's common_iostructs.h": [a, "engine vs only"],
        "shader for the new v_detail + engine's common_iostructs.h": [a, engine, "vs before"],
    }
    if modded:
        m = modded + "/r3"
        cases["modded install"] = [a, engine, m]
        cases["modded install before this change"] = [a, trees + "/before", m]
        cases["mods' shaders + engine's common_iostructs.h"] = [a, engine, m, None]
        cases["mods' shaders + engine's common_iostructs.h before"] = [a, trees + "/before", m, "iostructs before"]
    for mod in mods:
        cases["only " + mod.split("/mods/")[-1].split("/")[0]] = [a, engine, mod + "/gamedata/shaders/r3"]

    # What did not compile on the engine of 16 December either is not ours to repair.
    december = {name: [trees + "/december" if x == engine else a + "/common_iostructs.h" if x is None else x for x in layers
                       if not str(x).startswith(("engine vs", "vs before"))]
                for name, layers in cases.items() if "before" not in name}

    jobs, expected = [], {}
    for n, (name, layers) in enumerate(list(cases.items()) + [("16 Dec " + k, v) for k, v in december.items()]):
        root = "%s/case%d" % (trees, n)
        for layer in layers:
            if layer is None:
                shutil.copy(engine + "/common_iostructs.h", root)
            elif layer.endswith(".h"):
                shutil.copy(layer, root)
            elif layer == "engine vs only":
                for f in ("deffer_detail_w_flat.vs", "deffer_detail_s_flat.vs"):
                    shutil.copy(engine + "/" + f, root)
            elif layer == "vs before":
                for f in ("deffer_detail_w_flat.vs", "deffer_detail_s_flat.vs"):
                    shutil.copy(trees + "/before/" + f, root)
            elif layer == "iostructs before":
                shutil.copy(trees + "/before/common_iostructs.h", root)
            else:
                overlay(root, layer)
        for f in sorted(os.listdir(root)):
            if f.endswith(".vs") and reads_grass(root + "/" + f):
                for option, defines in OPTIONS.items():
                    label = "%s: %s%s" % (name, f, option)
                    expected[label] = "before" not in name and not name.startswith("16 Dec ")
                    jobs.append((label, win(root + "/" + f), win(root), win(root), "vs_5_0", COMMON + defines,
                                 win(work) + "/%d.cso" % len(jobs)))
    results = compile_all(work, jobs)
    for label in expected:
        if results.get("16 Dec " + label, ("OK",))[0] != "OK":
            expected[label] = False

    failed = 0
    for name in cases:
        lines = {}
        for label, result in results.items():
            if not label.startswith(name + ": "):
                continue
            shader = label[len(name) + 2:].split("+")[0]
            if result[0] == "OK":
                ok = consistent(result)
                text = "%s format%s" % (engine_format(result), "" if ok else ", BUT INPUTS DO NOT FIT: " + result[1])
            else:
                ok, text = False, "does not compile: " + result[1][:150]
            if expected[label] and not ok:
                failed += 1
                text = "WRONG: " + text
            elif not expected[label] and "before" not in name and not ok:
                text += " - nor on 16 December"
            lines.setdefault((shader, text), 0)
            lines[(shader, text)] += 1
        print(name)
        for (shader, text), count in lines.items():
            print("    %-28s %s (%d settings)" % (shader, text, count))
    print("%d shaders compiled, %d wrong" % (len(jobs), failed))
    sys.stdout.flush()
    if os.path.exists(work + "/gpu.exe"):
        lines = ["%s|%s|%s" % (j[0], j[6], engine_format(results[j[0]])) for j in jobs
                 if expected[j[0]] and results[j[0]][0] == "OK"]
        try:
            failed += subprocess.run(["nice", "-n", "19"] + os.environ["WINE"].split() + [work + "/gpu.exe"], cwd=work,
                                     input="\n".join(lines) + "\n", text=True, timeout=60).returncode
        except subprocess.TimeoutExpired:
            print("NOT RUN: the Direct3D device did not answer within a minute (does vulkaninfo work?)")
            failed += 1
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
