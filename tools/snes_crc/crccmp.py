#!/usr/bin/env python3
"""Compare Mesen's SNES frame CRCs (the solo test's MNP_CRCLOG) with the core's
(tools/snes_crc): M5s, SPEC 6.

  crccmp.py core.txt mesen.txt FRAMES [MINPERCENT]

Exact frames must have the core's CRC; moved ones one of the CRCs their force
blank moves give (a difference in either would end a session). Frames off by
the CPU's timing are compared with the moves too, and only counted (they never
end a session). At least MINPERCENT (default 0) of the frames must be exact
or moved. Prints PASS or FAIL (exit code 0 or 1).
"""
import sys
if len(sys.argv) < 4:
    print(__doc__)
    sys.exit(2)
if len(sys.argv) < 5:
    sys.argv.append("0")
import sys
TIMING = 2 | 64 | 128 | 256 | 512   # MisterSnesCrc::TimingReasons
core = {}
for l in open(sys.argv[1]):
    f = l.split()
    if f and f[0] == "crc": core[int(f[1])] = int(f[2], 16)
mesen = {}
for l in open(sys.argv[2]):
    head, *moves = l.split(";")
    f = head.split()
    if f and f[0] == "crc":
        mesen[int(f[1])] = (int(f[2], 16), int(f[3], 16), [[int(x, 16) for x in m.split()] for m in moves])
def matches(crc, moves, peer):
    # the core's CRC: Mesen's with each force blank change moved by one of its moves
    want = {crc ^ peer}
    for m in moves:
        want = {w ^ d for w in want for d in m}
    return 0 in want
n = int(sys.argv[3])
frames = [f for f in range(n + 1) if f in core and f in mesen]
exact = [f for f in frames if mesen[f][1] == 0 and not mesen[f][2]]
moved = [f for f in frames if mesen[f][1] == 0 and mesen[f][2]]
risky = [f for f in frames if mesen[f][1] and not (mesen[f][1] & ~TIMING)]
skipped = [f for f in frames if mesen[f][1] & ~TIMING]
wrong = [f for f in exact + moved if not matches(mesen[f][0], mesen[f][2], core[f])]
nominal = sum(1 for f in moved if core[f] == mesen[f][0])
riskyok = [f for f in risky if matches(mesen[f][0], mesen[f][2], core[f])]
run = longest = 0
for f in frames:
    if f in exact or f in moved: run = 0
    elif f in risky:
        run = 0 if f in riskyok else run + 1
        longest = max(longest, run)
reasons = {}
for f in risky + skipped: reasons[mesen[f][1]] = reasons.get(mesen[f][1], 0) + 1
print(f"{len(frames)} frames: {len(exact)} exact, {len(moved)} exact but for force blank changes ({nominal} without a move), "
      f"{len(wrong)} of these differ from the core; {len(risky)} off by the CPU's timing ({len(riskyok)} agree, "
      f"longest run of differing ones {longest}); {len(skipped)} not compared; reasons {dict(sorted(reasons.items()))}")
if wrong: print("exact or moved frames that differ:", sorted(wrong)[:20])
decisive = len(exact) + len(moved)
ok = len(frames) >= n and not wrong and 100.0 * decisive / max(1, len(frames)) >= float(sys.argv[4])
print("PASS" if ok else "FAIL")
sys.exit(0 if ok else 1)
