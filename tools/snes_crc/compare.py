#!/usr/bin/env python3
"""Compare two dumps of one frame's hashed dot edges (tools/snes_crc's
core_F.bin against Mesen's mesen_F.bin, MNP_CRCDUMP): the first edge that
differs, and per line how many differ.

  compare.py core_F.bin mesen_F.bin [N]   (N: list up to N differing edges)
"""
import struct
import sys


def load(path):
    d = open(path, "rb").read()
    return [struct.unpack_from("<4H", d, i * 8) for i in range(len(d) // 8)]


def rgb(c):
    return f"{c:04x}(r{c & 31} g{(c >> 5) & 31} b{(c >> 10) & 31})"


def main(argv):
    a, b = load(argv[1]), load(argv[2])
    n = int(argv[3]) if len(argv) > 3 else 20
    print(f"edges: core {len(a)}, mesen {len(b)}")
    shown = 0
    lines = {}
    for i in range(min(len(a), len(b))):
        x, y = a[i], b[i]
        if x[:2] != y[:2] or x[3] != y[3]:
            print(f"edge {i}: position differs: core line {x[0]} dot {x[1]} rise {x[3]}, mesen line {y[0]} dot {y[1]} rise {y[3]}")
            return 1
        if x[2] != y[2]:
            lines.setdefault(x[0], []).append((x[1], x[3], x[2], y[2]))
            if shown < n:
                print(f"edge {i}: line {x[0]} dot {x[1]} {'rise' if x[3] else 'fall'}: core {rgb(x[2])} mesen {rgb(y[2])}")
                shown += 1
    if not lines:
        print("identical" if len(a) == len(b) else "identical as far as the shorter one goes")
        return 0 if len(a) == len(b) else 1
    print(f"{sum(len(v) for v in lines.values())} edges differ on {len(lines)} lines:")
    for ln in sorted(lines):
        v = lines[ln]
        print(f"  line {ln}: {len(v)} edges, dots {v[0][0]}..{v[-1][0]}")
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
