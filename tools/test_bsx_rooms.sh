#!/bin/bash
# test_bsx_rooms.sh -- builds and runs test_bsx_rooms.cpp: the BS-X room index
# parser and what picking each kind of line does in Mesen (MesenCE's
# Core/Netplay/Mister/MnpBsxNet.cpp). The binary goes to a temporary folder.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; M="$ROOT/MesenCE"
OUT="$(mktemp -d)"; trap 'rm -rf "$OUT"' EXIT
${CXX:-clang++} -std=c++17 -O1 -I "$M/Core" -I "$M" -o "$OUT/test_bsx_rooms" \
	"$ROOT/tools/test_bsx_rooms.cpp" "$M/Core/Netplay/Mister/MnpBsxNet.cpp" "$M/Utilities/HttpClient.cpp" "$M/Utilities/UdpSocket.cpp" -pthread
"$OUT/test_bsx_rooms"
