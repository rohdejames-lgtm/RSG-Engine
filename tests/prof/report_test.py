"""prof_report.py with made-up captures and a stand-in for llvm-symbolizer."""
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


def write(name, samples, frames, threads):
    path = os.path.join(d, name)
    with open(path, "wb") as f:
        head = "xray-prof 1\nfrequency 1000000\nstart 0\nend 1000000\nsamples %d\noverwritten 0\nfailed 0\nsuspended_us 5.00 9.00\n" % len(samples)
        head += "module 140000000 1000 1 C:\\my games\\game.exe\nmodule 7ff800000000 1000 0 C:\\windows\\ntdll.dll\n"
        head += "".join("thread %d %.1f %s\n" % t for t in threads)
        head += "".join("frame %d %d\n" % (t * 1000, i) for i, t in enumerate(frames))
        head += "symbol 7ff800000100 ntdll.dll!NtWaitForSingleObject\nlua 100 I 12 10 update my script.script\n"
        head += "luacall 60 M update:3:my script.script|on_update:7:a.script\nluacall 40 M update:3:my script.script\nluacall 30 G think:1:b.script\ndata\n"
        f.write(head.encode())
        for t, tid, flags, pcs in samples:
            f.write(struct.pack("<QIHH%dQ" % len(pcs), t, tid, len(pcs), flags, *pcs))
    return path


path = write("a.prof", samples, frames, [(1, 700, "main"), (2, 400, "")])


def report(*args, path=path):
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

# The sampler gets no core while all of them work, and takes the samples it missed right after that. Frames of 20 ms: the
# main thread waits 8 ms, then works 12; the game thread draws a leaf 8 ms and is in Lua 12; a worker works in the first 8.
# In the wait there are 3 samples instead of 8, the others follow within 0.5 ms. What happened between two samples is
# not known, so each one stands for half of the time to its neighbours
samples = []
for frame in range(200):
    for ms in [0, 1, 7.5] + [8 + i / 12 for i in range(5)] + list(range(9, 20)):
        t, busy = int((frame * 20 + ms) * 1000), ms < 8
        samples.append((t, 1, 1 | 4, [NT + 0x100, EXE + 0x20]) if busy else (t, 1, 1, [EXE + 0x10, EXE + 0x20]))
        samples.append((t + 20, 2, 2, [EXE + 0x10]) if busy else (t + 20, 2, 2 | 8, [EXE + 0x40]))
        samples.append((t + 40, 3, 0, [EXE + 0x10]) if busy else (t + 40, 3, 4, [NT + 0x100]))
text = report(path=write("burst.prof", samples, range(0, 4000, 20), [(1, 700, "main"), (2, 400, ""), (3, 400, "worker")]))
for title, name, ms in (("main: own time", "Leaf::work", 12), ("main: waiting", "on_idle [ntdll.dll!NtWaitForSingleObject]", 8),
                        ("game: own time", "Leaf::work", 8), ("game: own time", "Lua, interpreter", 12)):
    got = rows(text, title)[name]
    assert abs(got - ms) < 0.6, (title, name, got, ms)
threads = {l.split()[-1]: [float(v) for v in l.split()[:3]] for l in text.split("Threads, ms")[1].split("\n\n")[0].splitlines()[2:] if l.split()[-1] in ("main", "game", "worker")}
for name, waits in (("main", 8), ("game", 0), ("worker", 12)):
    total, waiting, running = threads[name]
    assert abs(total - 20) < 0.3 and abs(waiting - waits) < 0.6, (name, threads[name])
print("report: ok")
