/**
 * Wii64 - ROM-Cache.c (GC ROM Cache)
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
#include <stdint.h>
#include <string.h>
#include <malloc.h>
#include "../fileBrowser/fileBrowser.h"
#include "../gui/gui_GX-menu.h"
#include "../r4300/r4300.h"
#include "../gui/DEBUG.h"
#include "../gui/GUI.h"
#include "ROM-Cache.h"
#include "gczip.h"

#ifdef MENU_V2
void LoadingBar_showBar(float percent, const char* string);
#define PRINT DUMMY_print
#define SETLOADPROG DUMMY_setLoadProg
#define DRAWGUI DUMMY_draw
#else
#define PRINT GUI_print
#define SETLOADPROG GUI_setLoadProg
#define DRAWGUI GUI_draw
#endif

#define ROMCACHE_SIZE 2*1024*1024
static char GC_ROM_CACHE[ROMCACHE_SIZE] __attribute__((aligned(32)));
static char *ROMCACHE_LO = &GC_ROM_CACHE[0];

#define BLOCK_SIZE  (64*1024)
#define BLOCK_MASK  (BLOCK_SIZE-1)
#define OFFSET_MASK (0xFFFFFFFF-BLOCK_MASK)
#define BLOCK_SHIFT (16)	//only change ME and BLOCK_SIZE
#define MAX_ROMSIZE (256*1024*1024)
#define NUM_BLOCKS  (MAX_ROMSIZE/BLOCK_SIZE)

static u32   ROMSize;
static int   ROMTooBig;
static char* ROMBlocks[NUM_BLOCKS];
static u32   ROMBlocksLRU[NUM_BLOCKS]; // Time of last use of each block
static u32   ROMBlocksClock;

// Mark a block as most recently used
static inline void touch_block(u32 block){
	ROMBlocksLRU[block] = ++ROMBlocksClock;
}
static fileBrowser_file* ROMFile;
static char readBefore = 0;

extern void showLoadIcon(void);
extern void pauseAudio(void);
extern void resumeAudio(void);
extern BOOL hasLoadedROM;

void DUMMY_print(char* string) { }
void DUMMY_setLoadProg(float percent) { }
void DUMMY_draw() { }

static void ensure_block(u32 block);

void ROMCache_init(fileBrowser_file* f){
  readBefore = 0; //de-init byteswapping
  ROMFile = f;
	ROMSize = f->size;
	ROMTooBig = ROMSize > ROMCACHE_SIZE;

	rom_length = ROMSize;
	romFile_seekFile(f, 0, FILE_BROWSER_SEEK_SET);	// Lets be nice and keep the file at 0.
}

void ROMCache_deinit(){
	//we don't de-init the romFile here because it takes too much time to fopen/fseek/fread/fclose
}


void* ROMCache_pointer(u32 rom_offset){
	if(ROMTooBig){
		u32 block = (rom_offset >> BLOCK_SHIFT) & (NUM_BLOCKS-1);
		u32 block_offset = rom_offset & BLOCK_MASK;
		
		ensure_block(block);
		// Keep blocks that are being executed or read from being evicted first
		touch_block(block);
		
		return ROMBlocks[block] + block_offset;
	} else {
		return ROMCACHE_LO + rom_offset;
	}
}

static void ROMCache_load_block(char* dst, u32 rom_offset){
	int bytes_read = 0;
	if(rom_offset < ROMSize){
		showLoadIcon();
		romFile_seekFile(ROMFile, rom_offset, FILE_BROWSER_SEEK_SET);
		bytes_read = romFile_readFile(ROMFile, dst, rom_offset + BLOCK_SIZE > ROMSize ? ROMSize-rom_offset:BLOCK_SIZE);
		if(bytes_read < 0) bytes_read = 0;
		byte_swap(dst, bytes_read);
	}
	// Past the end of the ROM (or on a failed read) the block reads as zeros
	if(bytes_read < BLOCK_SIZE)
		memset(dst + bytes_read, 0, BLOCK_SIZE - bytes_read);
}

static void ensure_block(u32 block){
	if(!ROMBlocks[block]){
		// The block we're trying to read isn't in the cache
		// Find the Least Recently Used Block
		int i, lru_i = -1;
		u32 lru_age = 0;
		for(i=0; i<NUM_BLOCKS; ++i) {
			if(ROMBlocks[i] && ROMBlocksClock - ROMBlocksLRU[i] >= lru_age) {
				lru_i = i, lru_age = ROMBlocksClock - ROMBlocksLRU[i];
			}
		}
		ROMBlocks[block] = ROMBlocks[lru_i]; // Take its place
		ROMBlocks[lru_i] = 0; // Evict the LRU block
		ROMCache_load_block(ROMBlocks[block], block << BLOCK_SHIFT);
		touch_block(block);
	}
}

void ROMCache_read(u8* dest, u32 offset, u32 length){
   
  if(ROMTooBig){
		u32 block = offset>>BLOCK_SHIFT;
		u32 length2 = length;
		u32 offset2 = offset&BLOCK_MASK;
		
		while(length2 && block < NUM_BLOCKS){
			ensure_block(block);
			
			// Set length to the length for this block
			if(length2 > BLOCK_SIZE - offset2) {
				length = BLOCK_SIZE - offset2;
			}
			else {
  			length = length2;
			}
		
			touch_block(block);
			
			// Actually read for this block
			memcpy(dest, ROMBlocks[block] + offset2, length);
			
			// In case the read spans multiple blocks, increment state
			++block; length2 -= length; offset2 = 0; dest += length; offset += length;
		}
	} else {
		memcpy(dest, ROMCACHE_LO + offset, length);
	}
}

void ROMCache_write(u8* src, u32 offset, u32 length){
   
  if(ROMTooBig){
		u32 block = offset>>BLOCK_SHIFT;
		u32 length2 = length;
		u32 offset2 = offset&BLOCK_MASK;
		
		while(length2 && block < NUM_BLOCKS){
			ensure_block(block);
			
			// Set length to the length for this block
			if(length2 > BLOCK_SIZE - offset2) {
				length = BLOCK_SIZE - offset2;
			}
			else {
  			length = length2;
			}
		
			touch_block(block);
			
			// Actually write for this block
			memcpy(ROMBlocks[block] + offset2, src, length);
			
			// In case the write spans multiple blocks, increment state
			++block; length2 -= length; offset2 = 0; src += length; offset += length;
		}
	} else {
		memcpy(ROMCACHE_LO + offset, src, length);
	}
}

int ROMCache_load(fileBrowser_file* f){
	char txt[128];
#ifndef MENU_V2
	GUI_clear();
	GUI_centerText(true);
#endif
	sprintf(txt, "Loading ROM %s into MEM1",ROMTooBig ? "partially" : "fully");
	PRINT(txt);

	if(ROMSize > MAX_ROMSIZE){
		SETLOADPROG( -1.0f );
		return -1;
	}

	romFile_seekFile(ROMFile, 0, FILE_BROWSER_SEEK_SET);
	
	u32 offset = 0;
	int bytes_read;
	u32 sizeToLoad = MIN(ROMCACHE_SIZE, ROMSize);
	while(offset < sizeToLoad){
		// Never read past the end of the cache, even after a short read
		u32 want = MIN(BLOCK_SIZE, sizeToLoad - offset);
		bytes_read = romFile_readFile(ROMFile, ROMCACHE_LO + offset, want);
		
		if(bytes_read <= 0){		// Read fail, or the file ended early!

			SETLOADPROG( -1.0f );
			return -1;
		}
		//initialize byteswapping if it isn't already
		if(!readBefore && offset + bytes_read >= 4)
		{
 			if(init_byte_swap(*(unsigned int*)ROMCACHE_LO) == BYTE_SWAP_BAD) {
 			  romFile_deinit(ROMFile);
 			  return -2;
		  }
 			readBefore = 1;
		}
		//byteswap (whole words only: a partial word is finished by the next read)
		byte_swap(ROMCACHE_LO + (offset & ~3), bytes_read + (offset & 3));
		
		offset += bytes_read;
		
		SETLOADPROG( (float)offset/sizeToLoad );
		DRAWGUI();
#ifdef MENU_V2
		LoadingBar_showBar((float)offset/sizeToLoad, txt);
#endif
	}
	
	if(ROMTooBig){ // Set block pointers if we need to
		int i;
		for(i=0; i<NUM_BLOCKS; ++i){
			ROMBlocks[i] = 0;
			ROMBlocksLRU[i] = 0;
		}
		ROMBlocksClock = 0;
		for(i=0; i<ROMCACHE_SIZE/BLOCK_SIZE; ++i){
			ROMBlocks[i] = ROMCACHE_LO + i*BLOCK_SIZE;
			touch_block(i);
		}
	}
	
	SETLOADPROG( -1.0f );
	return 0;
}



