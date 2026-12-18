#!/usr/bin/env bash
# Tiles dumped frames into one image, to look over a run at a glance.
#
# Usage: tools/dolphin/contact.sh FROM TO STEP OUT.png [COLUMNS] [TILE_WIDTH]
#   Frames FROM to TO, every STEP (framedump_N.png), COLUMNS across (default 5),
#   each scaled to TILE_WIDTH pixels wide (default 320). Needs ffmpeg.
#
# Environment:
#   NOT64_DOLPHIN_DIR   work folder of run.sh (default: .dolphin in the repo root)
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
WORK="${NOT64_DOLPHIN_DIR:-$REPO_ROOT/.dolphin}"
FRAMES="$WORK/user/Dump/Frames"

[[ $# -ge 4 ]] || { sed -n '2,10p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 1; }
FROM="$1"; TO="$2"; STEP="$3"; OUT="$4"; COLS="${5:-5}"; WIDTH="${6:-320}"

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
n=0
for f in $(seq "$FROM" "$STEP" "$TO"); do
	[[ -f "$FRAMES/framedump_$f.png" ]] || continue
	cp "$FRAMES/framedump_$f.png" "$TMP/$(printf %04d $n).png"
	n=$((n + 1))
done
[[ $n -gt 0 ]] || { echo "No frames between $FROM and $TO in $FRAMES" >&2; exit 1; }
ROWS=$(( (n + COLS - 1) / COLS ))
ffmpeg -loglevel error -y -i "$TMP/%04d.png" \
	-vf "scale=$WIDTH:-1,tile=${COLS}x${ROWS}" -frames:v 1 "$OUT"
echo "$n frames -> $OUT"
