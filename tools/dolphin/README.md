# Dolphin test harness

Runs a not64 build in Dolphin, unattended, for a set time: it boots straight
into a ROM, dumps every frame as a PNG, and keeps the log. Audio is off. It is
how the GoldenEye and Banjo-Kazooie rendering fixes were found and checked
before testing on a Wii.

## Needs

- Dolphin, at `/Applications/Dolphin.app` (or set `DOLPHIN` to its binary)
- The Docker toolchain that `./build.sh` uses
- `ffmpeg`, for `contact.sh`
- Your own ROMs: none are in the repo

## Running

```sh
./build.sh wii
tools/dolphin/run.sh ~/ROMs/"GoldenEye 007 (USA).z64" 90
tools/dolphin/contact.sh 0 3000 150 /tmp/sheet.png
```

`run.sh [-d DOL] ROM SECONDS [Key=Value ...]` copies the ROM to a virtual SD
card, writes `sd:/not64/settings.cfg`, runs Dolphin for SECONDS, then closes
it. Each run clears the previous frames and log.

- Frames: `.dolphin/user/Dump/Frames/framedump_N.png`
- Log: `.dolphin/user/Logs/dolphin.log`
- Virtual SD card: `.dolphin/sd/` (`not64/settings.cfg`, `ROMS/N64/`)

`.dolphin/` is gitignored; set `NOT64_DOLPHIN_DIR` to keep it elsewhere.

The not64 settings default to `SkipMenu = 1`, `Core = 1` (dynarec),
`FBTex = 1`, `FPS = 1`, and no automatic save loading or saving, so runs leave
save files alone. Change them per run with `Key=Value` arguments, e.g.
`FBTex=0` or `Core=2` (pure interpreter). Any `settings.cfg` key works.

## Logging from the emulator

A build made with `DOLPHIN_LOG=1` logs through `dlog()` (printf-style, one line
per call; see `main/dolphin_log.h`), as do `printf` and `stderr`. Dolphin
writes it to the log as `OSREPORT` lines:

```sh
./build.sh clean && ./build.sh wii DOLPHIN_LOG=1
tools/dolphin/run.sh ROM 60
grep OSREPORT .dolphin/user/Logs/dolphin.log
```

Clean when switching between logging and normal builds: the flag changes no
file, so `make` would keep objects built the other way. Don't ship a logging
build.

To trace something, include `../main/dolphin_log.h` in the file, call `dlog()`
under `#ifdef DOLPHIN_LOG`, and keep the output small: log one display list
(count them in `RSP_ProcessDList`), or the first few hits of a condition.
Heavy logging slows emulation and shifts timing.

## Pressing buttons, and other Dolphin options

A `DOLPHIN_LOG=1` build can play scripted input: `INPUT` lists presses as
`FROM TO BUTTON...`, in VIs since the game started, separated by `;`. While a
script is given it is player 1's only input. Buttons: `A B Z START L R UP DOWN
LEFT RIGHT CU CD CL CR`, and `X=n`, `Y=n` for the stick.

```sh
# Banjo-Kazooie: past "Press Start" to the file screen, then a new game
INPUT="4200 4212 START;4260 4272 START;5200 5212 A" tools/dolphin/run.sh ROM 200
```

`DOLPHIN_ARGS` adds Dolphin options, for example to run closer to a real
console:

- `-C Dolphin.Core.CPUCore=0`: the interpreter instead of the JIT (slow)
- `-C Dolphin.Core.AccurateCPUCache=True`: emulate the data cache
- `-C Dolphin.Core.FallbackRegion=2 -C SYSCONF.IPL.E60=False -C SYSCONF.IPL.AR=True`:
  a European (PAL 50 Hz), 16:9 Wii

Only one run at a time: runs share `.dolphin/` (frames, log, SD card).

## Measuring speed

A `DOLPHIN_LOG=1` build also logs `BENCH vi=N ms=T frames=F` every 300 VIs:
the Wii time taken to reach VI N, and the frames drawn by then. Run at a real
Wii's clock, with no frame limit and no frame dumps, and compare T at the same
N between builds:

```sh
OVERCLOCK=1.0 DUMP_FRAMES=0 tools/dolphin/run.sh ROM 60 LimitVIs=0 FPS=0
grep -o 'BENCH.*' .dolphin/user/Logs/dolphin.log
```

Banjo-Kazooie's intro is deterministic (runs agree within 0.1%), GoldenEye's
less so. Dolphin's timing is an approximation of the Wii's (it doesn't model
the caches), so confirm a speed-up on a Wii. Equal frame counts at each VI
between builds are a quick sign that the emulation still behaves the same.

## Dolphin settings, and why

- **MMU on.** GoldenEye runs code from TLB-mapped memory; without the MMU it
  hangs.
- **4x CPU overclock.** Keeps the game at full speed while every frame is
  dumped. Frame numbers then roughly match emulated VIs: in a game that draws
  one display list per frame, frame N is about display list N.
- **"Store EFB Copies to Texture Only" off** (`EFBToTextureEnable = False`).
  With it on, Dolphin keeps EFB copies on the GPU only, and the CPU reads
  stale memory. On a Wii the copies always land in RAM: not64 relies on it to
  copy frames back to RDRAM (Banjo-Kazooie's jigsaw transition).
- **No audio output.**

## What Dolphin doesn't show

Dolphin doesn't emulate the CPU data cache or GX's texture cache, so it
forgives a missing `DCFlushRange` or `GX_InvalidateTexAll` that would show up
on a Wii. A Dolphin pass is a first check: confirm fixes on hardware.

Dolphin opens a window while it runs. If it has focus, keystrokes reach the
game: keep your hands off it, or runs drift (menus opened, files selected).
