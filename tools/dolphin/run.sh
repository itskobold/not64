#!/usr/bin/env bash
# Runs a not64 build in Dolphin for a set time, dumping every frame, with audio
# off. See tools/dolphin/README.md.
#
# Usage: tools/dolphin/run.sh [-d DOL] ROM SECONDS [Key=Value ...]
#   env INPUT="600 610 START;900 910 A": button presses by VI (DOLPHIN_LOG builds)
#   env DOLPHIN_ARGS="-C Dolphin.Core.AccurateCPUCache=True": more Dolphin options
#   -d DOL        the build to run (default: wii64-glN64.dol in the repo root)
#   ROM           an N64 ROM; copied to the virtual SD card's ROMS/N64 folder
#   SECONDS       how long to run before Dolphin is closed
#   Key=Value     not64 settings for this run, over the defaults below
#                 (settings.cfg keys: FBTex=0, FPS=0, Core=2, ...)
#
# Environment:
#   DOLPHIN             the Dolphin binary (default: the macOS app)
#   NOT64_DOLPHIN_DIR   work folder (default: .dolphin in the repo root)
#   OVERCLOCK           Dolphin's CPU clock multiplier (default 4.0). Use 1.0
#                       to measure speed at a real Wii's clock
#   DUMP_FRAMES         0 to skip dumping frames (default 1)
#   DUMP_AUDIO          1 to dump the audio output to Dump/Audio (default 0)
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
DOLPHIN="${DOLPHIN:-/Applications/Dolphin.app/Contents/MacOS/Dolphin}"
WORK="${NOT64_DOLPHIN_DIR:-$REPO_ROOT/.dolphin}"
DOL="$REPO_ROOT/wii64-glN64.dol"
OVERCLOCK="${OVERCLOCK:-4.0}"
DUMP_FRAMES="${DUMP_FRAMES:-1}"
if [[ "$DUMP_FRAMES" == 1 ]]; then DUMP=True; else DUMP=False; fi
if [[ "${DUMP_AUDIO:-0}" == 1 ]]; then DUMPA=True; else DUMPA=False; fi

usage() { sed -n '2,20p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit "${1:-0}"; }

while getopts "d:h" opt; do
	case "$opt" in
		d) DOL="$OPTARG" ;;
		h) usage 0 ;;
		*) usage 1 ;;
	esac
done
shift $((OPTIND - 1))
[[ $# -ge 2 ]] || usage 1
ROM="$1"; SECS="$2"; shift 2

[[ -x "$DOLPHIN" ]] || { echo "Dolphin not found at $DOLPHIN (set DOLPHIN)" >&2; exit 1; }
[[ -f "$DOL" ]] || { echo "No build at $DOL" >&2; exit 1; }
[[ -f "$ROM" ]] || { echo "No ROM at $ROM" >&2; exit 1; }

USER_DIR="$WORK/user"
SD="$WORK/sd"
mkdir -p "$USER_DIR/Config" "$SD/ROMS/N64" "$SD/not64/saves"

# The ROM, on the virtual SD card (a clone on APFS: no extra space)
ROM_NAME="$(basename "$ROM")"
if ! cmp -s "$ROM" "$SD/ROMS/N64/$ROM_NAME"; then
	cp -c "$ROM" "$SD/ROMS/N64/$ROM_NAME" 2>/dev/null || cp "$ROM" "$SD/ROMS/N64/$ROM_NAME"
fi

# not64's settings: straight into the game, framebuffer textures on, the FPS
#   counter shown, and no save files touched. Key=Value arguments override
declare -a KEYS=(SkipMenu Core FBTex FPS AutoLoadSave AutoSave)
declare -a VALS=(1 1 1 1 0 0)
for kv in "$@"; do
	key="${kv%%=*}"; val="${kv#*=}"
	found=0
	for i in "${!KEYS[@]}"; do
		if [[ "${KEYS[$i]}" == "$key" ]]; then VALS[$i]="$val"; found=1; fi
	done
	if [[ $found -eq 0 ]]; then KEYS+=("$key"); VALS+=("$val"); fi
done
{
	for i in "${!KEYS[@]}"; do echo "${KEYS[$i]} = ${VALS[$i]}"; done
	echo "rompath = \"sd:/ROMS/N64/$ROM_NAME\""
} > "$SD/not64/settings.cfg"

# Scripted input (DOLPHIN_LOG builds): INPUT="FROM TO BUTTON...;..." becomes
#   sd:/not64/input.txt, player 1's only input (see gc_input/input.c)
rm -f "$SD/not64/input.txt"
if [[ -n "${INPUT:-}" ]]; then
	tr ';' '\n' <<< "$INPUT" > "$SD/not64/input.txt"
fi

# Dolphin's settings, rewritten each run. The SD card is synced from $SD.
#   EFBToTextureEnable = False: EFB copies must reach emulated RAM, as they do
#   on a Wii (the framebuffer copy back to RDRAM reads them with the CPU)
cat > "$USER_DIR/Config/Dolphin.ini" <<EOF
[Core]
WiiSDCard = True
WiiSDCardAllowWrites = True
WiiSDCardEnableFolderSync = True
[General]
WiiSDCardSyncFolder = $SD/
[Interface]
UsePanicHandlers = False
ConfirmStop = False
[Analytics]
Enabled = False
PermissionAsked = True
[DSP]
Backend = No Audio Output
Volume = 0
EOF
cat > "$USER_DIR/Config/GFX.ini" <<EOF
[Hacks]
EFBToTextureEnable = False
EOF
# dlog() output (DOLPHIN_LOG=1 builds) arrives as OSREPORT
cat > "$USER_DIR/Config/Logger.ini" <<EOF
[Options]
Verbosity = 4
WriteToFile = True
WriteToConsole = False
WriteToWindow = False
[Logs]
OSREPORT = True
OSREPORT_HLE = True
BOOT = True
VIDEO = True
COMMANDPROCESSOR = True
GPFIFO = True
EOF

rm -rf "$USER_DIR/Dump" "$USER_DIR/Logs"

# MMU on: games that use the TLB (GoldenEye) need it. The 4x overclock lets
#   the emulator run at full speed while every frame is dumped
"$DOLPHIN" -u "$USER_DIR" -b -e "$DOL" \
	-C Dolphin.Movie.DumpFrames=$DUMP -C Dolphin.Movie.DumpFramesSilent=True \
	-C Dolphin.Core.OverclockEnable=True -C Dolphin.Core.Overclock=$OVERCLOCK \
	-C Dolphin.Core.MMU=True \
	-C "Dolphin.DSP.Backend=No Audio Output" -C Dolphin.DSP.Volume=0 \
	-C Dolphin.DSP.DumpAudio=$DUMPA -C Dolphin.DSP.DumpAudioSilent=True \
	${DOLPHIN_ARGS:-} \
	> "$WORK/dolphin-out.txt" 2>&1 &
PID=$!
sleep "$SECS"
kill "$PID" 2>/dev/null || true
sleep 2
kill -9 "$PID" 2>/dev/null || true
wait "$PID" 2>/dev/null || true

FRAMES="$USER_DIR/Dump/Frames"
LOG="$USER_DIR/Logs/dolphin.log"
echo "frames: $(ls "$FRAMES" 2>/dev/null | wc -l | tr -d ' ') in $FRAMES"
if [[ -f "$LOG" ]]; then
	echo "log:    $(grep -c OSREPORT "$LOG" || true) OSREPORT lines in $LOG"
fi
