#!/bin/bash
# test_bsx_town.sh DIR [SCENARIO...] -- the BS-X town's room index end to end
# (SPEC 8, S3). The BS-X BIOS runs in a headless Mesen with the broadcast of a
# local netplay-server (MESEN_BSX), walks into Broadcast Station (building 2,
# its list "games" or "rooms") and downloads the list's first line, driven by
# the MiSTer project's tools/bsx_mesen (walk.lua, drive.lua). Scenarios
# (default: the NES ones), run one after the other:
#   hostnes   a server game: Mesen gets it from the server and hosts it (the server lists the room)
#   joinnes   a room another headless Mesen hosts: Mesen gets its game from the server and joins
#   gb2p      a Game Boy 2P room (a MiSTer's registration, made up here): only the OSD message
#   nogame    a room whose game is nowhere: the OSD message, the BIOS goes on
#   folder    the same room, its game in the game folder under another name: Mesen joins
#   hostsnes, joinsnes   hostnes and joinnes with SNESROM (an SNES game; none is shipped)
# Env: BIOS (the BS-X BIOS, required), SERVER (a netplay-server binary), MESEN
# (default "dotnet" with the build's Mesen.dll), NESROM (default NetPong),
# BSXM (the MiSTer project's tools/bsx_mesen), PORT (default 18210).
# Each Mesen has its own home in DIR with settings made up here (the test
# server on 127.0.0.1, a made-up key and names); the OSD's messages go to its
# log. Limits: at most two Mesens at once (a host and the BS-X), each with a
# 1 GB managed heap, no core or crash dumps, killed after at most 180 s; a
# scenario starts only with 4 GB of memory available. Exit status: the FAILs.
set -uo pipefail
T="$(mkdir -p "$1" && cd "$1" && pwd)"; shift
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SCEN=${*:-hostnes joinnes gb2p nogame folder}
: "${BIOS:?BIOS=<the BS-X BIOS>}"
SERVER=${SERVER:-$HOME/netplay/netplay-server-dotnet/publish/netplay-server-linux-amd64}
MESEN=${MESEN:-dotnet $ROOT/MesenCE/bin/linux-x64/Release/Mesen.dll}
NESROM=${NESROM:-$HOME/netplay/netpong/netpong.nes}
BSXM=${BSXM:-$HOME/netplay/tools/bsx_mesen}
PORT=${PORT:-18210}; KEY=testkey; URL="http://127.0.0.1:$PORT"
FAILS=0

prlimit --pid $$ --core=1:1   # (1 byte, not 0: a core_pattern that is a pipe ignores 0)
export DOTNET_DbgEnableMiniDump=0 DOTNET_EnableCrashReport=0 DOTNET_GCHeapHardLimit=0x40000000

# the server's folder: games in roms/ (NES) and roms_snes/SNES/, the town in bsx/
S="$T/server"; rm -rf "$S" "$T/gamefolder"; mkdir -p "$S/roms" "$S/roms_snes/SNES" "$S/bsx" "$T/gamefolder/sub"
printf 'port=%s\nkey=%s\nroms=roms\nbsx=on\nadmin=off\ntls=off\nmembers=off\nevents=off\nupdates=off\npublic_page=yes\n' $PORT $KEY > "$S/netplay-server.ini"
cp "$NESROM" "$S/roms/game.nes"
[ -n "${SNESROM:-}" ] && cp "$SNESROM" "$S/roms_snes/SNES/game.sfc"
# a copy of the NES game with another md5 (its last byte changed) that the server does not have
python3 -I -c 'import sys; b = bytearray(open(sys.argv[1], "rb").read()); b[-1] ^= 1; open(sys.argv[2], "wb").write(b)' "$NESROM" "$T/other.nes"
cp "$T/other.nes" "$T/gamefolder/sub/my copy.nes"

# a Mesen home with settings of its own: the test server, a controller in
# port 1, no recent games, Lua file access, RAM all zeros, the OSD's messages
# to the log (key mappings are not needed: Lua and MNP_TESTPAD give the input)
home() {   # DIR [GAMEFOLDER]
	mkdir -p "$1/.config/MesenCE/Firmware"
	cp "$BIOS" "$1/.config/MesenCE/Firmware/BS-X.bin"
	python3 -I - "$1/.config/MesenCE/settings.json" "127.0.0.1:$PORT" $KEY "${2:-}" <<'PY'
import json, sys
s = {"Version": "2.2.1", "ConfigUpgrade": 5,
     "Snes": {"Port1": {"Type": "SnesController"}, "RamPowerOnState": "AllZeros", "EnableRandomPowerOnState": False, "BsxUseCustomTime": False},
     "Nes": {"Port1": {"Type": "NesController"}},
     "Preferences": {"DisableOsd": True},
     "Debug": {"ScriptWindow": {"AllowIoOsAccess": True, "ScriptTimeout": 100}},
     "MisterNetplay": {"Server": sys.argv[2], "Key": sys.argv[3], "Name": "Tester", "Delay": 4, "Direct": True, "Port": 7845,
                       "JoinAddress": "", "GameFolder": sys.argv[4], "Satellaview": True},
     "RecentFiles": {"Items": []}}
json.dump(s, open(sys.argv[1], "w"))
PY
}

