/**
 * Wii64 - ROM-Cache-MEM2.c (Wii ROM Cache)
 * Copyright (C) 2007, 2008, 2009 Mike Slegeir
 * Copyright (C) 2007, 2008, 2009 emu_kidid
 * 
 * This is how the ROM should be accessed, this way the ROM doesn't waste RAM
 *
 * Wii64 homepage: http://www.emulatemii.com
 * email address: tehpola@gmail.com
 *                emukidid@gmail.com
 *
 *
 * This program is free software; you can redistribute it and/
 * or modify it under the terms of the GNU General Public Li-
 * cence as published by the Free Software Foundation; either
 * version 2 of the Licence, or any later version.
 *
 * This program is distributed in the hope that it will be use-
 * ful, but WITHOUT ANY WARRANTY; without even the implied war-
 * ranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public Licence for more details.
 *
**/

#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <ogc/system.h>
#include <ogc/video.h>
#include "../gc_memory/MEM2.h"
#include "ROM-Cache.h"
#include "rom.h"
#include "gczip.h"
#include "wii_vm.h"
#include <ogc/lwp_watchdog.h>

/* MEM2's size: 64 MB on a retail Wii and on a Wii U. libogc-rice could tell (development
   consoles have 128 or 256 MB); devkitPro libogc can't, so a retail console's is taken. */
#define SYS_GetPhysicalMem2Size()	(64*MB)
#define SYS_GetSimulatedMem2Size()	(64*MB)

void LoadingBar_showBar(float percent, const char* string);

static char  ROMTooBig;
static char  ROMCompressed;
static char* ROMCache = ROMCACHE_LO;
static int   ROMCacheSize = ROMCACHE_SIZE;

// How much of a window starting at UNCLAIMED_LO can be used: it must stay
// below the top of the MEM2 arena, above which IOS lives
static int unclaimed_window_size(int wanted)
{
	unsigned long lo = (unsigned long)UNCLAIMED_LO;
	unsigned long hi = (unsigned long)SYS_GetArena2Hi();
	if (hi <= lo)
		return 0;
	if (hi - lo < (unsigned long)wanted)
		wanted = (int)(hi - lo);
	return wanted & ~(64*KB - 1);
}

void ROMCache_init(fileBrowser_file* file)
{
	PKZIPHEADER pkzip;
	romFile_readFile(file, &pkzip, sizeof(PKZIPHEADER));
	romFile_seekFile(file, 0, FILE_BROWSER_SEEK_SET);
	
	if (pkzip.zipid == PKZIPID) {
		rom_length = bswap32(pkzip.uncompressedSize);
		inflate_init(&pkzip);
		ROMCompressed = 1;
	} else {
		rom_length = file->size;
		ROMCompressed = 0;
	}
	
	switch (SYS_GetPhysicalMem2Size()) {
		default:
			ROMCache = ROMCACHE_LO;
			ROMCacheSize = ROMCACHE_SIZE;
			break;
		case 128*MB:
			switch (SYS_GetSimulatedMem2Size()) {
				case 128*MB:
					ROMCache = ROMCACHE_128MB_LO;
					ROMCacheSize = unclaimed_window_size(ROMCACHE_128MB_SIZE);
					break;
				case 64*MB:
					ROMCache = ROMCACHE_64_128MB_LO;
					ROMCacheSize = ROMCACHE_64_128MB_SIZE;
					break;
				default:
					ROMCache = ROMCACHE_LO;
					ROMCacheSize = ROMCACHE_SIZE;
					break;
			}
			break;
		case 256*MB:
			switch (SYS_GetSimulatedMem2Size()) {
				case 256*MB:
					ROMCache = ROMCACHE_256MB_LO;
					ROMCacheSize = unclaimed_window_size(ROMCACHE_256MB_SIZE);
					break;
				case 128*MB:
					ROMCache = ROMCACHE_128_256MB_LO;
					ROMCacheSize = ROMCACHE_128_256MB_SIZE;
					break;
				case 64*MB:
					ROMCache = ROMCACHE_64_256MB_LO;
					ROMCacheSize = ROMCACHE_64_256MB_SIZE;
					break;
				default:
					ROMCache = ROMCACHE_LO;
					ROMCacheSize = ROMCACHE_SIZE;
					break;
			}
			break;
	}
	if (ROMCacheSize < ROMCACHE_SIZE) {
		// The large window is not available: use the standard one
		ROMCache = ROMCACHE_LO;
		ROMCacheSize = ROMCACHE_SIZE;
	}
	
	ROMTooBig = rom_length > ROMCacheSize;
}

