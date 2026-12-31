#!/bin/bash
# test_bsx_big.sh -- builds and runs test_bsx_big.cpp: a broadcast larger than
# 4 MiB taken whole (MesenCE's Core/Netplay/Mister/MnpBsxNet.cpp), against a
# server in the test on port 18563. The binary goes to a temporary folder.
# MESEN_SRC: another MesenCE tree than the one in this workspace.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; M="${MESEN_SRC:-$ROOT/MesenCE}"
OUT="$(mktemp -d)"; trap 'rm -rf "$OUT"' EXIT
${CXX:-clang++} -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I "$M/Core" -I "$M" -o "$OUT/test_bsx_big" \
	"$ROOT/tools/test_bsx_big.cpp" "$M/Core/Netplay/Mister/MnpBsxNet.cpp" "$M/Utilities/HttpClient.cpp" "$M/Utilities/UdpSocket.cpp" -pthread
"$OUT/test_bsx_big"