# stream 1's tunes (but the town status, $0123: once, when it comes back
# after a line's channel) and Mesen's new log lines, with the frame
cat > "$T/watch.lua" <<'EOF'
local frame, lo, seen, away = 0, 0, 0, false
emu.addEventCallback(function()
  frame = frame + 1
  if frame % 30 == 0 then
    local log = emu.getLogWindowLog()
    if #log > seen then
      for line in string.gmatch(string.sub(log, seen + 1), "[^\n]+") do print(string.format("frame %d: log %s", frame, line)) end
      seen = #log
    end
  end
end, emu.eventType.endFrame)
for _, bank in ipairs({0x000000, 0x800000}) do
  emu.addMemoryCallback(function(a, v) lo = v end, emu.callbackType.write, bank + 0x2188, bank + 0x2188)
  emu.addMemoryCallback(function(a, v)
    local ch = (v & 0x3F) << 8 | lo
    if ch ~= 0x0123 then print(string.format("frame %d: stream 1 channel %04X", frame, ch)) end
    if ch > 0x0124 then away = true end
    if ch == 0x0123 and away then print(string.format("frame %d: stream 1 back on the town status", frame)); away = false end
  end, emu.callbackType.write, bank + 0x2189, bank + 0x2189)
end
EOF
printf 'local n = 0\nemu.addEventCallback(function()\n  n = n + 1\n  if n == 100000 then emu.stop(0) end\nend, emu.eventType.endFrame)\n' > "$T/run.lua"

memory() {   # stop the whole test when less than 4 GB is available
	local avail; avail=$(free -m | awk '/^Mem:/ { print $7 }')
	if [ "$avail" -lt 4096 ]; then echo "STOP: only $avail MB of memory available (4096 needed)"; exit 99; fi
}
server() {   # LIST ROMS: the server with building 2's list LIST and its games from ROMS
	printf '{"source":"town","welcome":"Room index test","buildings":[{"building":2,"name":"Test","message":"Test list","face":16,"shop":false,"list":"%s"}]}\n' "$1" > "$S/bsx/town.json"
	sed -i "s|^roms=.*|roms=$2|" "$S/netplay-server.ini"
	(cd "$S" && exec timeout -k 5 300 "$SERVER" -config "$S/netplay-server.ini") > "$T/$SC.server.log" 2>&1 &
	SRV=$!; sleep 2
}
# stop the processes started (each a timeout wrapper or a script, with its child)
stop() { for p in "$@"; do pkill -P "$p" 2>/dev/null; kill "$p" 2>/dev/null; done; wait "$@" 2>/dev/null; }
# nothing of this test may run on into the next scenario
leftovers() {
	local left; left=$(ps -eo pid=,args= | awk -v t="$T/" 'index($0, t) && !/awk -v t=/ && !/test_bsx_town/')
	[ -z "$left" ] || { echo "STOP: still running after $SC:"; echo "$left"; exit 98; }
}
rooms() { curl -s -m 5 "$URL/rooms?key=$KEY" | tr '\t' ' '; }
waitroom() { for i in $(seq 1 30); do [ -n "$(rooms)" ] && return; sleep 1; done; }
pass() { echo "  PASS: $*"; }
fail() { echo "  FAIL: $*"; FAILS=$((FAILS + 1)); }

# the BS-X: the town at frame 3000, into building 2, its first line downloaded at about frame 3995
bsx() {   # SECONDS END [GAMEFOLDER]
	local d="$T/$SC"; rm -rf "$d"; mkdir -p "$d"; home "$d/home" "${3:-}"; cp "$BIOS" "$d/bsx.sfc"
	(cd "$d" && HOME="$d/home" MNP_TESTPAD=2 MNP_TESTLOG="$d/join.log" BSXM_DIR="$BSXM/" OUT="$d/shot" EXTRA="$T/watch.lua" \
		MESEN_BSX="server=127.0.0.1:$PORT;key=$KEY;name=Tester" \
		MASH="780-2400/30:start+a 2700-3300/60:a 3900-4300/45:a" PRESS="2420:start 2450:a 4500:a 4600:a 4700:a" \
		WALK="3000:240,200;240,310;166,310;166,280" AFTER="up a a" SHOTS="4450 5400" END="$2" \
		exec timeout -k 5 $(($1 + 30)) $MESEN --testRunner --timeout="$1" "$BSXM/main.lua" "$d/bsx.sfc") 2>&1 |
		grep -v 'Uninitialized memory read' > "$d/mesen.log"
	BSXRC=${PIPESTATUS[0]}   # 0: stopped by drive.lua at END (the BIOS ran on), 255: the runner's own timeout, 124/137: killed
	echo "  runner exit $BSXRC"
	grep -h 'stream 1 \|log \[Satellaview\]' "$d/mesen.log" | grep -v 'channel 0000\|channel 012[124]' | sed 's/^/  /'
	grep -h '^# .*Netplay:' "$d/join.log" 2>/dev/null | sed 's/^# [0-9]* /  /' | head -4
}

