#!/bin/bash
# test_bsx_rt.sh -- builds and runs test_bsx_rt.cpp: the real-time channels
# (MesenCE's Core/Netplay/Mister/MnpBsxNet.cpp) against a server in the test,
# HTTP and UDP on port 18561. The binary goes to a temporary folder.
# MESEN_SRC: another MesenCE tree than the one in this workspace.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; M="${MESEN_SRC:-$ROOT/MesenCE}"
OUT="$(mktemp -d)"; trap 'rm -rf "$OUT"' EXIT
${CXX:-clang++} -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I "$M/Core" -I "$M" -o "$OUT/test_bsx_rt" \
	"$ROOT/tools/test_bsx_rt.cpp" "$M/Core/Netplay/Mister/MnpBsxNet.cpp" "$M/Utilities/HttpClient.cpp" "$M/Utilities/UdpSocket.cpp" -pthread
"$OUT/test_bsx_rt"
