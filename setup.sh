#!/usr/bin/env bash
# Sets up the source tree next to this script:
#   MesenCE/   upstream MesenCE at the base commit, branch "netplay" with patches/ applied
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
URL="${MESEN_URL:-https://github.com/nesdev-org/MesenCE.git}"

# The patches were written against this upstream commit (MesenCE 2.2.1).
BASE=20ba206cef5ba207c21203176d02cb9f43dda9fb

if [ ! -d "$here/MesenCE/.git" ]; then
	git clone "$URL" "$here/MesenCE"
fi
cd "$here/MesenCE"
git fetch --quiet origin
if git rev-parse --verify --quiet netplay >/dev/null; then
	echo "MesenCE: branch netplay already exists, leaving it alone"
else
	git checkout -b netplay "$BASE"
	if compgen -G "$here/patches/*.patch" >/dev/null; then
		git am --3way "$here"/patches/*.patch
	fi
	echo "MesenCE: branch netplay created on $BASE"
fi
echo "Done. Building: see README.md."
