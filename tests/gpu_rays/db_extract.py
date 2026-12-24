#!/usr/bin/env python3
"""Copies single files out of a game archive (.db*), read only.

    db_extract.py ARCHIVE --list
    db_extract.py ARCHIVE levels/l01_escape/level.cform OUT

The formats are those of xrCore/LocatorAPI.cpp (chunks, file table) and xrCore/LzHuf.cpp (packed table).
Packed files need liblzo2.so.2.
"""
import ctypes
import re
import struct
import sys

SRC = __file__.rsplit("/", 1)[0] + "/../../src/xrCore/LzHuf.cpp"
N, F, THRESHOLD = 4096, 60, 2
N_CHAR = 256 - THRESHOLD + F
T = N_CHAR * 2 - 1
R = T - 1


def table(name):
    text = open(SRC, encoding="latin-1").read()
    body = re.search(r"u8 %s\[256\]\s*=\s*\{(.*?)\};" % name, text, re.S).group(1)
    values = [int(v, 16) for v in re.findall(r"0x[0-9A-Fa-f]+", body)]
    assert len(values) == 256
    return values


def lzhuf(data):
    d_code, d_len = table("d_code"), table("d_len")
    size = struct.unpack_from("<I", data)[0]
    bits, at = int.from_bytes(b"", "big"), 0
    stream = bytes(data[4:]) + b"\0" * 8
    pos = 0  # in bits

    freq = [1] * N_CHAR + [0] * (T + 1 - N_CHAR)
    son = [i + T for i in range(N_CHAR)] + [0] * (T - N_CHAR)
    prnt = [0] * T + list(range(N_CHAR)) + [0]
    i, j = 0, N_CHAR
    while j <= R:
        freq[j] = freq[i] + freq[i + 1]
        son[j] = i
        prnt[i] = prnt[i + 1] = j
        i += 2
        j += 1
    freq[T] = 0xffff
    prnt[R] = 0

    def reconst():
        j = 0
        for i in range(T):
            if son[i] >= T:
                freq[j] = (freq[i] + 1) // 2
                son[j] = son[i]
                j += 1
        i = 0
        for j in range(N_CHAR, T):
            f = freq[i] + freq[i + 1]
            k = j - 1
            while f < freq[k]:
                k -= 1
            k += 1
            freq[k + 1:j + 1] = freq[k:j]
            freq[k] = f
            son[k + 1:j + 1] = son[k:j]
            son[k] = i
            i += 2
        for i in range(T):
            k = son[i]
            prnt[k] = i
            if k < T:
                prnt[k + 1] = i

    out = bytearray(b" " * (N - F))  # what the window starts with
    start = len(out)
    while len(out) - start < size:
        c = son[R]
        while c < T:
            c = son[c + ((stream[pos >> 3] >> (7 - (pos & 7))) & 1)]
            pos += 1
        c -= T
        if freq[R] == 0x4000:
            reconst()
        n = prnt[c + T]
        while True:
            freq[n] += 1
            k = freq[n]
            l = n + 1
            if k > freq[l]:
                l += 1
                while k > freq[l]:
                    l += 1
                l -= 1
                freq[n] = freq[l]
                freq[l] = k
                i = son[n]
                prnt[i] = l
                if i < T:
                    prnt[i + 1] = l
                j = son[l]
                son[l] = i
                prnt[j] = n
                if j < T:
                    prnt[j + 1] = n
                son[n] = j
                n = l
            n = prnt[n]
            if not n:
                break
        if c < 256:
            out.append(c)
            continue
        i = (((stream[pos >> 3] << 8) | stream[(pos >> 3) + 1]) >> (8 - (pos & 7))) & 0xff
        pos += 8
        upper = d_code[i] << 6
        for _ in range(d_len[i] - 2):
            i = (i << 1) + ((stream[pos >> 3] >> (7 - (pos & 7))) & 1)
            pos += 1
        back = (upper | (i & 0x3f)) + 1
        for _ in range(c - 255 + THRESHOLD):
            # Before the start the window repeats every N bytes
            out.append(out[-back] if back <= len(out) else 0x20)
    return bytes(out[start:start + size])


def files(f):
    f.seek(0)
    while True:
        head = f.read(8)
        if len(head) < 8:
            sys.exit("no file table in the archive")
        kind, size = struct.unpack("<II", head)
        if kind & 0x7fffffff == 1:
            data = f.read(size)
            if kind >> 31:
                data = lzhuf(data)
            break
        f.seek(size, 1)
    at = 0
    while at < len(data):
        n = struct.unpack_from("<H", data, at)[0]
        real, packed, _ = struct.unpack_from("<III", data, at + 2)
        name = data[at + 14:at + 2 + n - 4].decode("cp1251").replace("\\", "/")
        yield name, struct.unpack_from("<I", data, at + 2 + n - 4)[0], real, packed
        at += 2 + n


def main():
    with open(sys.argv[1], "rb") as f:
        if sys.argv[2] == "--list":
            for name, ptr, real, packed in files(f):
                print("%10d %10d  %s" % (real, packed, name))
            return
        for name, ptr, real, packed in files(f):
            if name.lower().endswith(sys.argv[2].lower()):
                f.seek(ptr)
                data = f.read(packed)
                if real != packed:
                    lzo, out, size = ctypes.CDLL("liblzo2.so.2"), ctypes.create_string_buffer(real), ctypes.c_size_t(real)
                    if lzo.lzo1x_decompress_safe(data, ctypes.c_size_t(packed), out, ctypes.byref(size), None) or size.value != real:
                        sys.exit(name + ": does not unpack")
                    data = out.raw
                with open(sys.argv[3], "wb") as o:
                    o.write(data)
                return
        sys.exit("not in the archive: " + sys.argv[2])


if __name__ == "__main__":
    main()
