#!/usr/bin/env python3
"""Turns a file of the engine's sampling profiler (prof_sample, prof_sample_dump) into tables.

    prof_report.py logs/prof_....prof --exe AnomalyDX11AVX.exe [--slow-ms 25] [--tree game]

The .pdb must lie next to the .exe, both from the same build as the game that wrote the file.
All times are milliseconds per frame. A sample stands for the time to its neighbours, half of the gap on
each side, not for an equal share of the capture: while all cores work the sampler gets none, and takes the
samples it missed in a row after that, so equal shares make parallel work too short and what follows it too
long. A function with n samples has a random error of about its time divided by sqrt(n).
The script tables count samples: those of Lua carry no time.
"""
import argparse
import bisect
import collections
import struct
import subprocess
import sys

MAIN, GAME, WAIT, LUA, COMPILED, CUT = 1, 2, 4, 8, 16, 32
SAMPLE = struct.Struct("<QIHH")


def read(path):
    """The capture as a dict; samples are (time, thread, flags, addresses), innermost address first."""
    cap = {"modules": [], "threads": {}, "frames": [], "symbols": {}, "lua": [], "luacall": [], "samples": []}
    with open(path, "rb") as f:
        if f.readline().split() != [b"xray-prof", b"1"]:
            sys.exit(path + ": not a file of prof_sample_dump")
        while True:
            line = f.readline()
            if not line:
                sys.exit(path + ": ends before the samples")
            key, _, rest = line.decode("utf-8", "replace").rstrip("\r\n").partition(" ")
            if key == "data":
                break
            if key == "module":
                base, size, exe, name = rest.split(" ", 3)
                cap["modules"].append((int(base, 16), int(size, 16), exe == "1", name))
            elif key == "thread":
                tid, cpu, name = rest.split(" ", 2)
                cap["threads"][int(tid)] = (float(cpu), name)
            elif key == "frame":
                time, number = rest.split()
                cap["frames"].append((int(time), int(number)))
            elif key == "symbol":
                pc, name = rest.split(" ", 1)
                cap["symbols"][int(pc, 16)] = name
            elif key == "lua":
                count, state, at, first, name, src = rest.split(" ", 5)
                cap["lua"].append((int(count), state, int(at), int(first), name, src))
            elif key == "luacall":
                count, thread, calls = rest.split(" ", 2)
                cap["luacall"].append((int(count), thread, calls.split("|")))
            elif key == "samples":
                cap["expected"] = int(rest)
            else:
                cap[key] = rest
        data = f.read()
    at = 0
    while at + SAMPLE.size <= len(data):
        time, tid, count, flags = SAMPLE.unpack_from(data, at)
        at += SAMPLE.size
        if at + 8 * count > len(data):
            break
        cap["samples"].append((time, tid, flags, struct.unpack_from("<%dQ" % count, data, at)))
        at += 8 * count
    if len(cap["samples"]) != cap["expected"]:
        print("! the file is cut off", file=sys.stderr)
    cap["modules"].sort()
    return cap


def short(name):
    """A function name without its parameter list."""
    if name.endswith(" const"):
        name = name[:-6]
    if not name.endswith(")"):
        return name
    depth = 0
    for i in range(len(name) - 1, 0, -1):
        depth += {")": 1, "(": -1}.get(name[i], 0)
        if depth == 0:
            return name[:i]
    return name


