#!/bin/bash
# test_snes_crc.sh DIR ROM PAD FRAMES -- M5s: Mesen's SNES frame CRC against the
# MiSTer SNES core's (SPEC 6). The same game and inputs in the core's
# simulation (tools/snes_crc: the netplay module's own CRC for every frame)
# and in headless Mesen (the solo test, MNP_SOLO + MNP_CRCLOG).
#   PAD: "frame p1 p2" lines (decimal, hex, hex) in netplay frame numbers
#   Passes when the core's CRC is Mesen's for every frame Mesen marks exact,
#   and one of those its force blank moves give for every frame exact but for
#   where force blank changes (SPEC 6); frames off by the CPU's timing are
#   counted; at least MINEXACT (default 0) per cent of the frames must be
#   exact or moved.
#   DIR/core.txt is kept: a second run with the same DIR reuses it (the
#   simulation takes about 1.5 s a frame).
#   MESEN: the Mesen to run (default: dotnet with the build's Mesen.dll).
#   DUMP=F,F,...: both sides' edges of those frames (tools/snes_crc/compare.py).
# One Mesen and one simulation at a time, no core dumps, at most 1 GB of heap.
set -u
D=$1; ROM=$2; PAD=$3; N=$4
ROOT=$(cd "$(dirname "$0")/.." && pwd)
MESEN=${MESEN:-dotnet $ROOT/MesenCE/bin/linux-x64/Release/Mesen.dll}
SIMCRC=${SIMCRC:-$ROOT/tools/snes_crc/build/snes_crc}
mkdir -p "$D/mesen/home/.config/MesenCE" "$D/dump"
ulimit -c 0
memory() {
	local avail; avail=$(free -m | awk '/^Mem:/ { print $7 }')
	[ "$avail" -ge 4096 ] || { echo "STOP: only $avail MB of memory available (4096 needed)"; exit 99; }
}

# the core: its CRC of every frame (kept for the next run)
if ! [ -s "$D/core.txt" ] || ! grep -q "^crc $N " "$D/core.txt"; then
	memory
	dump=(); [ -n "${DUMP:-}" ] && dump=(--dump "$DUMP" "$D/dump")
	timeout -k 5 $((N * 4 + 300)) "$SIMCRC" "$ROM" --frames "$N" --pad "$PAD" "${dump[@]}" > "$D/core.txt" 2> "$D/core.err"
	grep -q "^crc $N " "$D/core.txt" || { echo "FAIL: the simulation stopped early (see $D/core.err)"; exit 1; }
	grep -q "MODEL DIFFERS" "$D/core.txt" && echo "note: snes_crc's own model differs from the module somewhere"
fi

# Mesen: a home of its own with what a session sets (no random power-on state,
# RAM zeros as the simulation's, NTSC, the audio clock Real, Gauss, two
# controllers); the OSD off
python3 -I - "$D/mesen/home/.config/MesenCE/settings.json" <<'PY'
import json, sys
s = {"Version": "2.2.1", "ConfigUpgrade": 5,
     "Snes": {"Port1": {"Type": "SnesController"}, "Port2": {"Type": "SnesController"},
              "RamPowerOnState": "AllZeros", "EnableRandomPowerOnState": False, "Region": "Ntsc",
              "SpcClockSpeedAdjustment": 70, "InterpolationType": "Gauss", "GsuClockSpeed": 100,
              "PpuExtraScanlinesBeforeNmi": 0, "PpuExtraScanlinesAfterNmi": 0},
     "Preferences": {"DisableOsd": True},
     "RecentFiles": {"Items": []}}
json.dump(s, open(sys.argv[1], "w"))
PY
printf 'local n = 0\nemu.addEventCallback(function()\n  n = n + 1\n  if n == %d then emu.stop(0) end\nend, emu.eventType.endFrame)\n' $((N + 3)) > "$D/mesen/stop.lua"
memory
rm -f "$D/mesen/crc.txt"
(cd "$D/mesen" && env HOME="$D/mesen/home" DOTNET_DbgEnableMiniDump=0 DOTNET_EnableCrashReport=0 DOTNET_GCHeapHardLimit=0x40000000 \
	MNP_SOLO="$PAD" MNP_CRCLOG="$D/mesen/crc.txt" ${DUMP:+MNP_CRCDUMP="$DUMP:$D/dump"} \
	timeout -k 5 $((N / 20 + 90)) $MESEN --testRunner --timeout=$((N / 20 + 60)) "$D/mesen/stop.lua" "$ROM" > "$D/mesen/out.txt" 2>&1)

python3 -I "$ROOT/tools/snes_crc/crccmp.py" "$D/core.txt" "$D/mesen/crc.txt" "$N" "${MINEXACT:-0}"
