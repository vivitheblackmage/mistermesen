#!/bin/bash
# test_pair.sh DIR [SECONDS] -- two headless Mesens play each other (host + join).
# Prints frames, frame rate and long gaps per side, and whether both saw the
# same inputs and the same CPU RAM on every frame (MNP_TESTLOG).
#   HOSTCFG/JOINCFG  MESEN_NETPLAY for each side (default: direct IP on 127.0.0.1:47900)
#   ROM              game (default: NetPong from the MiSTer project); an SNES game plays SNES netplay
#   MESEN            the Mesen to run (default: the build's launcher; "dotnet .../Mesen.dll" works too)
#   NOLUA=" "        run without the Lua stop script
T=$1; SEC=${2:-20}; mkdir -p $T
M=${MESEN:-$(cd "$(dirname "$0")/.." && pwd)/MesenCE/bin/linux-x64/Release/Mesen}; R=${ROM:-$HOME/netplay/netpong/netpong.nes}
printf 'local n = 0\nemu.addEventCallback(function()\n  n = n + 1\n  if n == 100000 then emu.stop(0) end\nend, emu.eventType.endFrame)\n' > $T/run.lua
env MNP_QUIET=1 ${HOSTENV:-} MESEN_NETPLAY="${HOSTCFG:-mode=host;port=47900;delay=3}" MNP_TESTPAD=1 MNP_TESTLOG=$T/host.log timeout $((SEC+10)) $M --testRunner --timeout=$SEC ${NOLUA:-$T/run.lua} $R > /dev/null 2>&1 & hp=$!
sleep 1
env MNP_QUIET=1 ${JOINENV:-} MESEN_NETPLAY="${JOINCFG:-mode=join;peer=127.0.0.1;port=47900;delay=3}" MNP_TESTPAD=2 MNP_TESTLOG=$T/join.log timeout $((SEC+10)) $M --testRunner --timeout=$SEC ${NOLUA:-$T/run.lua} $R > /dev/null 2>&1 & jp=$!
wait $hp $jp 2>/dev/null
for s in host join; do grep -v '^#' $T/$s.log | awk -v s=$s 'NR==1{t0=$5} {n++; t=$5; if(NR>1 && $8>50) g++; if($8>mg && NR>1) mg=$8} END{printf "%s: %d frames, %.1f fps, gaps>50ms %d (max %d ms)\n", s, n, (t>t0)?n*1000/(t-t0):0, g, mg}'; done
grep -v '^#' $T/host.log | cut -d' ' -f1-4 > $T/h; grep -v '^#' $T/join.log | cut -d' ' -f1-4 > $T/j
n=$(wc -l < $T/h); m=$(wc -l < $T/j); k=$((n<m?n:m)); if [ $k -gt 0 ] && diff -q <(head -n $k $T/h) <(head -n $k $T/j) >/dev/null; then echo "IDENTICAL for $k frames"; else echo "DIFFERENT or empty (k=$k)"; fi
# player 2's controller must reach the game on both sides (Mesen has none on port 2 by default)
for s in host join; do
	miss=$(grep -v '^#' $T/$s.log | awk 'NR>1 && $9!=1' | wc -l)
	[ "$miss" -eq 0 ] && echo "$s: player 2 controller polled every frame" || echo "$s: PLAYER 2 CONTROLLER MISSING on $miss frames"
done
