#!/usr/bin/env python3
"""Read the recording Mesen saves after an SNES netplay desync
(NetplayRecordings/<game> <date> <time>.npr in Mesen's folder; SPEC 6).

  mnp_rec.py info REC.npr          the game, delay, frames, the first frame
                                   whose CRCs differ, and the CRCs around it
  mnp_rec.py pad REC.npr [--sim]   both players' inputs as an input file:
                                   "frame p1 p2" lines where they change, in
                                   netplay frame numbers (Mesen's MNP_SOLO and
                                   tools/snes_crc --pad); --sim: one frame later,
                                   as SNES_MiSTer/sim's snes_sim --pad counts

The file is the MiSTer's NPR3 (its SPEC 10.4: "NPR3", rom md5, delay, system,
frames, u16 joy[frames], crcs, u32 crc[crcs]; joy[j] is player 1's input in
frame j + delay, crc[k] Mesen's CRC of frame k), then Mesen's part "MNP1":
u32 desync frame (0xFFFFFFFF unknown), u32 frames, u16 p1[frames],
u16 p2[frames] (the inputs each frame started with), u32 n, {u32 crc,
u32 reasons}[n] (Mesen's CRCs; reasons 0 = exact, 0x80000000 = exact but for
where force blank changes, MisterSnesCrc::Reason otherwise), u32 m,
{u32 frame, u32 crc}[m] (the other side's CRCs as they came).
"""
import struct
import sys

REASONS = {1: "held colour unknown", 2: "force blank in the visible dots", 4: "hi-res",
           8: "interlace", 16: "overscan", 32: "not rendered", 64: "force blank near an edge",
           128: "many force blank changes", 256: "PPU write while drawing", 512: "HDMA table race",
           0x80000000: "force blank moved"}


def load(path):
    d = open(path, "rb").read()
    if d[:4] != b"NPR3":
        sys.exit(f"{path}: not an NPR3 recording")
    r = {"md5": d[4:20].hex(), "delay": d[20], "system": d[21]}
    off = 22
    (n,) = struct.unpack_from("<I", d, off); off += 4
    r["joy"] = list(struct.unpack_from(f"<{n}H", d, off)); off += 2 * n
    (m,) = struct.unpack_from("<I", d, off); off += 4
    r["crc"] = list(struct.unpack_from(f"<{m}I", d, off)); off += 4 * m
    if d[off:off + 4] != b"MNP1":
        sys.exit(f"{path}: no Mesen part (a MiSTer's own recording?)")
    off += 4
    r["desync"], f = struct.unpack_from("<II", d, off); off += 8
    r["p1"] = list(struct.unpack_from(f"<{f}H", d, off)); off += 2 * f
    r["p2"] = list(struct.unpack_from(f"<{f}H", d, off)); off += 2 * f
    (k,) = struct.unpack_from("<I", d, off); off += 4
    pairs = struct.unpack_from(f"<{2 * k}I", d, off); off += 8 * k
    r["mine"] = [(pairs[2 * i], pairs[2 * i + 1]) for i in range(k)]
    (p,) = struct.unpack_from("<I", d, off); off += 4
    peer = struct.unpack_from(f"<{2 * p}I", d, off)
    r["peer"] = {peer[2 * i]: peer[2 * i + 1] for i in range(p)}
    return r


def why(reasons):
    return ", ".join(t for b, t in REASONS.items() if reasons & b) or "exact"


def info(r):
    print(f"rom md5  {r['md5']}\ndelay    {r['delay']}\nframes   {len(r['p1'])} ({len(r['p1']) / 60.0988:.1f} s)")
    exact = sum(1 for c, x in r["mine"] if x == 0)
    moved = sum(1 for c, x in r["mine"] if x == 0x80000000)
    print(f"Mesen's CRCs {len(r['mine'])} ({exact} exact, {moved} exact but for force blank), the other side's {len(r['peer'])}")
    first = r["desync"]
    print("first frame whose CRCs differ: " + ("unknown" if first == 0xFFFFFFFF else str(first)))
    if first == 0xFFFFFFFF:
        return
    for f in range(max(0, first - 3), first + 4):
        mine = r["mine"][f] if f < len(r["mine"]) else None
        peer = r["peer"].get(f)
        inp = f"p1 {r['p1'][f]:03x} p2 {r['p2'][f]:03x}" if f < len(r["p1"]) else ""
        m = f"{mine[0]:08x} ({why(mine[1])})" if mine else "-"
        p = f"{peer:08x}" if peer is not None else "-"
        print(f"  frame {f}: {inp}  Mesen {m}  other side {p}{'  <-' if f == first else ''}")


def pad(r, sim):
    last = None
    for f, (a, b) in enumerate(zip(r["p1"], r["p2"])):
        if (a, b) != last:
            print(f"{f + (1 if sim else 0)} {a:03x} {b:03x}")
            last = (a, b)


def main(argv):
    if len(argv) >= 3 and argv[1] == "info":
        info(load(argv[2]))
        return 0
    if len(argv) >= 3 and argv[1] == "pad":
        pad(load(argv[2]), "--sim" in argv[3:])
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