# a headless Mesen hosting ROM through the server, as player 1 (player name HostMesen)
host() {   # ROM
	local d="$T/$SC.host"; rm -rf "$d"; mkdir -p "$d"; home "$d/home"
	(cd "$d" && HOME="$d/home" MNP_TESTPAD=1 MNP_TESTLOG="$d/host.log" \
		MESEN_NETPLAY="mode=host;server=127.0.0.1:$PORT;key=$KEY;name=HostMesen;delay=3" \
		exec timeout -k 5 175 $MESEN --testRunner --timeout=150 "$T/run.lua" "$1" > /dev/null 2>&1) &
	HOST=$!
}

# both sides played the same inputs and RAM on every frame (as tools/test_pair.sh)
same() {
	local h="$T/$SC.host/host.log" j="$T/$SC/join.log"
	grep -v '^#' "$h" | cut -d' ' -f1-4 > "$T/h"; grep -v '^#' "$j" | cut -d' ' -f1-4 > "$T/j"
	local n m k; n=$(wc -l < "$T/h"); m=$(wc -l < "$T/j"); k=$((n < m ? n : m))
	if [ $k -gt 100 ] && diff -q <(head -n $k "$T/h") <(head -n $k "$T/j") > /dev/null; then pass "the same for $k frames"; else fail "different or too short ($k frames)"; fi
}

for SC in $SCEN; do
	echo "== $SC"
	memory
	case $SC in
	hostnes|hostsnes)
		[ $SC = hostnes ] && server games roms || server games roms_snes
		# (the room lasts while that Mesen runs: the rooms are looked at during the run)
		(for i in $(seq 1 90); do rooms; sleep 2; done > "$T/$SC.rooms") & POLL=$!
		bsx 90 99999
		stop $POLL
		r=$(grep -m1 ' Tester ' "$T/$SC.rooms"); echo "  rooms: $r"
		[[ "$r" == *" waiting "*" Tester "* ]] && pass "Mesen hosts the server's game" || fail "no room"
		stop $SRV ;;
	joinnes|joinsnes|nogame|folder)
		rom="$S/roms/game.nes"; roms=roms
		[ $SC = joinsnes ] && { rom="$S/roms_snes/SNES/game.sfc"; roms=roms_snes; }
		[ $SC = nogame ] || [ $SC = folder ] && rom="$T/other.nes"
		server rooms $roms; host "$rom"; waitroom; echo "  room: $(rooms)"
		if [ $SC = nogame ]; then
			bsx 90 5400
			grep -q 'log \[Satellaview\] .* is not on the server' "$T/$SC/mesen.log" && grep -q 'back on the town status' "$T/$SC/mesen.log" && [ $BSXRC -eq 0 ] &&
				pass "the message, the BIOS back in the town" || fail "no message, or the BIOS did not go on"
		else
			bsx 100 99999 $([ $SC = folder ] && echo "$T/gamefolder")
			same
		fi
		stop $HOST $SRV ;;
	gb2p)
		server rooms roms
		timeout -k 5 200 python3 -I - $PORT $KEY > "$T/gb2p.fake.log" 2>&1 <<'PY' &
import socket, sys, time
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", 0))
reg = "\t".join(["NPS1 REG", sys.argv[2], "c0ffee12", "host", "FakeMister", "127.0.0.1:%d" % s.getsockname()[1],
	"GB2P", "0123456789abcdef0123456789abcdef", "Tetris (World).gb"]).encode()
for i in range(90):
	s.sendto(reg, ("127.0.0.1", int(sys.argv[1]))); time.sleep(2)
PY
		FAKE=$!; waitroom; echo "  room: $(rooms)"
		bsx 90 5400
		grep -q 'log \[Satellaview\] That room is a GB2P game: join it from a MiSTer.' "$T/$SC/mesen.log" && grep -q 'back on the town status' "$T/$SC/mesen.log" && [ $BSXRC -eq 0 ] &&
			pass "the message, the BIOS back in the town" || fail "no message, or the BIOS did not go on"
		stop $FAKE $SRV ;;
	*) fail "no scenario $SC" ;;
	esac
	sleep 1; leftovers
done
echo "$FAILS failed"
exit $FAILS
