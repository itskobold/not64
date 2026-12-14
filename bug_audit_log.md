# Not64 Full Codebase Bug Audit Log

> [!NOTE]
> Full static code audit of `the repository` targeting 32-bit PowerPC big-endian (Wii / GameCube) built with modern `devkitPPC` (GCC 16.2.0) and `libogc-rice` / `libogc2` (`Makefile.menu2_wii`, `Makefile.menu2_gc`; `-Ofast -flto=auto`). Scope is every source file compiled into the menu2 Wii/GC builds plus the in-repo headers they include (vendored OpenGL headers excluded). Every entry below was verified directly against source files and line ranges.

## Executive Summary

- **Files Audited**: 276
- **Total Bugs Logged**: **63** (`5` Critical, `22` High, `24` Medium, `12` Low)
- **Status**: `63 / 63` fixed (`0` open)

### Findings by Subsystem

| Subsystem | Files | Total | Critical | High | Medium | Low |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [1. R4300 CPU Core, Pure Interpreter, Exceptions & Interrupts](#1-r4300-cpu-core-pure-interpreter-exceptions--interrupts) | 21 | **14** | 1 | 5 | 7 | 1 |
| [2. PowerPC Dynamic Recompiler (Dynarec) & Code Cache](#2-powerpc-dynamic-recompiler-dynarec--code-cache) | 23 | **9** | 1 | 1 | 6 | 1 |
| [3. Memory Map, TLB, DMA, PIF, FlashRAM & ARAM](#3-memory-map-tlb-dma-pif-flashram--aram) | 18 | **5** | 1 | 3 | 1 | 0 |
| [4. RSP High-Level Emulation (Audio Lists, JPEG, MP3, MusyX)](#4-rsp-high-level-emulation-audio-lists-jpeg-mp3-musyx) | 27 | **3** | 0 | 2 | 1 | 0 |
| [5. glN64 Display-List Processing & Microcode (RSP/gSP/gDP/GBI)](#5-gln64-display-list-processing--microcode-rspgspgdpgbi) | 39 | **6** | 0 | 3 | 2 | 1 |
| [6. glN64 GX Rendering, Texture Cache, Framebuffers & VI](#6-gln64-gx-rendering-texture-cache-framebuffers--vi) | 28 | **4** | 0 | 1 | 1 | 2 |
| [7. Audio Output (AESND) & Controller Input](#7-audio-output-aesnd--controller-input) | 12 | **3** | 0 | 1 | 1 | 1 |
| [8. Main Loop, ROM Loading & Caches, Savestates, MEM2, Wii VM & Drivers](#8-main-loop-rom-loading--caches-savestates-mem2-wii-vm--drivers) | 30 | **12** | 2 | 4 | 3 | 3 |
| [9. File Browsers & Storage Backends (libfat, SMB, DVD, Memory Card)](#9-file-browsers--storage-backends-libfat-smb-dvd-memory-card) | 12 | **4** | 0 | 2 | 1 | 1 |
| [10. libgui Framework & Menu System](#10-libgui-framework--menu-system) | 66 | **3** | 0 | 0 | 1 | 2 |
| **Total** | **276** | **63** | **5** | **22** | **24** | **12** |

### Findings by Category

| Category | Count |
| --- | ---: |
| `memory-safety` | 36 |
| `emulation-accuracy` | 12 |
| `logic-bug` | 9 |
| `dynarec` | 2 |
| `resource-leak` | 2 |
| `concurrency` | 1 |
| `undefined-behavior` | 1 |

## Critical Findings Quick Index

| ID | Subsystem | Location | Category | Summary |
| --- | --- | --- | --- | --- |
| **BUG-001** | `cpu_core` | [pure_interp.c:1032-1036](file://r4300/pure_interp.c#L1032-L1036) | `memory-safety` | TLBWR odd-page write mapping uses i>>2 instead of i>>12 in the USE_TLB_CACHE path, corrupting the ARAM-backed TLB caches on GameCube |
| **BUG-015** | `ppc_dynarec` | [Recomp-Cache-Heap.c:200-216, 242-263, 288-311, 331-340](file://r4300/Recomp-Cache-Heap.c#L200-L216) | `memory-safety` | Cache eviction (release) can free the function its caller is still using, causing use-after-free and writes into freed JIT code |
| **BUG-024** | `memory_tlb_pif` | [dma.c:293-331, 333-361](file://gc_memory/dma.c#L293-L331) | `memory-safety` | SP and SI DMA have no bounds on SP memory or RDRAM, giving guest-controlled out-of-bounds reads and writes |
| **BUG-045** | `main_rom_saves` | [MEM2.h:71-104](file://gc_memory/MEM2.h#L71-L104) | `memory-safety` | The large-MEM2 ROM cache starts at BLOCKS_HI, overlapping the 4 MB RecompCache metadata heap |
| **BUG-046** | `main_rom_saves` | [savestates_gc.c:236-246](file://main/savestates_gc.c#L236-L246) | `memory-safety` | Savestate event-queue loader overflows the 1 KB stack buffer on truncated or corrupt files |

---

## 1. R4300 CPU Core, Pure Interpreter, Exceptions & Interrupts

**Files reviewed (21)** · **Bugs: 14** (Critical: 1, High: 5, Medium: 7, Low: 1)

### BUG-001 — `[CRITICAL]` `[memory-safety]` TLBWR odd-page write mapping uses i>>2 instead of i>>12 in the USE_TLB_CACHE path, corrupting the ARAM-backed TLB caches on GameCube

- **Status**: `[x] Fixed`
- **Location**: [pure_interp.c:1032-1036](file://r4300/pure_interp.c#L1032-L1036) (`r4300/pure_interp.c`) — `TLBWR`
- **Details**: In the `USE_TLB_CACHE` branch of `TLBWR()`, the dirty odd-page loop calls `TLBCache_set_w(i>>2, ...)` while every other mapping loop (and the `tlb_LUT_w[i>>12]` branch right below it) uses the page number `i>>12`. `TLBCache_set()` (`gc_memory/TLB-Cache.c:88-93`) derives an ARAM block address from `page*4` with no range check, so `page = i>>2` (up to 0x3FFFFFFF) produces ARAM offsets far beyond the 4 MB write-cache window at `TLB_W_CACHE_ADDR` (0x400000).
- **Impact**: GameCube build only (`-DUSE_TLB_CACHE`). Every TLBWR that maps a dirty odd page writes a bogus entry into ARAM: for user-segment addresses the computed block lands inside the TLB *read* cache region (0x800000+) or other ARAM users (ROM/block caches), while the real write mapping for the page is never installed. Games that use TLBWR (e.g. Goldeneye, Perfect Dark, Conker) take spurious TLB refill exceptions on stores and suffer random ARAM corruption.
- **Suggested Fix**: Change the call to `TLBCache_set_w(i>>12, ...)`. Also add an assertion or mask (`page & 0xFFFFF`) in `TLBCache_set()`/`TLBCache_get()` so an out-of-range page cannot produce an ARAM address outside the cache window.

### BUG-002 — `[HIGH]` `[memory-safety]` Unmasked Wired register makes TLBWR compute an out-of-range Random index and write past tlb_e[32]

- **Status**: `[x] Fixed`
- **Location**: [pure_interp.c:934-939, 1145-1148](file://r4300/pure_interp.c#L934-L939) (`r4300/pure_interp.c`) — `TLBWR / MTC0`
- **Details**: `MTC0` stores `Wired = rrt;` with no `& 0x3F` (or `& 0x1F`) mask. `TLBWR()` then computes `Random = (Count / count_per_op % (32 - Wired)) + Wired;` using `unsigned long` arithmetic. When the guest writes Wired >= 32, `32 - Wired` wraps to a huge unsigned value (or is 0 when Wired == 32, a division by zero that PowerPC `divwu` silently turns into garbage), so `Random` becomes `Count/count_per_op + Wired`, a value far above 31. Every following `tlb_e[Random]` access is out of bounds.
- **Impact**: A guest (or a corrupted savestate) that writes Wired >= 32 makes TLBWR write ~80 bytes of TLB state into arbitrary BSS beyond `tlb_e[32]`. That corrupts emulator globals and can crash or hang the console.
- **Suggested Fix**: Mask on write (`Wired = rrt & 0x3F;`) and clamp in TLBWR: `unsigned w = Wired & 0x1F; Random = w + (Count / count_per_op) % (32 - w);`, then index `tlb_e[Random & 0x1F]`.

### BUG-003 — `[HIGH]` `[logic-bug]` Config/argv accept Core=0 (cached interpreter), which crashes immediately in PPC_DYNAREC builds

- **Status**: `[x] Fixed`
- **Location**: [main_gc-menu2.cpp:163](file://main/main_gc-menu2.cpp#L163) (`main/main_gc-menu2.cpp`) — `OPTIONS["Core"]`
- **Details**: The settings table accepts `Core` values from `DYNACORE_INTERPRETER` (0) to `DYNACORE_PURE_INTERP` (2). In a `PPC_DYNAREC` build the cached interpreter does not exist: `go()` takes the `!dynacore` path (`r4300/r4300.c:1589-1644`), where `init_blocks()` sets `PC = malloc(sizeof(precomp_instr))` (uninitialised, `r4300.c:1573`) and the loop then calls `PC->ops()`, an indirect call through a garbage pointer.
- **Impact**: A `settings.cfg` or `argv` value of `Core=0` (hand-edited, left over from an older build, or corrupted) makes the console jump to a random address as soon as a ROM is started.
- **Suggested Fix**: Set the minimum for `Core` to `DYNACORE_DYNAREC`, and in `go()` treat `dynacore == 0` as dynarec (or pure interpreter) under `PPC_DYNAREC`.

### BUG-004 — `[HIGH]` `[memory-safety]` queue_free pool-range check scales by sizeof twice, so heap nodes are pushed into the pool and qstackindex underflows

- **Status**: `[x] Fixed`
- **Location**: [interupt.c:55-76](file://r4300/interupt.c#L55-L76) (`r4300/interupt.c`) — `queue_malloc / queue_free`
- **Details**: `queue_free()` decides whether a node came from the static pool with `qToFree >= qbase + sizeof(interupt_queue) * QUEUE_SIZE`. Because `qbase` is an `interupt_queue*`, the addition is already scaled, so the upper bound is `qbase + 96` elements, not `qbase + 8`. When the event queue grows past 8 entries, `queue_malloc()` falls back to `malloc()`. If that heap node lies within ~1 KB above `qbase` (likely, since both come from the same heap), `queue_free()` treats it as a pool node and runs `qstackindex--`. Once the pool has drained back to index 0, the decrement wraps the unsigned index to 0xFFFFFFFF and `qstack[qstackindex] = qToFree` writes 4 bytes before `qstack[]`.
- **Impact**: More than 8 pending events (VI+COMPARE+SPECIAL+SI+PI+AI+SP+DP+CHECK, or a savestate with many queued events) corrupts the static data just before `qstack` (typically `q`/`qbase`), loses pool nodes, and ends in a crash or a stuck interrupt queue.
- **Suggested Fix**: Compare against `qbase + QUEUE_SIZE`, and assert `qstackindex > 0` before decrementing. Better still, make the pool large enough for every event type (e.g. 16 entries) and drop the malloc fallback.

### BUG-005 — `[HIGH]` `[logic-bug]` BREAK spins forever on a GameCube-pad poll that is never refreshed, and never advances the PC

- **Status**: `[x] Fixed`
- **Location**: [pure_interp.c:167-186](file://r4300/pure_interp.c#L167-L186) (`r4300/pure_interp.c`) — `BREAK`
- **Details**: `DUMP_ON_BREAK` is defined unconditionally. `BREAK()` prints the registers and then spins on `while(!(PAD_ButtonsHeld(0) & PAD_BUTTON_A));`. `PAD_ButtonsHeld()` only returns the snapshot taken by the last `PAD_ScanPads()`, which nothing calls inside the loop, so the condition can never change. Even if it did, `BREAK()` returns without advancing `interp_addr` or raising a Breakpoint exception, so the same BREAK runs again. The dynarec interprets BREAK (`INTERPRET_BREAK` in `ppc/Interpreter.h`), so this path is live in every core.
- **Impact**: IDO-compiled games emit `break 7` after integer divides to catch division by zero. Any game that divides by zero, and any homebrew that uses BREAK, hard-locks the Wii/GameCube with no way back to the menu.
- **Suggested Fix**: Remove the debug dump (or guard it with `#ifdef DEBUGON`). Implement the architected behaviour: `Cause = 9 << 2; exception_general();`.

### BUG-006 — `[HIGH]` `[emulation-accuracy]` FPU rounding modes are no-ops on PowerPC, so ROUND/CEIL/FLOOR/CVT all truncate in the interpreter

- **Status**: `[x] Fixed`
- **Location**: [pure_interp.c:1432-1505, 1782-1855, 2155-2176](file://r4300/pure_interp.c#L1432-L1505) (`r4300/pure_interp.c`) — `ROUND/CEIL/FLOOR/CVT (S/D)`
- **Details**: `set_round()`, `set_ceil()`, `set_floor()`, `set_trunc()` and `set_rounding()` expand to `((void)0)` on non-x86 (`r4300/macros.h:115-121`), and `CTC1` only updates the unused `rounding_mode` variable. Every `ROUND_*`, `CEIL_*`, `FLOOR_*`, `CVT_W_*` and `CVT_L_*` therefore does a plain C float-to-int conversion, which truncates toward zero. The result ignores the instruction's rounding direction and the FCR31 RM field. Out-of-range values also invoke C undefined behaviour.
- **Impact**: In pure-interpreter mode, floor/ceil/round of negative or fractional values are off by one (e.g. FLOOR.W.S of -0.5 gives 0 instead of -1), which breaks collision, camera and timer code in many games.
- **Suggested Fix**: Use `lrintf`/`llrint` after `fesetround()`, or call `floorf`/`ceilf`/`nearbyintf` explicitly for the fixed-mode opcodes. For CVT, honour `FCR31 & 3` by programming the PPC FPSCR RN field (`mtfsfi`) as the dynarec does.

### BUG-007 — `[MEDIUM]` `[memory-safety]` TLBWI indexes tlb_e[32] with Index & 0x3F, allowing out-of-bounds TLB writes

- **Status**: `[x] Fixed`
- **Location**: [pure_interp.c:818-931, 1120-1130](file://r4300/pure_interp.c#L818-L931) (`r4300/pure_interp.c`) — `TLBWI / MTC0`
- **Details**: `TLBWI()` uses `tlb_e[Index&0x3F]` everywhere, but `tlb_e` has only 32 entries. `MTC0` to Index stores `rrt & 0x8000003F`, and when bit 5 is set it only prints a message and sets `stop=1`; the out-of-range value is still stored. Under the dynarec, `stop` is not checked until the next interrupt check, so a TLBWI in the same block runs with Index 32-63. `TLBR()` correctly masks with `0x1F`.
- **Impact**: An Index of 32-63 writes TLB entries past the end of `tlb_e[]`, corrupting the globals that follow it, and also installs mappings that TLBP/TLBR can never see.
- **Suggested Fix**: Use `Index & 0x1F` in TLBWI (matching TLBR), and mask on MTC0: `Index = rrt & 0x8000001F;`.

### BUG-008 — `[MEDIUM]` `[resource-leak]` pure_interpreter() leaks a precomp_instr allocation on every resume from the menu

- **Status**: `[x] Fixed`
- **Location**: [pure_interp.c:3254-3300](file://r4300/pure_interp.c#L3254-L3300) (`r4300/pure_interp.c`) — `pure_interpreter / interprete_section`
- **Details**: `pure_interpreter()` runs `PC = malloc(sizeof(precomp_instr));` every time `go()` is entered with `dynacore == 2`, which happens on every return from the menu. The previous `PC` is never freed, and `cpu_deinit()` (`r4300.c:1943`) frees `PC` only `if (dynacore)`, after `go()` has already restored `dynacore = 2`. `interprete_section()` has the same unconditional malloc. The malloc result is also never checked for NULL before `PC->addr` is written.
- **Impact**: There is a small heap leak on each menu round-trip in pure-interpreter mode, and a NULL dereference if the heap is exhausted.
- **Suggested Fix**: Allocate `PC` once: `if (!PC) PC = malloc(...)`, check the result, and free it in `cpu_deinit()` whatever the core type.

### BUG-009 — `[MEDIUM]` `[emulation-accuracy]` MULT multiplies full 64-bit registers, and DIV/DDIV have undefined INT_MIN/-1 and wrong divide-by-zero results

- **Status**: `[x] Fixed`
- **Location**: [pure_interp.c:230-273, 349-369](file://r4300/pure_interp.c#L230-L273) (`r4300/pure_interp.c`) — `MULT / DIV / DIVU / DDIV / DDIVU`
- **Details**: `MULT` computes `temp = rrs * rrt` on the full 64-bit register values instead of the sign-extended low 32 bits (`(s64)(s32)rrs * (s64)(s32)rrt`). If the upper halves are not proper sign extensions, the result is wrong, and the signed 64x64 multiply can overflow (undefined behaviour). `DIV` evaluates `rrs32 / rrt32` with no guard for `INT32_MIN / -1` (undefined behaviour; `divw` gives an undefined result on Gekko), and `DDIV` has the same problem for `INT64_MIN / -1`. On a zero divisor all four divides only `printf` and leave HI/LO unchanged, whereas the VR4300 produces LO = (rs<0 ? 1 : -1) (all ones for DIVU), HI = rs.
- **Impact**: Games that rely on hardware divide-by-zero results (e.g. some fixed-point math in Mario Kart 64 and Turok) compute wrong values in pure-interpreter mode and when the dynarec falls back to the interpreter.
- **Suggested Fix**: Use 32-bit sign-extended operands for MULT, special-case `rt == -1` with `rs == INT_MIN`, and implement the architected divide-by-zero results for DIV/DIVU/DDIV/DDIVU.

### BUG-010 — `[MEDIUM]` `[emulation-accuracy]` MFC0 of Random and MTC0 of a non-zero Cause halt emulation instead of being emulated

- **Status**: `[x] Fixed`
- **Location**: [pure_interp.c:1099-1113, 1177-1187](file://r4300/pure_interp.c#L1099-L1113) (`r4300/pure_interp.c`) — `MFC0 / MTC0`
- **Details**: `MFC0` case 1 (Random) prints "lecture de Random", sets `stop=1` and falls through. `MTC0` to Cause with any non-zero value (the software-interrupt bits IP0/IP1 are writable on the VR4300) prints and sets `stop=1`. MFC0 of Count also returns a stale value because `update_count()` is not called first.
- **Impact**: Any game or library that reads Random (used as an RNG seed by some titles) or raises a software interrupt freezes in the pure interpreter and in dynarec interpreter fallbacks.
- **Suggested Fix**: For Random, return `Wired + (Count/count_per_op) % (32-Wired)`. For Cause, accept writes to bits 8-9: `Cause = (Cause & ~0x300) | (rrt & 0x300); check_interupt();`. Call `update_count()` before reading Count.

### BUG-011 — `[MEDIUM]` `[emulation-accuracy]` Signalling FPU compares halt emulation when an operand is NaN

- **Status**: `[x] Fixed`
- **Location**: [pure_interp.c:1577-1697, 1927-2047](file://r4300/pure_interp.c#L1577-L1697) (`r4300/pure_interp.c`) — `C_SF/C_NGLE/C_SEQ/C_NGL/C_LT/C_NGE/C_LE/C_NGT`
- **Details**: The eight signalling compare predicates (`C.SF` through `C.NGT`, for both S and D) print "Invalid operation exception in C opcode" and set `stop=1` whenever either operand is NaN. Per the VR4300 manual they should set the Invalid cause/flag bits in FCR31 and raise an FP exception only if the Invalid enable bit is set. With exceptions disabled (the usual case) they just produce a false result. IDO emits `c.lt.s`/`c.le.s` for ordinary `<` and `<=`.
- **Impact**: Any game that compares an uninitialised or NaN float with `<` or `<=` freezes in pure-interpreter mode.
- **Suggested Fix**: Set FCR31 cause/flag bit V (0x10040) and, only if enable bit 0x800 is set, raise the FPE exception. Otherwise clear the condition bit and continue.

### BUG-012 — `[MEDIUM]` `[emulation-accuracy]` Partial-word stores ignore a failed read and still write, causing a second TLB exception and a corrupted EPC

- **Status**: `[x] Fixed`
- **Location**: [pure_interp.c:2885-2917, 2928-2989, 2991-3052, 3054-3087](file://r4300/pure_interp.c#L2885-L2917) (`r4300/pure_interp.c`) — `SWL / SWR / SDL / SDR`
- **Details**: The read-modify-write cases of `SWL`, `SWR`, `SDL` and `SDR` call `read_word_in_memory()`/`read_dword_in_memory()` and then write unconditionally. When the read raises a TLB refill exception, `address` is set to 0 and the PC is already redirected to the exception vector, but the code then stores to address 0. That hits the TLB handler again, raising a second exception with EXL set. The loads (LWL/LDL/...) and the cached-interpreter versions in `r4300.c` correctly check `if (!address) return;`.
- **Impact**: Unaligned stores to TLB-mapped pages (common in Goldeneye, Perfect Dark and Banjo-Tooie) can corrupt EPC/Cause and crash the game in pure-interpreter mode.
- **Suggested Fix**: Add `if (!address) return;` after each read in the read-modify-write cases.

### BUG-013 — `[MEDIUM]` `[emulation-accuracy]` Exceptions taken with EXL already set still adjust EPC, and exception_general always overwrites EPC

- **Status**: `[x] Fixed`
- **Location**: [exception.c:69-141, 163-184](file://r4300/exception.c#L69-L141) (`r4300/exception.c`) — `TLB_refill_exception / exception_general`
- **Details**: In `TLB_refill_exception()`, when `Status.EXL` is already set the code correctly leaves EPC alone and vectors to 0x80000180, but the shared epilogue still runs `EPC -= 4` for delay slots and `if (w != 2) EPC -= 4`, which corrupts the EPC of the exception already in progress. `exception_general()` writes `EPC = interp_addr` and sets BD even when EXL is already 1, which the VR4300 forbids.
- **Impact**: A nested exception (e.g. a TLB miss inside an exception handler, or an interrupt raised while EXL is set) returns to the wrong address, causing crashes in games with TLB-heavy exception handlers.
- **Suggested Fix**: Skip all EPC/BD updates when `Status & 2` was set on entry, in both functions.

### BUG-014 — `[LOW]` `[emulation-accuracy]` Trap instructions halt emulation (and most are unimplemented), and ERET with ERL set stops instead of returning via ErrorEPC

- **Status**: `[x] Fixed`
- **Location**: [pure_interp.c:462-473, 511-521, 1064-1085](file://r4300/pure_interp.c#L462-L473) (`r4300/pure_interp.c`) — `TEQ / ERET`
- **Details**: `TEQ` sets `stop=1` instead of raising a trap exception, and TGE/TGEU/TLT/TLTU/TNE plus the REGIMM immediate traps decode to `NI`, which also stops. `ERET` with `Status.ERL` set prints "erreur dans ERET" and stops, where the architecture returns to `ErrorEPC` and clears ERL.
- **Impact**: Homebrew, test ROMs and debug builds that use traps or ERL-mode returns freeze the emulator.
- **Suggested Fix**: Implement trap exceptions (ExcCode 13) for all trap forms, and handle the ERL path: `interp_addr = ErrorEPC; Status &= ~4;`.

---

## 2. PowerPC Dynamic Recompiler (Dynarec) & Code Cache

**Files reviewed (23)** · **Bugs: 9** (Critical: 1, High: 1, Medium: 6, Low: 1)

### BUG-015 — `[CRITICAL]` `[memory-safety]` Cache eviction (release) can free the function its caller is still using, causing use-after-free and writes into freed JIT code

- **Status**: `[x] Fixed`
- **Location**: [Recomp-Cache-Heap.c:200-216, 242-263, 288-311, 331-340](file://r4300/Recomp-Cache-Heap.c#L200-L216) (`r4300/Recomp-Cache-Heap.c`) — `release / RecompCache_Realloc / RecompCache_Link / MetaCache_Alloc`
- **Details**: When the code or meta heap is full, `release()` pops LRU entries and calls `free_func()` on them, and it is reachable from every allocation path. (1) `RecompCache_Realloc(func, ...)` frees `func->code` and then calls `release()` in a loop, which can evict `func` itself; the loop then writes `func->code` into freed memory. (2) `RecompCache_Link()` calls `MetaCache_Alloc()` for the link node and again in `insert_func()`, and either can evict `src_func` or `dst_func`. The function then patches `src_instr-10..src_instr` (inside a freed code buffer that may already belong to the new function) and links nodes into freed metadata. (3) `dynarec()` only guards `last_func` with `func_was_freed()`, which tracks `handle_overlap()` frees but not `release()` evictions, so a `last_func` evicted while `recompile_block()` allocates is still linked. (4) `insert_func()` (`ppc/FuncTree.c`) holds a `PowerPC_func_node**` into a tree that `MetaCache_Alloc()`->`release()`->`remove_func()` can restructure or free before the store `*node = ...` lands.
- **Impact**: Once the 10 MB (Wii) / 7 MB (GC) recompiler cache fills, which happens in large games after long sessions, newly compiled code or the metadata heap can be overwritten. This produces random crashes, DSI exceptions or silent wrong execution.
- **Suggested Fix**: Make eviction non-reentrant with respect to in-use functions: pin `func`, `src_func`, `dst_func` and `last_func` (e.g. with a `pinned` flag that `release()` skips), or perform all `release()` calls before any pointers are taken. Record every `release()` eviction in `freed_funcs` so `func_was_freed()` sees it, and allocate the tree node before calling `_find()` in `insert_func()`.

### BUG-016 — `[HIGH]` `[memory-safety]` Memory ops based on k0/k1/gp/sp/s8/ra trust a compile-time register snapshot and drop the runtime address check

- **Status**: `[x] Fixed`
- **Location**: [MIPS-to-PPC.c:5479-5545](file://r4300/ppc/MIPS-to-PPC.c#L5479-L5545) (`r4300/ppc/MIPS-to-PPC.c`) — `genCallDynaMem`
- **Details**: For any load/store whose base register is `>= MIPS_REG_K0` (k0, k1, gp, sp, s8/fp, ra), `genCallDynaMem()` sets `isConstant = 2` and uses `reg[_rs] + immed`, the register's value *at compile time*, to classify the access. If that snapshot falls in 0x80000000-0x807FFFFF (or the KSEG1 mirror), `isVirtual` is cleared, so no runtime `xoris/andis./bne` range check is emitted. The fast path masks the runtime address to 24 bits (`rlwinm ...,0,8,29`) and indexes `rdram` directly. `s8` is an ordinary callee-saved register in IDO/GCC output and can later hold TLB-mapped, I/O (0xA4xxxxxx) or out-of-RDRAM addresses. Such stores are also compiled without the self-modifying-code check (`isUncached = 0`).
- **Impact**: Whenever one of these registers holds a different region at run time than at compile time, the access silently goes to the wrong RDRAM offset instead of the TLB or MMIO handler. Addresses 0x80800000-0x80FFFFFF (and 0x80400000+ on the 4 MB GameCube build) index past the end of `rdram[]` and corrupt adjacent emulator memory.
- **Suggested Fix**: Treat `isConstant == 2` only as a hint for which path to inline first, and always emit the runtime range check (falling back to `dyna_mem`), or limit the heuristic to `sp` and keep the check. Also use a mask that matches the RDRAM size (`0x7FFFFF` / `0x3FFFFF`).

### BUG-017 — `[MEDIUM]` `[logic-bug]` HEAP_PARENT uses >>2 instead of >>1, so the LRU min-heap never holds its invariant

- **Status**: `[x] Fixed`
- **Location**: [Recomp-Cache-Heap.c:47-49, 62-70, 92-95](file://r4300/Recomp-Cache-Heap.c#L47-L49) (`r4300/Recomp-Cache-Heap.c`) — `HEAP_PARENT / heapUp / heapify`
- **Details**: The children of node `i` are `2i+1` and `2i+2`, but `HEAP_PARENT(i)` is defined as `((i-1)>>2)`, i.e. (i-1)/4. `heapUp()` (and therefore `heapify()`) compares each node with the wrong ancestor, so the array is not a valid min-heap and `heapPop()` returns an arbitrary entry rather than the least-recently-used function. `RecompCache_Free()` also swaps the last element into a hole without sifting it.
- **Impact**: Eviction throws away hot code instead of cold code, causing recompilation storms and stutter when the cache is full. It also makes the use-after-free in `release()` much more likely, because the function that just ran can be selected for eviction.
- **Suggested Fix**: Define `HEAP_PARENT(i)` as `(((i)-1)>>1)`, and sift the swapped element (`heapDown`/`heapUp`) in `RecompCache_Free()`.

### BUG-018 — `[MEDIUM]` `[emulation-accuracy]` Store invalidation covers only the first address, uses the virtual alias, and keeps going after a store raises an exception

- **Status**: `[x] Fixed`
- **Location**: [Wrappers.c:207-214, 369-495](file://r4300/ppc/Wrappers.c#L207-L214) (`r4300/ppc/Wrappers.c`) — `invalidate_func / dyna_mem`
- **Details**: `dyna_mem()` stores `count` consecutive words/dwords (merged by the FASTMEM grouping) but calls `invalidate_func(addr)` only once, for the first address. Functions overlapping the rest of the range, or a following page, stay compiled. `invalidate_func()` looks up `blocks_get(addr>>12)` for the virtual address it was given, so code compiled under the KSEG0 alias is not invalidated when modified through KSEG1 (0xA0xxxxxx) or a TLB mapping, and vice versa. The store loops also do not stop when a write raises a TLB exception (`address == 0`), and `MEM_SWL/SWR/SDL/SDR` write after a failed read.
- **Impact**: Self-modifying code and overlays written by the CPU (e.g. decompression into a KSEG1 buffer, or batched `sd` stores) can keep executing stale recompiled code. Partial stores to unmapped pages raise a second exception and corrupt EPC.
- **Suggested Fix**: Invalidate every page in `[addr, addr + count*size)`, translate to the physical address and invalidate all aliases (as `update_invalid_addr` does), and `break` out of the store loops (or skip the write) as soon as `address == 0`.

### BUG-019 — `[MEDIUM]` `[emulation-accuracy]` DIV/DIVU leave LO/HI as garbage when either operand is r0, and constant-fold with an unguarded divide at compile time

- **Status**: `[x] Fixed`
- **Location**: [MIPS-to-PPC.c:2849-2920](file://r4300/ppc/MIPS-to-PPC.c#L2849-L2920) (`r4300/ppc/MIPS-to-PPC.c`) — `DIV / DIVU`
- **Details**: Both generators map LO/HI as new dirty registers but emit the `divw`/`mullw`/`subf` sequence only `if(_rs && _rt)`. When either operand is `$zero`, the freshly allocated host registers are never written, and whatever they held is flushed into `lo`/`hi`. Correct results would be LO=HI=0 for 0/x, and the architected divide-by-zero values for x/0. The compile-time folding `getRegisterConstant(_rs) / getRegisterConstant(_rt)` also runs even when the operands are not constant (value 0), which is undefined behaviour (division by zero and INT_MIN/-1) in the recompiler itself. At run time `divw` by zero or INT_MIN/-1 produces Gekko-undefined values instead of the VR4300 results.
- **Impact**: `div $zero, rt` (used by some compilers for remainder-only code) and divides by zero produce nondeterministic HI/LO values that can differ between runs.
- **Suggested Fix**: Emit `li lo,0; li hi,0` when `_rs == 0`. For x/0 and INT_MIN/-1, emit a compare-and-branch to the architected results. Only evaluate the constant fold when both operands are constant and the divisor is non-zero.

### BUG-020 — `[MEDIUM]` `[memory-safety]` No bounds checks on the 32K-instruction code_buffer or the 4096-entry jump_table

- **Status**: `[x] Fixed`
- **Location**: [Recompile.c:53-58, 89, 93-112](file://r4300/ppc/Recompile.c#L53-L58) (`r4300/ppc/Recompile.c`) — `set_next_dst / add_jump / add_jump_special`
- **Details**: `recompile_block()` emits into the static `code_buffer[1024*32]` through `set_next_dst()`, which does `*(dst++) = ppc` without checking the bound. `add_jump()`/`add_jump_special()` increment `current_jump` into `jump_table[MAX_JUMPS=4096]` unchecked. A 1024-instruction function averaging more than 32 PPC instructions per MIPS instruction overflows the buffer, and one generating more than 4 jump fixups per instruction overflows the table. Branch-dense code (each branch emits a count update, register flush and an 11-instruction jump stub) and grouped 64-bit memory ops (each adds a C-call fixup plus a special branch fixup) approach both limits.
- **Impact**: A pathological or very branch-dense 4 KB page silently overwrites `code_addr_buffer`, `isJmpDst`, `freed_funcs` and other static recompiler state, leading to corrupted code generation and crashes.
- **Suggested Fix**: Check `dst - code_buffer` and `current_jump` against their limits. On overflow, end the function early with `genJumpPad()` (as for a page boundary) instead of writing past the arrays.

### BUG-021 — `[MEDIUM]` `[emulation-accuracy]` Recompiled MTC0 overwrites the whole Cause register and stores Wired unmasked

- **Status**: `[x] Fixed`
- **Location**: [MIPS-to-PPC.c:3818-3843](file://r4300/ppc/MIPS-to-PPC.c#L3818-L3843) (`r4300/ppc/MIPS-to-PPC.c`) — `MTC0 (Cause / Wired)`
- **Details**: The native `MTC0` generator handles Cause (rd=13) in the same `case` group as EPC/Config/WatchLo, emitting a plain `stw rt, Cause`. On the VR4300 only the software-interrupt bits IP0/IP1 (0x300) are writable. Storing the full value wipes the hardware-pending IP2-IP7 bits (including a pending Compare/timer interrupt, IP7) and the ExcCode/BD fields, and setting a software interrupt never triggers `check_interupt()`. Wired (rd=6) is stored without `& 0x3F`, feeding the out-of-range Random computation in `TLBWR` (see the TLBWR/Wired finding).
- **Impact**: An OS write to Cause (libultra clears the software-interrupt bits) can silently drop a pending timer or RCP interrupt, and software interrupts never fire under the dynarec.
- **Suggested Fix**: Emit `Cause = (Cause & ~0x300) | (rt & 0x300)` followed by a call to `check_interupt()` (or route rd=13 to `genCallInterp` once the interpreter is fixed), and mask Wired with `rlwinm ...,0,26,31`.

### BUG-022 — `[MEDIUM]` `[dynarec]` SLTIU constant-folds with a zero-extended immediate while the emitted code sign-extends it

- **Status**: `[x] Fixed`
- **Location**: [MIPS-to-PPC.c:2378-2398](file://r4300/ppc/MIPS-to-PPC.c#L2378-L2398) (`r4300/ppc/MIPS-to-PPC.c`) — `SLTIU`
- **Details**: `SLTIU` reads the immediate as `unsigned short immed = MIPS_GET_UIMMED(mips)` and folds `(unsigned long)rs_const < immed`. The architecture sign-extends the 16-bit immediate *before* the unsigned compare (so `sltiu rt, rs, -1` compares against 0xFFFFFFFF), and the emitted `not/addic/addze` sequence does sign-extend it because `addic`'s SI field is signed. So the folded constant disagrees with the runtime result for every immediate >= 0x8000.
- **Impact**: When `rs` is a known constant, a negative-immediate SLTIU propagates the wrong 0/1 into later constant folding (address calculation, branches), giving incorrect control flow in the recompiled code.
- **Suggested Fix**: Use `(unsigned long)rs_const < (unsigned long)(long)(short)immed` for the fold.

### BUG-023 — `[LOW]` `[dynarec]` flushLRURegister returns {-1,-1} when every host register is a temp, which is then used as r31 (DYNAREG_ZERO)

- **Status**: `[x] Fixed`
- **Location**: [Register-Cache.c:88-103](file://r4300/ppc/Register-Cache.c#L88-L103) (`r4300/ppc/Register-Cache.c`) — `flushLRURegister`
- **Details**: If no guest register is mapped (all allocatable host registers are held by `mapRegisterTemp()`), the loop leaves `lru_i = 0` and returns `regMap[0].map`, which is `{-1,-1}`. `mapRegisterNew()`/`mapRegister()` return `-1`, and the code generator encodes it as register 31, the host register holding the constant zero.
- **Impact**: In rare register-pressure cases, generated code writes into the hard-wired zero register and subsequent reads of `$zero` return garbage.
- **Suggested Fix**: Assert or fail compilation (`CONVERT_ERROR` -> interpreter fallback) when no register can be freed, and never return a negative mapping.

---

## 3. Memory Map, TLB, DMA, PIF, FlashRAM & ARAM

**Files reviewed (18)** · **Bugs: 5** (Critical: 1, High: 3, Medium: 1, Low: 0)

### BUG-024 — `[CRITICAL]` `[memory-safety]` SP and SI DMA have no bounds on SP memory or RDRAM, giving guest-controlled out-of-bounds reads and writes

- **Status**: `[x] Fixed`
- **Location**: [dma.c:293-331, 333-361](file://gc_memory/dma.c#L293-L331) (`gc_memory/dma.c`) — `dma_sp_write / dma_sp_read / dma_si_write / dma_si_read`
- **Details**: `dma_sp_write()`/`dma_sp_read()` compute `length = ((l & 0xfff) | 7) + 1` (up to 4 KB), `count = ((l >> 12) & 0xff) + 1` (up to 256) and `skip` (up to 4 KB), then copy `count * length` bytes between `SP_DMEMb + (mem_addr & 0x1ff8)` and `rdramb + (dram_addr & 0xfffff8)` with no wrapping. `SP_DMEM` is only 8 KB (DMEM+IMEM), so a single transfer can run up to 1 MB past it, and the RDRAM side can run up to ~17 MB past `rdram[]` (8 MB, or 4 MB on GC; the mask allows 16 MB before the skip is even added). On hardware, SP DMA wraps inside the selected 4 KB bank and RDRAM addresses wrap at the RDRAM size. `dma_si_write()`/`dma_si_read()` index `rdram[si_dram_addr/4 + i]` with the raw, unmasked `SI_DRAM_ADDR` register value.
- **Impact**: Any game (or corrupted state) that programs a large SP DMA, or an SI DMA with an out-of-range address, overwrites arbitrary emulator memory: BSS globals after `SP_DMEM`, or whatever follows `rdram`. This is the most direct guest-to-host memory-corruption path in the emulator.
- **Suggested Fix**: Wrap the SP side within the 4 KB bank (`(mem_addr + n) & 0xFFF` plus the IMEM/DMEM select bit), mask the RDRAM address with `MEMMASK` per row, and clamp `count * (length + skip)`. Mask `si_dram_addr` with `MEMMASK & ~3` and bound the 64-byte copy.

### BUG-025 — `[HIGH]` `[memory-safety]` SRAM PI DMA indexes the 32 KB sram[] with a 64 KB offset plus an unbounded length

- **Status**: `[x] Fixed`
- **Location**: [dma.c:113-131, 190-205](file://gc_memory/dma.c#L113-L131) (`gc_memory/dma.c`) — `dma_pi_read / dma_pi_write (SRAM path)`
- **Details**: For cart addresses 0x08000000-0x0800FFFF (SRAM), both directions loop `for (i=0; i<(len & 0xFFFFFE)+2; i++)` over `sram[(((cart-0x08000000)&0xFFFE)+i)^S8]` and `rdram[(dram_addr+i)^S8]`. The offset mask allows 64 KB, but `sram` is 32 KB (`0x8000`), the length can be up to 16 MB, and the RDRAM index is never masked.
- **Impact**: On Wii, `sram` lives in MEM2 at `SRAM_LO`, immediately followed by the mempak images and the dynarec `BLOCKS` pointer table, so an oversized SRAM DMA can overwrite recompiler block pointers with guest data. On GC it overruns BSS. DMA from SRAM to RDRAM can also write past `rdram[]`.
- **Suggested Fix**: Clamp the transfer to `min(len, 0x8000 - offset)` and mask the offset with `0x7FFF`, and mask/clamp the RDRAM address with `MEMMASK`.

### BUG-026 — `[HIGH]` `[memory-safety]` FlashRAM erase/write offsets and read DMA are unbounded (up to 8 MB past a 128 KB buffer)

- **Status**: `[x] Fixed`
- **Location**: [flashram.c:143-243](file://gc_memory/flashram.c#L143-L243) (`gc_memory/flashram.c`) — `flashram_command / dma_read_flashram / load_flashram_infos`
- **Details**: `erase_offset = (command & 0xffff) * 128` allows offsets up to 0x7FFF80, while `flashram` is only 0x20000 bytes. The ERASE and WRITE executes then write 128 bytes at `flashram[erase_offset + i]`. WRITE also reads `rdram[write_pointer + i]` where `write_pointer` is the raw `PI_DRAM_ADDR`. `dma_read_flashram()` copies up to 16 MB from `flashram[((cart-0x08000000)&0xFFFE)*2 + i]` into `rdram[(dram_addr+i)]` without bounds, and the STATUS path writes `rdram[pi_dram_addr_reg/4]` unmasked. `load_flashram_infos()` restores `mode`, `erase_offset` and `write_pointer` from savestates verbatim.
- **Impact**: A flashram game issuing a sector number >= 0x400 (or a crafted savestate) writes guest data past `FLASHRAM_LO` into SRAM, mempak and the dynarec block-pointer table on Wii, or into BSS on GC.
- **Suggested Fix**: Mask the sector with `0x3FF` (`erase_offset = (command & 0x3FF) * 128`), clamp read lengths to the 128 KB buffer and the RDRAM size, mask `write_pointer`/`pi_dram_addr_reg` with `MEMMASK`, and validate values loaded from savestates.

### BUG-027 — `[HIGH]` `[memory-safety]` PIF command parser writes fixed-size responses past the 64-byte PIF RAM

- **Status**: `[x] Fixed`
- **Location**: [pif.c:144-216, 308-323, 361-465, 508-540, 556-593](file://gc_memory/pif.c#L144-L216) (`gc_memory/pif.c`) — `update_pif_write / update_pif_read / EepromCommand / internal_ControllerCommand / native_ReadController`
- **Details**: `update_pif_write()`/`update_pif_read()` walk `PIF_RAMb[0..63]` using guest-supplied TX/RX lengths, then hand `&PIF_RAMb[i]` to handlers that write fixed offsets whatever the declared RX length. `internal_ControllerCommand()` writes `Command[5..0x25]` (37 bytes), `EepromCommand()` writes up to `Command[12]` (RTC) or `Command[4..11]` (EEPROM read), `internal_ReadController()` stores 4 bytes at `Command+3`, and `native_ReadController()` asks `SI_Transfer()` to receive `Command[1] & 0x3F` (up to 63) bytes at `&Command[2+tx]`. When a command starts near the end of the 64-byte buffer, all of these write past `PIF_RAM[]` into the following globals (`address`, `word`, ...).
- **Impact**: Malformed or unusual PIF command blocks (homebrew, buggy games, corrupted savestates) corrupt the memory-access globals mid-dispatch, leading to wrong memory accesses or crashes.
- **Suggested Fix**: Before dispatching, check `i + 2 + tx + rx <= 0x40` and `rx >=` the size the handler writes. Pass the RX length to each handler and clamp writes to it.

### BUG-028 — `[MEDIUM]` `[memory-safety]` ROM reads and fast_mem_access do not check the ROM size and can return NULL to the dynarec

- **Status**: `[x] Fixed`
- **Location**: [memory.c:3068-3101, 3253-3271](file://gc_memory/memory.c#L3068-L3101) (`gc_memory/memory.c`) — `read_rom / fast_mem_access`
- **Details**: `read_rom*()` pass `address & 0xFFFFFFF` straight to `ROMCache_pointer()`, which is plain `ROMCache + offset` with no comparison against `rom_length`/`ROMCacheSize`. The rwmem table maps only `rom_length >> 16` pages to `rw_rom*`, so a ROM whose size is not a multiple of 64 KB exposes up to 64 KB past the end. `read_romd` also does an unaligned 8-byte read. `fast_mem_access()` maps every physical address >= 0x10000000 (including 0x1FC00000 PIF space and addresses past the ROM) to `ROMCache_pointer(address - 0x10000000)`, and returns `NULL` for unmapped areas. `dynarec()` stores that result in `dst_block->mips_code` and `recompile_block()` reads 4 KB from it, and `probe_nop()` dereferences it directly.
- **Impact**: A jump to an unmapped or out-of-ROM address crashes the console (NULL or out-of-MEM2 read) instead of raising a guest exception. ROM reads past the image return neighbouring MEM2 data.
- **Suggested Fix**: Bounds-check ROM offsets against `rom_length` (return 0 past the end), round the rwmem ROM mapping up, and make `dynarec()`/`probe_nop()` handle a NULL from `fast_mem_access()` (raise an address error / bus error exception).

---

## 4. RSP High-Level Emulation (Audio Lists, JPEG, MP3, MusyX)

**Files reviewed (27)** · **Bugs: 3** (Critical: 0, High: 2, Medium: 1, Low: 0)

### BUG-029 — `[HIGH]` `[memory-safety]` Audio-list DMA and block copies overflow the 4 KB alist_buffer into hle_t, up to the ucode function-pointer cache

- **Status**: `[x] Fixed`
- **Location**: [alist.c:155-224](file://rsp_hle/alist.c#L155-L224) (`rsp_hle/alist.c`) — `alist_load / alist_save / alist_repeat64 / alist_copy_blocks`
- **Details**: `alist_load()`/`alist_save()` `memcpy` `count` bytes (up to 64 KB) between `hle->alist_buffer + dmem` (dmem up to 0xFFFF) and `hle->dram + address`, with no check against the 0x1000-byte `alist_buffer` or the RDRAM size. `address` comes from `alist_get_address()` = `segments[seg] + offset` and can reach ~32 MB. `alist_repeat64()` writes `count*128` bytes (up to 32 KB) and `alist_copy_blocks()` writes `block_size*count` bytes from `alist_buffer + dmemo`. In `struct hle_t` (`hle_internal.h:62-79`), `alist_buffer` is followed by the naudio/nead/mp3 state and then `cached_ucodes.infos[].uc_pfunc`, the function pointers that `hle_execute()` calls for every RSP task.
- **Impact**: An audio list with out-of-range DMEM offsets or counts overwrites the HLE ucode dispatch pointers with guest-controlled data, so the next RSP task jumps to an arbitrary address. `alist_save` with a large address also writes past `rdram[]`.
- **Suggested Fix**: Clamp every alist DMEM access to the 4 KB buffer (wrap with `& 0xFFF` per element, or bound `dmem + count <= 0x1000`), mask DRAM addresses with the real RDRAM mask, and move `cached_ucodes` before the scratch buffers (or into a separate static) so overflows cannot reach code pointers.

### BUG-030 — `[HIGH]` `[memory-safety]` HLE DRAM accessors mask addresses to 16 MB while rdram[] is only 8 MB (4 MB on GameCube)

- **Status**: `[x] Fixed`
- **Location**: [memory.h:139-182](file://rsp_hle/memory.h#L139-L182) (`rsp_hle/memory.h`) — `dram_u8 / dram_u16 / dram_u32 / dram_load_* / dram_store_*`
- **Details**: Every HLE DRAM helper masks with `address & 0xffffff`, and the bulk helpers (`load_u32`/`store_u32` via `memcpy`, `load_u16`/`store_u16` loops) then access `count` elements without re-masking. `hle->dram` is the static `rdram[0x800000/4]` (`0x400000/4` on GC), so any address in 0x800000-0xFFFFFF (0x400000+ on GC), or a count that runs past the end, reads or writes beyond the array. JPEG (`jpeg.c:186-189, 257-258, 331`), HVQM, RE2, MusyX and MP3 tasks loop over guest-supplied counts with incrementing DRAM addresses. `mp3_task()` (`rsp_hle/mp3.c:224-252`) bypasses the helpers entirely: `memcpy(hle->mp3_buffer + 0xCF0, hle->dram + readPtr, 0x180)` and `memcpy(hle->dram + writePtr, ..., 0x180)` with an address taken straight from the audio list (segment base + 24-bit offset, up to ~32 MB) and no mask at all.
- **Impact**: Malformed or unusual RSP tasks (garbage task headers after a game crash, homebrew, savestates restored mid-task) corrupt emulator BSS that follows `rdram`. Reads past the end feed host data into audio/JPEG output.
- **Suggested Fix**: Mask with `MEMMASK` (`0x7FFFFF` / `0x3FFFFF`) and clamp bulk transfers so `address + count*size <= RDRAM size`, or wrap per element.

### BUG-031 — `[MEDIUM]` `[memory-safety]` Microcode detection cache writes past infos[16] once a ROM uses more than 16 task signatures (asserts are compiled out)

- **Status**: `[x] Fixed`
- **Location**: [hle.c:134-163](file://rsp_hle/hle.c#L134-L163) (`rsp_hle/hle.c`) — `hle_execute`
- **Details**: `hle_execute()` appends a new `ucode_info_t` for every unseen `(uc_start, uc_dstart, uc_dsize)` tuple and relies on `assert(cached_ucodes->count <= CACHED_UCODES_MAX_SIZE)`, which `-DNDEBUG` removes. The cache is cleared only in `RomClosed()`. `uc_dsize` is stored as `uint16_t` but compared against the 32-bit `TASK_UCODE_DATA_SIZE`, so a data size >= 0x10000 never matches and adds a new entry on every task. `assert(info->uc_pfunc != NULL)` is also compiled out.
- **Impact**: Games that cycle through many microcode/data combinations (or tasks with garbage headers) overflow `infos[]` into `count` and past the end of `g_hle`, and later dispatch through corrupted function pointers.
- **Suggested Fix**: Make the cache a ring (evict the oldest entry when full) or fall back to running `task_detection()` without caching, store `uc_dsize` as `uint32_t`, and replace the asserts with runtime checks.

---

## 5. glN64 Display-List Processing & Microcode (RSP/gSP/gDP/GBI)

**Files reviewed (39)** · **Bugs: 6** (Critical: 0, High: 3, Medium: 2, Low: 1)

### BUG-032 — `[HIGH]` `[memory-safety]` gDPLoadTLUT writes up to 64K u64 entries into the 512-entry TMEM with no TMEM or RDRAM bounds

- **Status**: `[x] Fixed`
- **Location**: [gDP.cpp:779-802](file://glN64_GX/gDP.cpp#L779-L802) (`glN64_GX/gDP.cpp`) — `gDPLoadTLUT`
- **Details**: `count = (lrs - uls + 1) * (lrt - ult + 1)` (truncated to `u16`, so up to 65535, and it underflows when lrs < uls) entries are written as `*dest++` starting at `&TMEM[tiles[tile].tmem]`. `TMEM` is `u64[512]` and `tmem` can be any 9-bit value from the RDP, or an arbitrary 16-bit `phead` from `gSPObjLoadTxtr` (S2DEX `G_OBJLT_TLUT`). The source `&RDRAM[address]` is also never checked against `RDRAMSize`, unlike `gDPLoadTile`/`gDPLoadBlock`.
- **Impact**: A large or malformed LoadTLUT (common with garbage display lists after a CPU-side bug, or S2DEX palettes with large `pnum`/`phead`) overwrites up to 512 KB of BSS after `TMEM` (texture cache state, gDP/gSP state), which crashes or corrupts rendering. It also reads past `rdram[]`.
- **Suggested Fix**: Clamp `count` to `512 - tmem` (and to 256 entries for palettes), reject `lrs < uls`, mask `tmem & 0x1FF`, and add the same `address + count*2 <= RDRAMSize` check used by `gDPLoadBlock`.

### BUG-033 — `[HIGH]` `[memory-safety]` Vertex indices from display-list commands are not bounds-checked against gSP.vertices[80]

- **Status**: `[x] Fixed`
- **Location**: [gSP.cpp:898-920, 1040-1088, 1255-1290](file://glN64_GX/gSP.cpp#L898-L920) (`glN64_GX/gSP.cpp`) — `gSPModifyVertex / gSPDMATriangles / gSPBranchLessZ`
- **Details**: `gSPModifyVertex()` writes `gSP.vertices[vtx]`, where `vtx` is `_SHIFTR(w0,1,15)` (up to 32767) for F3DEX/F3DEX2 and `_SHIFTR(w0,8,16)/40` (up to 1638) for F3D. `gSPDMATriangles()` (DKR/Jet Force Gemini) writes `.s/.t` of `gSP.vertices[triangles->v0..v2]` with `u8` indices (up to 255) before `gSPTriangle()` performs its `< 80` check. `gSPBranchLessZ()` reads `gSP.vertices[vtx]` with an 11-bit index (up to 2047). `gSP.vertices` has 80 entries, and `SPVertex` is roughly 100 bytes.
- **Impact**: Malformed or unexpected display lists write floats up to ~3 MB past `gSP`, corrupting the plugin's global state (OGL, cache, depth buffers) and leading to crashes or hard-to-diagnose rendering corruption.
- **Suggested Fix**: Reject `vtx >= 80` (or the active ucode's vertex-buffer size) in `gSPModifyVertex`/`gSPBranchLessZ`, and validate `v0/v1/v2 < 80` in `gSPDMATriangles` before touching `gSP.vertices`.

### BUG-034 — `[HIGH]` `[memory-safety]` S2DEX object commands dereference RDRAM without a size check, and gSPObjLoadTxtr indexes gSP.status[4] with a 16-bit sid

- **Status**: `[x] Fixed`
- **Location**: [gSP.cpp:1484-1500, 1592-1640](file://glN64_GX/gSP.cpp#L1484-L1500) (`glN64_GX/gSP.cpp`) — `gSPBgRect1Cyc / gSPObjRectangle / gSPObjLoadTxtr / gSPObjSprite`
- **Details**: The S2DEX handlers cast `&RDRAM[RSP_SegmentToPhysical(x)]` to `uObjScaleBg*`, `uObjSprite*` or `uObjTxtr*` without the `address + sizeof(...) <= RDRAMSize` check that every F3D handler performs. `RSP_SegmentToPhysical` masks to 24 bits (16 MB), while RDRAM is 8 MB (4 MB on GC). `gSPObjLoadTxtr()` then reads and writes `gSP.status[objTxtr->block.sid >> 2]`, where `sid` is a guest `u16` (up to 16383 after the shift) and `status` is `u32[4]`.
- **Impact**: S2DEX games (Yoshi's Story, Pokemon Puzzle League, etc.) that pass bad object pointers, or garbage data, cause out-of-bounds reads and an arbitrary out-of-bounds write of up to 64 KB past `gSP.status`.
- **Suggested Fix**: Bounds-check each object address against `RDRAMSize - sizeof(obj)` and mask `sid` with `0xC` before indexing (`status[(sid >> 2) & 3]`).

### BUG-035 — `[MEDIUM]` `[emulation-accuracy]` gSPDMADisplayList compares a physical PC against the segmented address, so segmented DMA display lists never execute

- **Status**: `[x] Fixed`
- **Location**: [gSP.cpp:817-874](file://glN64_GX/gSP.cpp#L817-L874) (`glN64_GX/gSP.cpp`) — `gSPDMADisplayList`
- **Details**: `RSP.PC[RSP.PCi]` is set to `RSP_SegmentToPhysical(dl)`, but the loop condition is `(RSP.PC[RSP.PCi] - dl) < (n << 3)`, which uses the raw segmented `dl`. Whenever the segment base is nonzero or `dl` has segment bits set, the difference is huge (unsigned wrap) and the loop exits immediately or runs the wrong number of commands. The entry bounds check `(dl + (n << 3)) > RDRAMSize` is also done on the unconverted address.
- **Impact**: DKR/Jet Force Gemini display lists that use segmented addresses are skipped (missing geometry), or run past their intended length.
- **Suggested Fix**: Store `u32 start = RSP_SegmentToPhysical(dl)`, bounds-check `start + (n << 3)`, and loop while `RSP.PC[RSP.PCi] - start < (n << 3)`.

### BUG-036 — `[MEDIUM]` `[memory-safety]` Microcode text scan builds a 64 KB stack VLA and copies an unterminated string into uc_str[256] with no length limit

- **Status**: `[x] Fixed`
- **Location**: [GBI.cpp:391-412](file://glN64_GX/GBI.cpp#L391-L412) (`glN64_GX/GBI.cpp`) — `GBI_DetectMicrocode`
- **Details**: `char uc_data[uc_dsize]` puts up to 64 KB on the emulation thread's stack. The scan then reads `uc_data[i+1]`/`uc_data[i+2]` past the end when `i` nears `uc_dsize`, and copies `while (uc_data[i+j] > 0x0A) uc_str[j++] = ...` into the global `char uc_str[256]` without bounding `j` against 255 or `uc_dsize`. Any run of more than 255 bytes > 0x0A after an "RSP" signature (or the end of the VLA) overflows `uc_str`. Because `char` is unsigned on PowerPC, bytes 0x80-0xFF also continue the copy.
- **Impact**: ROMs with unusual microcode data blocks (homebrew, hacks, garbage task headers) overflow the global `uc_str` into adjacent plugin globals, or exhaust the thread stack.
- **Suggested Fix**: Use a static/heap buffer capped at 4 KB (`min(uc_dsize, 0x1000)`), bound the signature check with `i + 2 < size`, and stop the copy at `j < sizeof(uc_str) - 1 && i + j < size`.

### BUG-037 — `[LOW]` `[logic-bug]` Vertex loads that fill the buffer exactly to the end are rejected (n + v0 < 80 instead of <= 80)

- **Status**: `[x] Fixed`
- **Location**: [gSP.cpp:503-520, 579-590, 632-645, 709-720](file://glN64_GX/gSP.cpp#L503-L520) (`glN64_GX/gSP.cpp`) — `gSPVertex / gSPNIVertex / gSPCIVertex / gSPDMAVertex`
- **Details**: The vertex loaders accept a load only if `(n + v0) < 80`, so a load whose last vertex is index 79 (`n + v0 == 80`) is silently discarded. The range check also relies on unsigned wrap for `v0` values computed as `end - n` in F3DEX2 (`_SHIFTR(w0,1,7) - n`).
- **Impact**: Games or ucodes that use the whole 80-entry buffer (or that F3DEX2 computes as ending at 80) lose geometry for that command.
- **Suggested Fix**: Use `n + v0 <= 80` with explicit `v0 < 80 && n <= 80 - v0` checks to avoid the unsigned-wrap reliance.

---

## 6. glN64 GX Rendering, Texture Cache, Framebuffers & VI

**Files reviewed (28)** · **Bugs: 4** (Critical: 0, High: 1, Medium: 1, Low: 2)

### BUG-038 — `[HIGH]` `[memory-safety]` GX texture-heap eviction loop can free the texture being loaded (use-after-free) and then spin forever; background images read RDRAM unchecked

- **Status**: `[x] Fixed`
- **Location**: [Textures.cpp:948-960, 1076-1083, 1231-1240](file://glN64_GX/Textures.cpp#L948-L960) (`glN64_GX/Textures.cpp`) — `TextureCache_Load / TextureCache_LoadBackground / TextureCache_FreeNextTexture`
- **Details**: Each GX loader allocates with `while (!dest) { TextureCache_FreeNextTexture(); dest = __lwp_heap_allocate(GXtexCache, texInfo->textureBytes); }` (and the same for `scaledDest` in the 2xSaI path). `texInfo` is `cache.current[t]`, already linked at the top of the cache list by `TextureCache_AddTop()`, and `cache.current[t^1]` is also in the list. `TextureCache_FreeNextTexture()` evicts from the bottom and, once only the dummy is below, calls `TextureCache_Remove(cache.dummy->higher)`. That eventually frees `cache.current[1-t]` and then `texInfo` itself (`free(texture)`), after which the loader keeps writing `texInfo->GXtexture`, `GXrealWidth`, etc., and `OGL_AddTriangle` dereferences the freed `cache.current[]`. When nothing is left to free, the loop never terminates. Requests larger than the heap (16 MB Wii, 2 MB GC) are reachable through S2DEX backgrounds, whose `realWidth`/`realHeight` come from the guest `uObjScaleBg` (`imageW >> 2`, up to 16383), and through 2xSaI quadrupling `textureBytes`. The background fill loop also reads `&RDRAM[gSP.bgImage.address + bpl*ty]` without checking `RDRAMSize`.
- **Impact**: Heap corruption via use-after-free of `CachedTexture` structs, then a hard hang. It is triggered by oversized background images, by heap fragmentation on the GC's 2 MB texture heap, or by 2xSaI on large textures.
- **Suggested Fix**: Pin `cache.current[0..1]` (and `texInfo`) so `FreeNextTexture()` skips them, have it return whether anything was freed, and break out to a dummy texture when it frees nothing. Cap texture dimensions to 1024x1024 and clamp background reads to `RDRAMSize`.

### BUG-039 — `[MEDIUM]` `[memory-safety]` CPU framebuffer blit reads RDRAM without bounds, assumes a 16-bit framebuffer, and spins on texture-heap exhaustion

- **Status**: `[x] Fixed`
- **Location**: [VI.cpp:455-560](file://glN64_GX/VI.cpp#L455-L560) (`glN64_GX/VI.cpp`) — `VI_GX_renderCpuFramebuffer`
- **Details**: The source pointer is `&RDRAM[RSP_SegmentToPhysical(*REG.VI_ORIGIN) - 8]` (minus a stride for odd lines), and the asm loop then reads `FBtexH` rows of `VI_WIDTH*2` bytes. Neither the start (which underflows when `VI_ORIGIN < 8 + stride`) nor the end is checked against `RDRAMSize`, and `VI.height` can reach ~2000 lines from garbage `VI_V_START`/`VI_Y_SCALE`. The function accepts `VI_STATUS & 3 == 3` (32-bit) but always converts as RGB5551 with a 16-bit stride. It translates the physical `VI_ORIGIN` through the display-list segment table. The FB texture allocation uses the same unbounded `while (!FBtex) TextureCache_FreeNextTexture();` loop. `VI_UpdateSize()` also computes `yScale *= width / VI.width` with integer division, before the `VI.width == 0` fallback.
- **Impact**: Games that render with the CPU (or set VI registers before initialising them) can crash on an out-of-range read or show a garbled image in 32-bit mode. Heap exhaustion hangs the emulator.
- **Suggested Fix**: Use the physical `VI_ORIGIN & 0xFFFFFF` directly, clamp rows to `(RDRAMSize - origin) / stride`, add a 32-bit (RGBA8888) conversion path, use float division in `VI_UpdateSize`, and bail out when the allocation cannot be satisfied.

### BUG-040 — `[LOW]` `[memory-safety]` TMEM row bases are masked with 0x1FF, but texel and hash reads run past the end of TMEM

- **Status**: `[x] Fixed`
- **Location**: [Textures.cpp:1286-1300, 1510-1522](file://glN64_GX/Textures.cpp#L1286-L1300) (`glN64_GX/Textures.cpp`) — `TextureCache_Load / TextureCache_CalculateCRC`
- **Details**: Row pointers are computed as `&TMEM[(tMem + line * ty) & 0x1FF]`, but `GetTexel` then indexes up to `realWidth` texels and `Hash_Calculate(hash, src, bpl)` reads `bpl` bytes from that row without wrapping. A row starting at index 511 therefore reads up to `line*8` bytes past `TMEM[512]`. Real TMEM addressing wraps every access at 4 KB.
- **Impact**: Wrong texels and hashes for textures that wrap around the end of TMEM (seen in some games' palette and mip tricks). It reads neighbouring BSS but does not crash.
- **Suggested Fix**: Wrap per 64-bit word (`TMEM[(base + n) & 0x1FF]`) in the texel fetch and hash loops, or copy wrapped rows into a scratch buffer first.

### BUG-041 — `[LOW]` `[emulation-accuracy]` Framebuffer-texture tracking writes marker words into guest RDRAM (unbounded, and invisible to the dynarec), and applies segment translation twice

- **Status**: `[x] Fixed`
- **Location**: [FrameBuffer.cpp:190-230, 335-340](file://glN64_GX/FrameBuffer.cpp#L190-L230) (`glN64_GX/FrameBuffer.cpp`) — `FrameBuffer_SaveBuffer / FrameBuffer_AddTop / gDPSetColorImage`
- **Details**: With framebuffer textures enabled, `FrameBuffer_SaveBuffer()` stores `*(u32*)&RDRAM[current->startAddress] = current->startAddress` to tag the buffer. The address comes from `gDPSetColorImage`, which is only masked to 24 bits, so the 4-byte write can land up to 8 MB past `rdram[]`. It also silently changes guest memory without invalidating recompiled code or notifying the CPU core. `gDPSetColorImage()` calls `RSP_SegmentToPhysical()` on an address it already converted, which adds `gSP.segment[0]` a second time.
- **Impact**: Games that read back their framebuffer (or reuse the memory) see the marker word. With a non-zero segment 0, framebuffer addresses are wrong. A bogus colour image address corrupts host memory.
- **Suggested Fix**: Bounds-check `startAddress + 4 <= RDRAMSize`, prefer a CRC of the first rows over writing a marker, and drop the second `RSP_SegmentToPhysical` in `gDPSetColorImage`.

---

## 7. Audio Output (AESND) & Controller Input

**Files reviewed (12)** · **Bugs: 3** (Critical: 0, High: 1, Medium: 1, Low: 1)

### BUG-042 — `[HIGH]` `[memory-safety]` AiLenChanged trusts the raw AI_LEN/AI_DRAM_ADDR registers: reads past RDRAM, and a negative length makes memcpy copy ~4 GB

- **Status**: `[x] Fixed`
- **Location**: [audio.c:78-99](file://gc_audio/audio.c#L78-L99) (`gc_audio/audio.c`) — `AiLenChanged`
- **Details**: `stream = AudioInfo.RDRAM + (*AI_DRAM_ADDR_REG & 0xFFFFFF)` allows offsets up to 16 MB (RDRAM is 8 MB, or 4 MB on GC), and `length = *AI_LEN_REG` is the unmasked 32-bit value stored by `write_ai()` (`ai_register.ai_len = word`). Real hardware uses `AI_LEN & 0x3FFF8` (18 bits, 8-byte aligned). With a length of 0x80000000 or more, `int length` is negative, `buffered + length < BUFFER_SIZE` passes, `size = MIN(end_ptr - write_ptr, length)` is negative, and `memcpy(write_ptr, stream, size)` receives a ~4 GB `size_t`. Positive lengths up to `BUFFER_SIZE` still read `stream + length` past the end of RDRAM. The function runs with IRQs disabled.
- **Impact**: A game writing an out-of-range AI length or address (or garbage after a crash) crashes the console inside an IRQ-disabled section, or plays host memory as audio.
- **Suggested Fix**: Mask with `length = *AI_LEN_REG & 0x3FFF8` and `addr = *AI_DRAM_ADDR_REG & 0xFFFFF8`, clamp `length` to `RDRAMSize - addr`, and keep `length` unsigned.

### BUG-043 — `[MEDIUM]` `[memory-safety]` Controller config loader indexes button tables with signed, unchecked file data

- **Status**: `[x] Fixed`
- **Location**: [input.c:433-472](file://gc_input/input.c#L433-L472) (`gc_input/input.c`) — `load_configurations`
- **Details**: `getPointer()` does `fread(&index, 4, 1, f); return list + (index % size);`. A negative `index` (corrupt or old-version config file) gives a negative remainder and a pointer before `buttons[]`/`analog_sources[]`/`menu_combos[]`. A short read leaves `index` uninitialised. The only validation is a 4-byte magic. `inverted` is read raw as well.
- **Impact**: A corrupted `controls` file on SD/USB makes `isHeld(config->X)` dereference arbitrary memory on every input poll (crash at boot or on game start), and `save_configurations()` writes the garbage back.
- **Suggested Fix**: Check each `fread` return, reject `index < 0 || index >= size` (fall back to `config_default`), and mask `inverted & 3`.

### BUG-044 — `[LOW]` `[undefined-behavior]` Audio frequency divides by AI_DACRATE + 1 without guarding the wrap to zero, and passes 0 Hz to AESND

- **Status**: `[x] Fixed`
- **Location**: [audio.c:58-75](file://gc_audio/audio.c#L58-L75) (`gc_audio/audio.c`) — `AiDacrateChanged`
- **Details**: `freq = 48681812 / (*AudioInfo.AI_DACRATE_REG + 1)` (and the PAL/MPAL variants) use the raw 32-bit register. A value of 0xFFFFFFFF divides by zero, and very large values yield `freq == 0`, which is then passed to `AESND_SetVoiceFrequency()` and used as the divisor basis in `AiLenChanged()`'s ratio computation. Hardware only uses the low 14 bits. `write_ai()` in `memory.c` performs the same unguarded division (with `if (f)` only after the divide).
- **Impact**: Garbage DACRATE writes give silent or stalled audio and implementation-defined divide results (PowerPC `divwu` by zero returns an undefined value without trapping).
- **Suggested Fix**: Mask `AI_DACRATE & 0x3FFF` before dividing and clamp `freq` to a sane range (for example 4-96 kHz).

---

## 8. Main Loop, ROM Loading & Caches, Savestates, MEM2, Wii VM & Drivers

**Files reviewed (30)** · **Bugs: 12** (Critical: 2, High: 4, Medium: 3, Low: 3)

### BUG-045 — `[CRITICAL]` `[memory-safety]` The large-MEM2 ROM cache starts at BLOCKS_HI, overlapping the 4 MB RecompCache metadata heap

- **Status**: `[x] Fixed`
- **Location**: [MEM2.h:71-104](file://gc_memory/MEM2.h#L71-L104) (`gc_memory/MEM2.h`) — `UNCLAIMED_LO / ROMCACHE_128MB_LO / ROMCACHE_256MB_LO`
- **Details**: `RECOMPMETA_LO` is defined as `BLOCKS_HI`, and `UNCLAIMED_LO` (the start of 'unclaimed' MEM2) is also `BLOCKS_HI` instead of `RECOMPMETA_HI`. `ROMCACHE_128MB_LO` and `ROMCACHE_256MB_LO` are both `UNCLAIMED_LO` (0x92EF1000), so on consoles where `SYS_GetPhysicalMem2Size()`/`SYS_GetSimulatedMem2Size()` report 128 MB or 256 MB, `ROMCache_init()` (`main/ROM-Cache-MEM2.c:62-91`) places the ROM image directly on top of the `meta_cache` lwp heap that `RecompCache_Init()` creates at `RECOMPMETA_LO`. The 64/192 MB windows also run straight through 0x933E0000-0x94000000, which the header itself labels as Starlet-reserved (`MEM2_HI`).
- **Impact**: On dual-rank-MEM2 Wiis and on Wii U (the configurations the last two commits enabled), starting the dynarec writes heap control blocks over the first megabytes of the ROM (boot and main game code), and ROM writes corrupt recompiler metadata. Games crash or misbehave immediately, and the IOS region may be overwritten.
- **Suggested Fix**: Define `UNCLAIMED_LO` as `RECOMPMETA_HI`, and place the large ROM cache windows so they do not cross `MEM2_HI` (e.g. start them at 0x94000000 as the 64-in-128 / 64-in-256 variants already do). Add a compile-time check that the regions do not overlap.

### BUG-046 — `[CRITICAL]` `[memory-safety]` Savestate event-queue loader overflows the 1 KB stack buffer on truncated or corrupt files

- **Status**: `[x] Fixed`
- **Location**: [savestates_gc.c:236-246](file://main/savestates_gc.c#L236-L246) (`main/savestates_gc.c`) — `savestates_load / load_eventqueue_infos`
- **Details**: `savestates_load()` reads the interrupt queue into `char buf[1024]` with `while(1) { gzread(f, buf+len, 4); if (*(unsigned long*)&buf[len] == 0xFFFFFFFF) break; gzread(f, buf+len+4, 4); len += 8; }`. There is no bound on `len` and no check of the `gzread` return value. On a truncated, empty or corrupted file, gzread stops writing and the loop keeps reading stale stack bytes until it happens to see 0xFFFFFFFF, walking `buf+len` past the end of the frame and overwriting the saved LR and caller frames. `load_eventqueue_infos()` then re-walks the same unterminated buffer and calls `add_interupt_event_count()` for each entry, which in turn indexes the 256-entry queue pool (see the `queue_free` bug).
- **Impact**: Loading a damaged savestate, or one emptied by `savestates_exists(SAVESTATE)`, smashes the stack and crashes the console or jumps to an arbitrary address. A crafted `.st#` file on SD is a code-execution vector.
- **Suggested Fix**: Bound the loop (`len + 8 <= sizeof(buf) - 4`, at most ~QUEUE_SIZE entries), check every `gzread` return (abort the load and restore the previous state on a short read), and pass the length to `load_eventqueue_infos()`. Ideally add a header with magic, version, build flags and ROM CRC before any state is overwritten.

### BUG-047 — `[HIGH]` `[memory-safety]` Zipped ROM size is trusted from the header, and short reads make the load loop spin forever

- **Status**: `[x] Fixed`
- **Location**: [ROM-Cache-MEM2.c:42-55, 126-189](file://main/ROM-Cache-MEM2.c#L42-L55) (`main/ROM-Cache-MEM2.c`) — `ROMCache_init / ROMCache_load`
- **Details**: For zipped ROMs, `rom_length = bswap32(pkzip.uncompressedSize)` comes straight from the ZIP local header and decides both `ROMTooBig` and the end of the load loop. `inflate_chunk(ROMCache + i, ...)` writes however much data the stream actually inflates, so a stream larger than the header claims writes past the end of the cache window into the TLB LUT, texture cache and other MEM2 regions. In both loops, a `romFile_readFile()` that returns 0 (truncated file, `file->size` larger than the data, or a removed SD card) or an `inflate_chunk()` that produces 0 bytes leaves `i` unchanged, so `while (i < rom_length)` never exits. The root cause is in `main/gczip.c:39-71`: `inflate_chunk(dst, src, length)` takes no output capacity, inflates until the input is exhausted (one 2 KB input chunk can expand to about 2 MB), treats `Z_DATA_ERROR`/`Z_NEED_DICT`/`Z_BUF_ERROR` as success, and sets `zs.avail_in = length - zipoffset` even when the local header's filename+extra length exceeds the first chunk, which wraps to a huge unsigned value.
- **Impact**: A malformed or truncated `.zip`/`.z64` corrupts MEM2 or hangs the loader with no way to cancel.
- **Suggested Fix**: Cap writes at `ROMCacheSize` (pass the remaining space to `inflate_chunk`), treat `bytes_read == 0` as an error, and check the inflated total against `uncompressedSize` at the end. Give `inflate_chunk` a `dst_capacity` argument (stop once `bufferoffset` would exceed it), return an error for every `res` other than `Z_OK`/`Z_STREAM_END`, and reject headers whose `zipoffset >= length`.

### BUG-048 — `[HIGH]` `[logic-bug]` Choosing 'Save State' truncates the existing slot immediately, and loads overwrite live state from unvalidated files

- **Status**: `[x] Fixed`
- **Location**: [savestates_gc.c:66-79, 158-246](file://main/savestates_gc.c#L66-L79) (`main/savestates_gc.c`) — `savestates_exists / savestates_load`
- **Details**: `savestates_exists(SAVESTATE)` (called by `Func_SaveState()` in `menu/CurrentRomFrame.cpp:316`) probes the slot with `gzopen(filename, "wb")`, which truncates the existing savestate to an empty gzip stream before the actual save is deferred via `savestates_job`. If the user then loads another ROM (`loadROM()` clears `savestates_job`), exits or the console loses power, the previous savestate is gone. On load, nothing is validated: there is no magic/version/ROM identity, no `gzread` result checks, and no layout check (GC builds save 4 MB of RDRAM and USE_TLB_CACHE node lists, Wii builds save 8 MB and two 1 MB LUTs), so a mismatched or partial file overwrites RDRAM, CPU registers, flashram pointers and TLB-cache pages with garbage. Under USE_TLB_CACHE, `numNodesWritten_r/_w` and `tlbpage` are fed unchecked into `TLBCache_set_r/_w`.
- **Impact**: Data loss of the user's savestate, and crashes or corrupted emulation after loading states from another build/console type or a partially written file.
- **Suggested Fix**: Probe existence with `"rb"` (or `stat`) and, for SAVESTATE, only check the directory is writable. Write to a temporary file and rename on success. Prefix states with a header (magic, version, RDRAM size, TLB mode, ROM CRC) and refuse mismatches before touching emulator state.

### BUG-049 — `[HIGH]` `[memory-safety]` GameCube ROM block cache: underflowing block length overflows a 64 KB block, evicted blocks leave dangling pointers, and short reads loop forever

- **Status**: `[x] Fixed`
- **Location**: [ROM-Cache.c:94-125, 202-247](file://main/ROM-Cache.c#L94-L125) (`main/ROM-Cache.c`) — `ROMCache_pointer / ROMCache_load_block / ensure_block / ROMCache_load`
- **Details**: On GC the ROM cache is a 2 MB MEM1 array, so nearly every ROM takes the `ROMTooBig` 64 KB-block path. (1) `ROMCache_load_block()` reads `rom_offset + BLOCK_SIZE > ROMSize ? ROMSize - rom_offset : BLOCK_SIZE` bytes. For a block at or past the end of the ROM (reachable through `fast_mem_access()`/`ROMCache_pointer()` for any physical address >= 0x10000000, see the ROM-read finding), `ROMSize - rom_offset` underflows to ~4 GB and the read overruns the 64 KB slot. A negative `romFile_readFile()` result is stored in `u32 bytes_read` and passed to `byte_swap()`, which then swaps ~4 GB. (2) `ROMCache_pointer()` returns `ROMBlocks[block] + offset` without touching `ROMBlocksLRU`, so the pointer stored by the dynarec in `dst_block->mips_code` (and pointers held by `read_rom*`) can refer to a block that the next `ensure_block()` evicts and refills with different ROM data. (3) `ROMCache_load()` only checks `bytes_read < 0`, so a 0-byte read (truncated file, removed media) never advances `offset` and loops forever. (4) For `ROMSize > 256 MB`, `for (; i < ROMSize/BLOCK_SIZE; ++i) ROMBlocks[i] = 0;` writes past `ROMBlocks[4096]`.
- **Impact**: Wild jumps into cart space, or large/odd ROM images, overflow MEM1 memory. Recompiled code from ROM can silently come from the wrong block. A flaky SD/DVD read hangs the loader.
- **Suggested Fix**: Clamp block loads to `rom_offset < ROMSize` (return a zero-filled block otherwise) and keep `bytes_read` signed. Update LRU in `ROMCache_pointer()` and pin blocks referenced by recompiled code (or invalidate those blocks on eviction). Treat `bytes_read <= 0` as an error and reject `ROMSize > MAX_ROMSIZE`.

### BUG-050 — `[HIGH]` `[memory-safety]` ISO9660 directory parser overflows the DVD TOC (128-byte names, 2048 entries) and reads past its 2 KB sector buffer

- **Status**: `[x] Fixed`
- **Location**: [gc_dvd.c:323-433](file://main/gc_dvd.c#L323-L433) (`main/gc_dvd.c`) — `read_direntry / read_directory`
- **Details**: `read_direntry()` copies the on-disc name length `nl` (up to 255) into `DVDToc->file[files].name[128]` with `memcpy(name, direntry, nl); name[nl] = 0;`, and directories append a `'/'` at `name[nl++]`. It never bounds `files` against `MAXIMUM_ENTRIES_PER_DIR` (2048). For `nl < 2`, `name[nl - 2]` indexes before the buffer. `read_directory()` advances `ptr += nrb` and only resynchronises when `ptr >= 2048`, so a record that straddles the sector end makes `read_direntry()` read up to ~290 bytes past the 2048-byte `memalign` buffer. `memalign` results and `read_sector()` errors inside the loop are unchecked. `fileBrowser_DVD_readDir()` (`fileBrowser/fileBrowser-DVD.c:120-135`) then evaluates `name[strlen(name)-1]` for the empty '..' entry, which reads and may write `name[-1]` (the previous entry's `attr`, or the heap chunk header for entry 0).
- **Impact**: Browsing a burned GameCube disc (DVD loader in GC builds) with long Joliet/ISO names or a huge directory corrupts the heap and crashes the file browser. A crafted disc can overwrite heap metadata.
- **Suggested Fix**: Clamp `nl` to `sizeof(name) - 2`, stop when `files == MAXIMUM_ENTRIES_PER_DIR`, reject records with `nrb < 34` or `ptr + nrb > 2048`, guard `nl >= 2` before the `';'` strip, and check allocations and read errors.

### BUG-051 — `[MEDIUM]` `[memory-safety]` Settings parser scans past the end of the line for separators and closing quotes, writing NUL out of bounds

- **Status**: `[x] Fixed`
- **Location**: [main_gc-menu2.cpp:757-798](file://main/main_gc-menu2.cpp#L757-L798) (`main/main_gc-menu2.cpp`) — `setOption / handleConfigPair / readConfig`
- **Details**: `handleConfigPair()` advances `vs` with `while (*vs != ' ' && *vs != '\t' && *vs != ':' && *vs != '=') ++vs;` with no check for `'\0'` or `'\n'`, then writes `*(vs++) = 0`. A blank line, a line with no separator, or a 255-character line truncated by `fgets` walks off the 256-byte stack buffer `line` (or off an `argv[]` string) and stores a zero wherever the next separator byte is found. `setOption()` likewise runs `while (*++p != '"');` to find the closing quote and writes `*p = 0` past the buffer when it is missing. Numeric values are parsed by `atoi` into a `char`, so `Core = 256` wraps to 0 and passes the range check (see the Core=0 dispatch bug).
- **Impact**: A hand-edited or truncated `settings.cfg` (or homebrew-channel arguments) corrupts the stack at boot, causing a crash before the menu appears and leaving the user unable to recover without deleting the file.
- **Suggested Fix**: Stop both scans at `'\0'`/`'\n'`/`'\r'` and skip malformed lines, parse numbers with `strtol` into an `int` and range-check before narrowing, and ignore unterminated strings.

### BUG-052 — `[MEDIUM]` `[resource-leak]` NAND-backed ROM VM ignores ISFS errors in the page-fault path and leaks the mutex and file on init failure

- **Status**: `[x] Fixed`
- **Location**: [wii_vm.c:223-300, 348-365, 417-504](file://main/wii_vm.c#L223-L300) (`main/wii_vm.c`) — `VM_Init / VM_Deinit / vm_dsi_handler`
- **Details**: `vm_dsi_handler()` services a page fault with `ISFS_Seek`/`ISFS_Write` (dirty page eviction) and `ISFS_Seek`/`ISFS_Read` (page-in) and never checks their results. A failed read leaves the physical page holding the previous virtual page's data, which is then mapped as the faulting page. `VM_Init()` returns NULL on `ENOENT`/`ENOSPC` after `LWP_MutexInit()` and `ISFS_Open()` succeeded, without destroying the mutex or closing the fd, and `i = ISFS_Seek(...)` stores a negative error into a `u32`, which skips the pagefile growth loop. `VM_Deinit()` tests `if (pagefile_fd)`, so fd 0 is never closed and a second call closes fd -1.
- **Impact**: For ROMs larger than the MEM2 cache, a NAND hiccup or full NAND causes silently corrupted ROM pages: crashes or garbage that look like emulation bugs. Repeated ROM loads after an init failure leak IOS file descriptors and kernel mutexes.
- **Suggested Fix**: Check every ISFS return in the fault handler (on failure, retry, or halt emulation with an error), unwind the mutex and fd on each `VM_Init()` error path, keep the `ISFS_Seek` result signed, and use `pagefile_fd >= 0` as the open test.

### BUG-053 — `[MEDIUM]` `[memory-safety]` IDE-EXI identify string trimming underflows an unsigned index and zeroes memory backwards; sector I/O spins forever on a hung drive

- **Status**: `[x] Fixed`
- **Location**: [ata.c:263-274, 322-383](file://main/ata.c#L263-L274) (`main/ata.c`) — `_ataDriveIdentify / _ataReadSector / _ataWriteSector`
- **Details**: The serial/model trimming loops use `u32 i` with `while ((s[i] == ' ' || !s[i]) && i >= 0) { s[i] = 0; i--; }`. `i >= 0` is always true for an unsigned type, so a drive whose 20-byte serial (or 40-byte model) is all spaces/NULs (common on CF/SD-to-IDE adapters) decrements `i` past 0 to 0xFFFFFFFF and keeps zeroing bytes before `ataDriveInfo.serial` until it reaches a non-space byte, which corrupts other globals. `_ataReadSector()`/`_ataWriteSector()` (and `ataUnlock()`) wait with unbounded `while (status & ATA_SR_BSY)` / `while (!(status & ATA_SR_DRQ))` loops and never check `ATA_SR_ERR`.
- **Impact**: Using an IDE-EXI adapter with certain CF cards corrupts BSS when the drive is probed, and a removed or failing drive hangs the console instead of reporting an I/O error to libfat.
- **Suggested Fix**: Use a signed index (`int i = 19; while (i >= 0 && ...)`), start the trim at the last valid byte (19/39), and add timeouts plus ERR checks to every status-polling loop.

### BUG-054 — `[LOW]` `[memory-safety]` COP0 registers are saved as 8 bytes each from a 4-byte array (out-of-bounds read of reg_cop0[32])

- **Status**: `[x] Fixed`
- **Location**: [savestates_gc.c:142-143, 221-225](file://main/savestates_gc.c#L142-L143) (`main/savestates_gc.c`) — `savestates_save / savestates_load`
- **Details**: The save loop does `for (i=0;i<32;i++) gzwrite(f, reg_cop0+i, 8);` 'for compatibility'. `reg_cop0` is `unsigned int[32]`, so each write also stores the next register, and the final iteration reads 4 bytes past the end of the array. The loader reads 4 + 4 bytes per entry, so the format is consistent, but the save reads out of bounds.
- **Impact**: Leaks 4 bytes of an adjacent global into every savestate. With LTO reordering globals this is harmless but technically undefined.
- **Suggested Fix**: Write `reg_cop0[i]` followed by an explicit 4-byte zero pad.

### BUG-055 — `[LOW]` `[logic-bug]` Frame limiter uses the 32-bit gettick() counter, which wraps in microseconds every ~70.7 s

- **Status**: `[x] Fixed`
- **Location**: [timers.c:90-151](file://main/timers.c#L90-L151) (`main/timers.c`) — `new_frame / new_vi`
- **Details**: `CurrentFPSTime = ticks_to_microsecs(gettick())` converts the 32-bit lower time-base word (60.75 MHz on Wii, 40.5 MHz on GC). The resulting microsecond value wraps at about 70.7 M (Wii) / 106 M (GC) instead of at 2^32, so `Dif = CurrentFPSTime - LastFPSTime` and `CalculatedTime - CurrentFPSTime` produce huge or negative values once per wrap. The code also adds a negative or skipped `time` to `CurrentFPSTime` even when no sleep happened.
- **Impact**: A periodic hitch about once a minute: frame pacing skips a sleep (a short speed-up) and the FPS/VI counters reset, which perturbs pitch scaling (`Timers.vis` feeds `AESND_SetVoiceFrequencyRatio`).
- **Suggested Fix**: Use the 64-bit `gettime()` with `diff_usec()`/`ticks_to_microsecs` on u64 values, and only advance `CurrentFPSTime` when `usleep` was actually called.

### BUG-056 — `[LOW]` `[logic-bug]` DVD reads busy-wait with no timeout, and read_safe ignores alignment and allocation failure

- **Status**: `[x] Fixed`
- **Location**: [gc_dvd.c:177-198, 292-321](file://main/gc_dvd.c#L177-L198) (`main/gc_dvd.c`) — `DVD_LowRead64 / read_safe`
- **Details**: `DVD_LowRead64()` spins on `while (dvd[7] & 1);` with no timeout or error interrupt handling, so a stalled drive hangs the console. It also silently truncates non-4-byte-aligned offsets (`offset >> 2`). `read_safe()` reads 32 KB at the raw (unaligned) `offset` into an unchecked `memalign(32, 32768)` buffer, computes `off = offset & 32767` but never uses it to pick the copy start, and sets `rl = 32768` instead of `32768 - off` when more data remains.
- **Impact**: Scratched discs or a removed disc hang the loader. Unaligned callers would get shifted data.
- **Suggested Fix**: Add a timeout on the DI transfer, align the offset down and copy from `sector_buffer + (offset & 3)`, use `rl = min(len, 32768 - off)`, and check `memalign`.

---

## 9. File Browsers & Storage Backends (libfat, SMB, DVD, Memory Card)

**Files reviewed (12)** · **Bugs: 4** (Critical: 0, High: 2, Medium: 1, Low: 1)

### BUG-057 — `[HIGH]` `[memory-safety]` Directory listing sprintf's '<dir>/<d_name>' into 128-byte name fields (heap overflow on long filenames)

- **Status**: `[x] Fixed`
- **Location**: [fileBrowser-libfat.c:182-205](file://fileBrowser/fileBrowser-libfat.c#L182-L205) (`fileBrowser/fileBrowser-libfat.c`) — `fileBrowser_libfat_readDir`
- **Details**: `fileBrowser_file.name` is `char[FILE_BROWSER_MAX_PATH_LEN]` = 128 bytes, but `readDir` does `sprintf((*dir)[i].name, "%s/%s", file->name, ent->d_name)` where `d_name` can be 255 bytes (FAT LFN / exFAT) and `file->name` is already up to 127 bytes. Long ROM names (No-Intro names with region and revision tags in nested folders easily exceed 128 bytes) overflow into the following entries' `offset`/`size`/`attr` and past the end of the realloc'd array. `malloc`/`realloc` results are unchecked (the array grows by one entry per file, O(n^2)), `stat()` failures leave `fstat` uninitialised, and the `opendir` failure path returns without `continueRemovalThread()`.
- **Impact**: Opening a folder with long filenames corrupts the heap (crash in the browser or later in malloc) and records wrong sizes/attributes. The removal thread stays suspended after a failed open.
- **Suggested Fix**: Use `snprintf` and skip (or truncate safely) entries that do not fit, preferably raising `FILE_BROWSER_MAX_PATH_LEN` to at least 512 (`MAXPATHLEN`). Grow the array geometrically with checked `realloc`, check `stat()`, and resume the removal thread on every exit path.

### BUG-058 — `[HIGH]` `[memory-safety]` Memory-card save I/O double-frees on write failure, never closes files, and over-reads card data

- **Status**: `[x] Fixed`
- **Location**: [fileBrowser-CARD.c:73-151](file://fileBrowser/fileBrowser-CARD.c#L73-L151) (`fileBrowser/fileBrowser-CARD.c`) — `fileBrowser_CARD_readFile / fileBrowser_CARD_writeFile`
- **Details**: In `fileBrowser_CARD_writeFile()`, when `CARD_Write()` fails the inner block frees `tmpBuffer` and then falls through to the trailing `if (tmpBuffer) free(tmpBuffer);`, a double free. This happens when the card is pulled, is full, or an existing save file is smaller than the new `newLength` (an older save size). `CardFile` is never closed on any failure path. In `fileBrowser_CARD_readFile()`, every `CARD_Open()` result other than `CARD_ERROR_NOFILE` is treated as success (so `CardFile.len` may be garbage), the `memalign` result is unchecked, `memcpy(buffer, tbuffer + 0x40 + sizeof(CARDIcon), length)` does not verify that `length + header <= CardFile.len`, and the success path never calls `CARD_Close()`.
- **Impact**: Heap corruption whenever a GameCube memory-card save fails to write, plus leaked card file handles that eventually make all card I/O fail until remount, and out-of-bounds reads from short or foreign save files.
- **Suggested Fix**: Free `tmpBuffer` exactly once (single cleanup label), `CARD_Close()` on all paths, check `CARD_Open() == CARD_ERROR_READY`, validate `CardFile.len >= 0x40 + sizeof(CARDIcon) + length`, and delete and recreate the file when the existing one is too small.

### BUG-059 — `[MEDIUM]` `[logic-bug]` Cached ROM FILE* ignores which file is requested, and error paths leave the removal thread paused

- **Status**: `[x] Fixed`
- **Location**: [fileBrowser-libfat.c:300-325, 222-244](file://fileBrowser/fileBrowser-libfat.c#L300-L325) (`fileBrowser/fileBrowser-libfat.c`) — `fileBrowser_libfatROM_readFile / fileBrowser_libfat_readFile / fileBrowser_libfat_writeFile`
- **Details**: `fileBrowser_libfatROM_readFile()` opens `file->name` only `if (!fd)` and then serves every later request from that cached `fd`, whatever `file->name` is. `loadROM()`/`ROMCache_deinit()` never call `romFile_deinit()`, so selecting a second ROM in the same browser session (after a failed load, or any path that does not go back through `LoadRomFrame`) reads the previous ROM's bytes with the new ROM's `file->size`. In `fileBrowser_libfat_readFile()`/`_writeFile()`/`libfatROM_readFile()`, an `fopen` failure returns `FILE_BROWSER_ERROR` before `continueRemovalThread()`. `writeFile` opens with `"wb"` (truncating) and then `fseek`s to `file->offset`, so any write at a nonzero offset destroys the preceding data. `fseek` results are unchecked.
- **Impact**: The wrong ROM data is loaded under the new ROM's name and save paths, which can overwrite the wrong game's saves. A missing save file permanently stops SD/USB hot-removal detection.
- **Suggested Fix**: Store the path alongside `fd` and reopen when `strcmp(path, file->name)` differs (or call `romFile_deinit()` at the start of `loadROM()`), resume the removal thread on all paths, and open with `"r+b"` (falling back to `"wb"`) when `offset != 0`.

### BUG-060 — `[LOW]` `[concurrency]` Device-removal thread state is shared without synchronisation, and libfat calls are not serialised against it

- **Status**: `[x] Fixed`
- **Location**: [fileBrowser-libfat.c:63-160](file://fileBrowser/fileBrowser-libfat.c#L63-L160) (`fileBrowser/fileBrowser-libfat.c`) — `removalCallback / pauseRemovalThread / fileBrowser_libfat_init`
- **Details**: `sdMounted`, `fatMounted`, `sdNeedsUnmount`, `fatNeedsUnmount` and `rThreadRun` are plain `static char`/`int` written by both `removalCallback()` and the main thread. `pauseRemovalThread()` sets `rThreadRun = 0` and busy-waits for the thread to self-suspend, but the thread calls `frontsd->isInserted()`/`usb->isInserted()` (which issue IOS requests) between checks, so a pause request that arrives mid-probe races with `fatMountSimple`/`fatUnmount` on the main thread. `libfatROM_readFile()` only pauses the thread when `stop` is set, so in-game ROM streaming (for zipped/VM ROMs) runs concurrently with removal probes.
- **Impact**: Rare missed removals or double unmounts and IOS request interleaving, leading to hangs during hot-plug.
- **Suggested Fix**: Protect the mount state with an LWP mutex (or make it `volatile` and confine writes to one thread), and pause the removal thread around all libfat I/O.

---

## 10. libgui Framework & Menu System

**Files reviewed (66)** · **Bugs: 3** (Critical: 0, High: 0, Medium: 1, Low: 2)

### BUG-061 — `[MEDIUM]` `[memory-safety]` Auto-load copies the 256-byte romPath setting into a 128-byte fileBrowser name and skips romFile_deinit

- **Status**: `[x] Fixed`
- **Location**: [LoadRomFrame.cpp:120-145](file://menu/LoadRomFrame.cpp#L120-L145) (`menu/LoadRomFrame.cpp`) — `Func_LoadFromAuto`
- **Details**: `romPath` is a `char[CONFIG_STRING_SIZE]` (256) filled from `settings.cfg` via `strncpy(..., 255)`, but `Func_LoadFromAuto()` does `strcpy(topLevel_libfat_Auto.name, &romPath[0])` into `char name[FILE_BROWSER_MAX_PATH_LEN]` (128), overflowing into `topLevel_libfat_Auto`'s other fields and the adjacent `topLevel_libfat_Default` global. Unlike `Func_LoadFromSD`/`Func_LoadFromUSB`, it switches `romFile_*` without first calling `romFile_deinit()`, so the cached ROM `FILE*` from a previously loaded ROM is reused (see the libfatROM finding). The `usb:` to `fat` rewrite also turns `usb1:` into the unmounted `fat1:`.
- **Impact**: A long saved ROM path (deep folder trees) corrupts the default SD browse path or crashes at boot with SkipMenu/auto-load. Auto-loading after a manual load can boot the previous ROM's data.
- **Suggested Fix**: Use `snprintf(topLevel_libfat_Auto.name, sizeof(...), "%s", romPath)` and refuse paths that do not fit, call `romFile_deinit(romFile_topLevel)` before switching, and normalise `usbN:` to `fat:`.

### BUG-062 — `[LOW]` `[memory-safety]` Message box text is copied with strncpy at full buffer width, leaving it unterminated for 512+ byte messages

- **Status**: `[x] Fixed`
- **Location**: [MessageBox.cpp:44-45, 135-136, 159-160](file://libgui/MessageBox.cpp#L44-L45) (`libgui/MessageBox.cpp`) — `MessageBox::setMessage / MessageBox::askMessage`
- **Details**: `strncpy(messageBoxText, string, MESSAGEBOX_TEXT_WIDTH)` with `messageBoxText[MESSAGEBOX_TEXT_WIDTH]` (512) does not write a terminator when the source is 512 bytes or longer. The ROM-info message built in `FileBrowserFrame.cpp` into `RomInfo[512]` (and future longer messages) can reach that length, after which `IplFont::drawTextBox` reads past the array.
- **Impact**: Garbage characters or reads of adjacent globals when rendering long messages.
- **Suggested Fix**: Copy at most `MESSAGEBOX_TEXT_WIDTH - 1` bytes and set the final byte to `'\0'` (or use `snprintf`).

### BUG-063 — `[LOW]` `[logic-bug]` Word-wrap uses assignment (numTokens = 0) instead of comparison and drops the first character of an over-long final word

- **Status**: `[x] Fixed`
- **Location**: [IPLFont.cpp:330-356](file://libgui/IPLFont.cpp#L330-L356) (`libgui/IPLFont.cpp`) — `IplFont::drawTextBox`
- **Details**: At the end of the string the check is `if ((stringWidth + tokenWidth <= maxWidth) || (numTokens = 0))`. The second operand assigns 0 and is always false, so a final word that is wider than `maxWidth` on a line with no earlier tokens takes the else branch with `lineStop == lineStart`: it draws an empty line, then draws from `lineStop + 1`, skipping the word's first character. The `malloc` results for `stringDraw` are also unchecked.
- **Impact**: Long single-token messages (file paths, ROM names in message boxes) render with a blank line and a missing first character.
- **Suggested Fix**: Use `numTokens == 0` and check `malloc` (or draw from a stack buffer).

---