class Names:
    def __init__(self, cap, exe, symbolizer):
        self.modules = cap["modules"]
        self.bases = [m[0] for m in self.modules]
        self.symbols = cap["symbols"]
        self.exe = {}
        wanted = set()
        for _, _, _, pcs in cap["samples"]:
            for i, pc in enumerate(pcs):
                m = self.module(pc)
                if m and m[2]:
                    # A return address can already belong to the next line or function
                    wanted.add(pc - m[0] - (i > 0))
        if exe and wanted:
            self.symbolize(exe, symbolizer, sorted(wanted))

    def module(self, pc):
        i = bisect.bisect_right(self.bases, pc) - 1
        if i >= 0 and pc < self.modules[i][0] + self.modules[i][1]:
            return self.modules[i]
        return None

    def symbolize(self, exe, symbolizer, offsets):
        # --no-inlines: LLVM 21 crashes on the inline frames of the engine's pdb
        out = subprocess.run([symbolizer, "--obj=" + exe, "--relative-address", "--no-inlines"],
                             input="".join("0x%x\n" % o for o in offsets), stdout=subprocess.PIPE,
                             universal_newlines=True, check=True).stdout
        blocks = out.strip("\n").split("\n\n")
        if len(blocks) != len(offsets):
            sys.exit("%s: %d answers for %d addresses" % (symbolizer, len(blocks), len(offsets)))
        for offset, block in zip(offsets, blocks):
            name = block.split("\n")[0]
            if name.startswith(("lj_BC_", "lj_vm_", "lj_ff_", "lj_cont_", "lj_vmeta_", "lj_fff_")):
                name = "Lua, interpreter"
            self.exe[offset] = short(name) if name != "??" else "game+0x%x" % offset

    def name(self, pc, inner, flags):
        m = self.module(pc)
        if not m:
            return "Lua, compiled" if flags & COMPILED else "(code outside of all modules)"
        if m[2]:
            offset = pc - m[0] - (not inner)
            return self.exe.get(offset) or "game+0x%x" % offset
        return self.symbols.get(pc) or "%s+0x%x" % (m[3].replace("\\", "/").rsplit("/", 1)[-1], pc - m[0])

    def in_game(self, pc):
        m = self.module(pc)
        return bool(m and m[2])


def percentile(values, p):
    return sorted(values)[min(len(values) - 1, int(len(values) * p / 100))]


