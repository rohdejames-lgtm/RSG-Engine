"""prof_report.py with a made-up capture and a stand-in for llvm-symbolizer."""
import os, stat, struct, subprocess, sys, tempfile

tool = sys.argv[1]
d = tempfile.mkdtemp()
fake = os.path.join(d, "symbolizer")
with open(fake, "w") as f:
    f.write("""#!/usr/bin/env python3
import sys
names = {0x10: "Leaf::work(int (*)(void), float)", 0x1f: "on_idle(void)", 0x2f: "lua_pcall", 0x3f: "GameThread(void)", 0x40: "lj_BC_ADDVV"}
for line in sys.stdin:
    print(names[int(line, 16)] + "\\nfile.cpp:1:0\\n")
""")
os.chmod(fake, os.stat(fake).st_mode | stat.S_IXUSR)

EXE, NT, JIT = 0x140000000, 0x7ff800000000, 0x5000000
samples = []
for tick in range(1000):  # 1 ms apart, frames of 10 ms: 5 leaf, 2 compiled Lua, 3 waiting; every tenth frame 20 ms
    t, phase = tick * 1000, tick % 10
    if phase < 5:
        samples.append((t, 1, 1, [EXE + 0x10, EXE + 0x20]))
    elif phase < 7:
        samples.append((t, 1, 1 | 8 | 16, [JIT, EXE + 0x30, EXE + 0x20]))
    else:
        samples.append((t, 1, 1 | 4, [NT + 0x100, EXE + 0x20]))
    if phase < 4:
        samples.append((t, 2, 2 | 8, [EXE + 0x40, EXE + 0x40]))
    elif tick % 2:
        samples.append((t, 2, 4, [NT + 0x100]))
frames = [t for t in range(0, 1000, 10) if t % 100 != 50]
path = os.path.join(d, "a.prof")
with open(path, "wb") as f:
    head = "xray-prof 1\nfrequency 1000000\nstart 0\nend 1000000\nsamples %d\noverwritten 0\nfailed 0\nsuspended_us 5.00 9.00\n" % len(samples)
    head += "module 140000000 1000 1 C:\\my games\\game.exe\nmodule 7ff800000000 1000 0 C:\\windows\\ntdll.dll\n"
    head += "thread 1 700.0 main\nthread 2 400.0 \n"
    head += "".join("frame %d %d\n" % (t * 1000, i) for i, t in enumerate(frames))
    head += "symbol 7ff800000100 ntdll.dll!NtWaitForSingleObject\nlua 100 I 12 10 update my script.script\n"
    head += "luacall 60 M update:3:my script.script|on_update:7:a.script\nluacall 40 M update:3:my script.script\nluacall 30 G think:1:b.script\ndata\n"
    f.write(head.encode())
    for t, tid, flags, pcs in samples:
        f.write(struct.pack("<QIHH%dQ" % len(pcs), t, tid, len(pcs), flags, *pcs))


def report(*args):
    return subprocess.run([sys.executable, "-I", tool, path, "--exe", "x.exe", "--symbolizer", fake] + list(args),
                          stdout=subprocess.PIPE, universal_newlines=True, check=True).stdout


def rows(text, title):
    part = (text + "\n").split("\n" + title, 1)[1].split("\n\n")[0].split("\n")[1:]
    return {" ".join(l.split()[1:]): float(l.split()[0]) for l in part}


def near(a, b):
    assert abs(a - b) <= 0.02 * b + 0.001, (a, b)


text = report()
mean = 990 / 89.0  # 89 frames are complete, one in ten is twice as long
own, total = rows(text, "main: own time"), rows(text, "main: inclusive time")
near(own["Leaf::work"], mean * 0.5)
near(own["Lua, compiled"], mean * 0.2)
near(total["on_idle"], mean)
near(total["lua_pcall"], mean * 0.2)
near(rows(text, "main: waiting")["on_idle [ntdll.dll!NtWaitForSingleObject]"], mean * 0.3)
near(rows(text, "game: own time")["Lua, interpreter"], mean * 0.4)
near(rows(text, "Scripts: lines")["my script.script:12 update"], mean * 0.1)
callers = rows(text, "Scripts by caller: main")
near(callers["my script.script:3 update"], mean * 0.1)
near(callers["| a.script:7 on_update"], mean * 0.06)
near(rows(text, "Scripts by caller: game")["b.script:1 think"], mean * 0.03)
assert "| Leaf::work" in text and "\n%9.3f" % 0 not in text.split("call tree")[1]
near(sum(float(l.split()[0]) for l in text.splitlines() if l.endswith("(unnamed threads)")), mean * 0.6)
near(rows(report("--slow-ms", "15"), "main: inclusive time")["on_idle"], 20)
with open(path, "r+b") as f:
    f.truncate(os.path.getsize(path) - 5)
report()  # a cut off file is still read
print("report: ok")
