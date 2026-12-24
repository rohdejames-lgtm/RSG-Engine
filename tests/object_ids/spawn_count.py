#!/usr/bin/env python3
"""What an all.spawn uses of the engine's limits (docs/object-ids.md). Reads graph versions 10, 13 and 14."""
import collections, mmap, struct, sys

NOBODY = 65535
TOP = 1048575


def chunks(b, o, e):
    while o + 8 <= e:
        t, s = struct.unpack_from('<II', b, o)
        yield t, o + 8, o + 8 + s
        o += 8 + s


def text(b, p):
    q = b.find(b'\0', p)
    return b[p:q].decode('latin1'), q + 1


def wide_id(b, p):
    v = struct.unpack_from('<H', b, p)[0]
    if v == 0xFFFE and p + 6 <= len(b):
        m = struct.unpack_from('<I', b, p + 2)[0]
        if m >> 20 == 0xA5A and ((m & TOP) == 0xFFFE or (m & TOP) > NOBODY):
            return m & TOP
    return v


def main(name):
    with open(name, 'rb') as f:
        d = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    top = {t: (a, b) for t, a, b in chunks(d, 0, len(d))}

    sub = {t: (x, y) for t, x, y in chunks(d, *top[1])}
    sections, highest = collections.Counter(), -1
    for _, x, y in chunks(d, *sub[1]):
        part = {t: (q, r) for t, q, r in chunks(d, x, y)}
        highest = max(highest, wide_id(d, part[0][0]))
        packet = next(chunks(d, *part[1]))[1]
        sections[text(d, packet + 4)[0]] += 1
    n = sum(sections.values())
    print(f'spawn templates: {n}, highest id {highest}: {100 * n / 65535:.1f}% of the stock object ids, {100 * n / TOP:.1f}% of {TOP}')
    print('  most frequent:', ', '.join(f'{k} {v}' for k, v in sections.most_common(10)))

    p, end = top[4]
    version = d[p]
    wide = version == 14
    vertices, edges, points = struct.unpack_from('<III' if wide else '<HII', d, p + 1)
    p += 1 + (12 if wide else 10) + 16
    count = d[p]
    p += 1
    levels = {}
    for _ in range(count):
        level, p = text(d, p)
        ident = d[p + 12]
        _, p = text(d, p + 13)
        p += 16
        levels[ident] = level
    print(f'game graph version {version}: {vertices} travel points ({100 * vertices / 65535:.1f}% of 65535), {edges} edges, {points} death points, {count} levels')
    p += vertices * (44 if wide else 42) + edges * (8 if wide else 6) + points * 20
    nodes, size = 0, 0
    for ident in sorted(levels):
        s = struct.unpack_from('<I', d, p)[0]
        if s > 4:
            k = struct.unpack_from('<I', d, p + 8)[0]
            nodes += k
            print(f'  {ident:3} {levels[ident]}: {k} AI nodes, cross table {s} bytes')
        else:
            print(f'  {ident:3} {levels[ident]}: cross table in level.gct')
        size += s
        p += s
    print(f'cross tables: {size} bytes for {nodes} AI nodes; all.spawn {len(d)} bytes, {100 * len(d) / 2**31:.1f}% of 2 GB')
    if p != end:
        print(f'! {end - p} bytes behind the last cross table')


main(sys.argv[1])