class Report:
    def __init__(self, cap, names, slow_ms):
        self.cap, self.names = cap, names
        samples = cap["samples"]
        ticks = [s[0] for s in samples if s[2] & MAIN]
        if len(ticks) < 2:
            sys.exit("no samples of the main thread")
        ms = 1000.0 / int(cap["frequency"])
        self.seconds = (ticks[-1] - ticks[0]) * ms / 1000
        self.tick = (ticks[-1] - ticks[0]) * ms / (len(ticks) - 1)

        # What each tick stands for: half of the gaps to the ticks before and after it
        self.ticks = ticks
        gaps = [(b - a) * ms for a, b in zip(ticks, ticks[1:])]
        self.spans = [(a + b) / 2 for a, b in zip([0.0] + gaps, gaps + [0.0])]
        self.held_up = sum(g for g in gaps if g > 3 * self.tick) / sum(gaps)

        # Frames that lie completely inside the samples; the last mark has no end
        marks = [f[0] for f in cap["frames"]]
        frames = [(a, b, (b - a) * ms) for a, b in zip(marks, marks[1:]) if a >= ticks[0] and b <= ticks[-1]]
        if not frames:
            sys.exit("no complete frame in the capture")
        self.all_frames = [f[2] for f in frames]
        kept = [f for f in frames if f[2] >= slow_ms]
        if not kept:
            sys.exit("no frame of %.1f ms or more" % slow_ms)
        self.frames = len(kept)
        starts = [f[0] for f in kept]

        # The other threads are not sampled in every tick, each of their samples stands for more time
        game_of, other_of = collections.Counter(), collections.Counter()
        for time, tid, flags, _ in samples:
            (game_of if flags & (GAME | MAIN) else other_of)[tid] += self.span(time)
        self.other = {t: max(0.0, self.seconds * 1000 - game_of[t]) / n for t, n in other_of.items() if n}

        self.groups = collections.defaultdict(collections.Counter)  # group -> (flags, addresses) -> ms per frame
        self.counts = collections.Counter()
        for time, tid, flags, pcs in samples:
            i = bisect.bisect_right(starts, time) - 1
            if i < 0 or time >= kept[i][1]:
                continue
            if flags & MAIN:
                group, weight = "main", self.span(time)
            elif flags & GAME:
                group, weight = "game", self.span(time)
            else:
                group, weight = cap["threads"].get(tid, (0, ""))[1] or "(unnamed threads)", self.span(time) * self.other.get(tid, 0.0)
            self.groups[group][(flags, pcs)] += weight / self.frames
            self.counts[group] += 1

    def span(self, time):
        """Milliseconds the tick stands for that took a sample at this time; it begins with the main thread."""
        return self.spans[max(0, bisect.bisect_right(self.ticks, time) - 1)]

    def stack(self, flags, pcs):
        """Function names, innermost first; neighbours with the same name are one."""
        out = []
        for i, pc in enumerate(pcs):
            name = self.names.name(pc, i == 0, flags)
            if not out or out[-1] != name:
                out.append(name)
        return out or ["(no address)"]

    def head(self):
        cap, fr = self.cap, self.all_frames
        print("Capture: %.1f s, %d frames, %.0f samples per second of the main thread, %d samples lost to the buffer, %s failed" % (
            self.seconds, len(fr), 1000 / self.tick, int(cap["overwritten"]), cap["failed"]))
        print("Sampler held up: %.1f%% of the time lies in gaps of more than three ticks (%.1f ms)" % (100 * self.held_up, 3 * self.tick))
        mean, largest = cap["suspended_us"].split()
        print("Cost: a sampled thread stood still for %s us per sample (longest %s us)" % (mean, largest))
        print("Frame ms: mean %.2f, median %.2f, 95%% %.2f, 99%% %.2f, longest %.2f" % (
            sum(fr) / len(fr), percentile(fr, 50), percentile(fr, 95), percentile(fr, 99), max(fr)))
        if self.frames != len(fr):
            print("Only the %d slow frames are counted below" % self.frames)

    def threads(self):
        print("\nThreads, ms per frame. 'game' is the GameThread job, on whichever pool thread runs it")
        print("%9s %9s %9s %9s %8s  %s" % ("total", "waiting", "running", "in Lua", "samples", "thread"))
        order = sorted(self.groups, key=lambda g: (g != "main", g != "game", g))
        for group in order:
            total = wait = lua = 0.0
            for (flags, _), w in self.groups[group].items():
                total += w
                wait += w if flags & WAIT else 0
                lua += w if flags & LUA else 0
            print("%9.3f %9.3f %9.3f %9.3f %8d  %s" % (total, wait, total - wait, lua, self.counts[group], group))
        cut = sum(1 for s in self.cap["samples"] if s[2] & CUT)
        print("%.1f%% of all stacks end early" % (100.0 * cut / len(self.cap["samples"])))
        end, start = int(self.cap["end"]), int(self.cap["start"])
        wall = (end - start) * 1000.0 / int(self.cap["frequency"])
        print("\nProcessor time by the system's own count, % of one core since the start (a check of 'running')")
        for tid, (cpu, name) in sorted(self.cap["threads"].items(), key=lambda t: -t[1][0])[:24]:
            print("%8.1f  %s (%d)" % (100 * cpu / wall, name or "(unnamed)", tid))

    def functions(self, group, top):
        own, inclusive, waits = collections.Counter(), collections.Counter(), collections.Counter()
        for (flags, pcs), w in self.groups[group].items():
            stack = self.stack(flags, pcs)
            if flags & WAIT:
                game = next((i for i, pc in enumerate(pcs) if self.names.in_game(pc)), None)
                where = stack[0] if game is None else self.names.name(pcs[game], game == 0, flags)
                waits[(where, stack[0])] += w
            else:
                own[stack[0]] += w
            for name in set(stack):
                inclusive[name] += w
        for title, table in (("own time (without waiting)", own), ("inclusive time (with waiting)", inclusive)):
            print("\n%s: %s, ms per frame" % (group, title))
            for name, w in table.most_common(top):
                print("%9.3f  %s" % (w, name))
        if waits:
            print("\n%s: waiting, ms per frame, by the game's function that waits" % group)
            for (where, call), w in waits.most_common(top):
                print("%9.3f  %s  [%s]" % (w, where, call))

    def tree(self, group, least):
        root = [0.0, 0.0, {}]
        for (flags, pcs), w in self.groups[group].items():
            stack = self.stack(flags, pcs)
            if flags & CUT:
                stack.append("(stack ends early)")
            node = root
            node[0] += w
            for name in reversed(stack):
                node = node[2].setdefault(name, [0.0, 0.0, {}])
                node[0] += w
            node[1] += w
        print("\n%s: call tree, ms per frame, down to %.2f (inclusive, own, function)" % (group, least))
        todo = [(root, "", 0)]
        while todo:
            node, name, depth = todo.pop()
            if name:
                print("%9.3f %9.3f  %s%s" % (node[0], node[1], "| " * (depth - 1), name))
            todo += [(n, k, depth + 1) for k, n in sorted(node[2].items(), key=lambda i: i[1][0]) if n[0] >= least]

    def lua(self, top):
        lines = self.cap["lua"]
        if not lines:
            return
        # Whole capture: these samples have no time of their own
        scale = self.tick / (self.seconds * 1000 / (sum(self.all_frames) / len(self.all_frames)))
        by_function, by_line, states = collections.Counter(), collections.Counter(), collections.Counter()
        for count, state, at, first, name, src in lines:
            by_function[(src, first, name)] += count
            by_line[(src, at, name)] += count
            states[state] += count
        what = {"I": "interpreted", "N": "compiled", "C": "in C functions", "G": "garbage collector", "J": "compiler"}
        print("\nScripts, all frames, ms per frame: " + ", ".join(
            "%s %.3f" % (what.get(s, s), c * scale) for s, c in states.most_common()))
        print("Compiled code counts for the function and line where its trace starts, functions it calls are part of it")
        for title, table in (("functions (file:first line)", by_function), ("lines", by_line)):
            print("\nScripts: %s, ms per frame" % title)
            for (src, at, name), count in table.most_common(top):
                print("%9.3f  %s:%d %s" % (count * scale, src, at, name))
        self.callers(scale)

    def callers(self, scale, least=0.01):
        """Interpreted scripts by the function the engine called and the four below it."""
        for thread, title in (("M", "main thread"), ("G", "game thread"), ("O", "other threads")):
            root = [0, {}]
            for count, where, calls in self.cap["luacall"]:
                if where == thread:
                    node = root
                    node[0] += count
                    for call in calls:
                        node = node[1].setdefault(call, [0, {}])
                        node[0] += count
            if not root[0]:
                continue
            print("\nScripts by caller: %s, ms per frame (%.3f)" % (title, root[0] * scale))
            todo = [(root, "", 0)]
            while todo:
                node, call, depth = todo.pop()
                if call:
                    name, first, src = call.split(":", 2)
                    print("%9.3f  %s%s:%s %s" % (node[0] * scale, "| " * (depth - 1), src, first, name))
                todo += [(n, k, depth + 1) for k, n in sorted(node[1].items(), key=lambda i: i[1][0]) if n[0] * scale >= least]


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("file")
    p.add_argument("--exe", help="the game's exe with its pdb next to it; without it only offsets are shown")
    p.add_argument("--symbolizer", default="/usr/bin/llvm-symbolizer-21")
    p.add_argument("--top", type=int, default=40, help="rows per table (40)")
    p.add_argument("--least", type=float, default=0.1, help="smallest entry of the call tree in ms per frame (0.1)")
    p.add_argument("--slow-ms", type=float, default=0, help="count only frames that took at least this long")
    p.add_argument("--tree", action="append", help="threads to show a call tree of (main); can be repeated")
    p.add_argument("--all", action="store_true", help="function tables for all threads, not only main and game")
    a = p.parse_args()
    cap = read(a.file)
    r = Report(cap, Names(cap, a.exe, a.symbolizer), a.slow_ms)
    r.head()
    r.threads()
    for group in ["main", "game"] + (sorted(set(r.groups) - {"main", "game"}) if a.all else []):
        if group in r.groups:
            r.functions(group, a.top)
    for group in a.tree or ["main"]:
        if group in r.groups:
            r.tree(group, a.least)
    r.lua(a.top)


if __name__ == "__main__":
    main()