void ROMCache_deinit()
{
	if (ROMTooBig) {
		ROMCache = NULL;
		VM_Deinit();
	}
}

void* ROMCache_pointer(u32 rom_offset)
{
	return ROMCache + rom_offset;
}

void ROMCache_read(u8* ram_dest, u32 rom_offset, u32 length)
{
	memcpy(ram_dest, ROMCache + rom_offset, length);
}

void ROMCache_write(u8* ram_src, u32 rom_offset, u32 length)
{
	memcpy(ROMCache + rom_offset, ram_src, length);
}

int ROMCache_load(fileBrowser_file* file)
{
	char txt[128];
	int bytes_read;
	unsigned i = 0;
	u64 count = 0;
	
	if (ROMTooBig) {
		void* VMBase = VM_Init(rom_length, ROMCACHE_SIZE);
		if (VMBase == NULL)
			return ROM_CACHE_ERROR_READ;
		
		ROMCache = VMBase;
		ROMCacheSize = rom_length;
	}
	
	sprintf(txt, "Loading ROM %s into MEM2", ROMTooBig ? "partially" : "fully");
	
	int swap_checked = 0;
	unsigned char buf[ZIPCHUNK];
	unsigned char* read_buf = NULL;
	unsigned int read_buf_size = 0;
	if (!ROMCompressed) {
		read_buf = memalign(32, 64*KB);
		if (read_buf) {
			read_buf_size = 64*KB;
		} else {
			read_buf = buf;
			read_buf_size = sizeof(buf);
		}
	}
	do {
		if (ROMCompressed) {
			bytes_read = romFile_readFile(file, buf, ZIPCHUNK);
			if (bytes_read <= 0) // error, or the file ended early
				return ROM_CACHE_ERROR_READ;
			
			// Never inflate past the space reserved for the ROM
			bytes_read = inflate_chunk(ROMCache + i, rom_length - i, buf, bytes_read);
			if (bytes_read < 0)
				return ROM_CACHE_ERROR_READ;
		} else {
			// When VM is active (ROMTooBig), ROMCache is a 0x7xxxxxxx virtual
			// address that IOS/USB/SD DMA cannot translate: read into an aligned
			// MEM1 buffer and copy into ROMCache so the CPU faults pages in cleanly.
			unsigned int want = rom_length - i < read_buf_size ? rom_length - i : read_buf_size;
			bytes_read = romFile_readFile(file, read_buf, want);
			if (bytes_read <= 0) { // error, or the file ended early
				if (read_buf != buf) free(read_buf);
				return ROM_CACHE_ERROR_READ;
			}
			memcpy(ROMCache + i, read_buf, bytes_read);
		}
		
		if (!swap_checked && i + bytes_read >= 4) {
			if (init_byte_swap(*(u32*)ROMCache) == BYTE_SWAP_BAD) {
				if (read_buf && read_buf != buf) free(read_buf);
				romFile_deinit(file);
				return ROM_CACHE_INVALID_ROM;
			}
			swap_checked = 1;
		}
		
		byte_swap(ROMCache + (i & ~3), bytes_read + (i & 3));
		i += bytes_read;
		
		// the bar every 3 frames (50 ms): libogc-rice's VIDEO_GetRetraceCount isn't in devkitPro libogc
		if (ticks_to_millisecs(diff_ticks(count, gettime())) > 50) {
			LoadingBar_showBar((float)i / rom_length, txt);
			count = gettime();
		}
	} while (i < rom_length);
	
	if (read_buf && read_buf != buf) free(read_buf);
	return 0;
}
