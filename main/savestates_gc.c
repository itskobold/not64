/**
 * Mupen64 - savestates.c
 * Copyright (C) 2002 Hacktarux
 * Copyright (C) 2008, 2009 emu_kidid
 *
 * Mupen64 homepage: http://mupen64.emulation64.com
 * email address: hacktarux@yahoo.fr
 *                emukidid@gmail.com
 * 
 * If you want to contribute to the project please contact
 * me first (maybe someone is already making what you are
 * planning to do).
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
 * You should have received a copy of the GNU General Public
 * Licence along with this program; if not, write to the Free
 * Software Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139,
 * USA.
 *
**/ 

#include <zlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <gccore.h>
#include "savestates.h"
#include "guifuncs.h"
#include "rom.h"
#include "../gc_memory/memory.h"
#include "../gc_memory/flashram.h"
#include "../r4300/macros.h"
#include "../r4300/r4300.h"
#include "../r4300/interupt.h"
#include "../gc_memory/TLB-Cache.h"
#include "../fileBrowser/fileBrowser-libfat.h"
#include "wii64config.h"

char* statespath = "/not64/saves/";

extern unsigned long interp_addr;
extern int *autoinc_save_slot;
void pauseAudio(void);
void resumeAudio(void);

int savestates_job = 0;
extern BOOL hasLoadedROM;
static unsigned int savestates_slot = 0;

void savestates_select_slot(unsigned int s)
{
   if (s > 9) return;
   savestates_slot = s;
}
	
/* Savestate layout (version 1):
 *   savestate_header, then the machine state in the order of savestates_parse().
 * Files without the header are legacy states and are loaded with the old layout. */
#define STATE_MAGIC      0x4E363453 /* 'N64S' */
#define STATE_VERSION    1
#ifdef USE_EXPANSION
#define STATE_RDRAM_SIZE 0x800000
#else
#define STATE_RDRAM_SIZE 0x400000
#endif
#ifdef USE_TLB_CACHE
#define STATE_FLAGS      1
#else
#define STATE_FLAGS      0
#endif
#define STATE_MAX_EVENTS 64
#define STATE_TLB_PAGES  0x100000

typedef struct {
	unsigned int magic;
	unsigned int version;
	unsigned int rdram_size;
	unsigned int flags;
	unsigned int crc1;
	unsigned int crc2;
} savestate_header;

static void savestates_filename(char *filename, size_t size, const char *suffix)
{
  snprintf(filename, size, "%s%s%s%s.st%d%s",(saveStateDevice==SAVESTATEDEVICE_FAT)?"fat:":"sd:",
           statespath, ROM_SETTINGS.goodname, saveregionstr(), savestates_slot, suffix);
}

//returns 0 on file not existing (LOADSTATE) or on the slot not being writable (SAVESTATE)
int savestates_exists(int mode)
{
  char *filename = malloc(1024);
  if(!filename) return 0;

  if(mode == SAVESTATE) {
    // Probe with a scratch file: never truncate the existing savestate here
    FILE *probe;
    savestates_filename(filename, 1024, ".tmp");
    probe = fopen(filename, "wb");
    if(probe) {
      fclose(probe);
      remove(filename);
    }
    free(filename);
    return probe != NULL;
  }

  gzFile f;
  savestates_filename(filename, 1024, "");
  f = gzopen(filename, "rb");
  free(filename);
   	
  if(!f) {
    return 0;
  }
  gzclose(f);
  return 1;
}

static int st_write(gzFile f, const void *src, unsigned int len)
{
  return gzwrite(f, (voidpc)src, len) == (int)len;
}

void savestates_save()
{ 
  gzFile f;
  char *filename, *tmpname, buf[STATE_MAX_EVENTS*8+4];
  int len, i, ok = 1;
  const unsigned int zero = 0;
  savestate_header header;
	
  filename = malloc(1024);
  tmpname = malloc(1024);
  if(!filename || !tmpname) {
    free(filename);
    free(tmpname);
    return;
  }
  savestates_filename(filename, 1024, "");
  savestates_filename(tmpname, 1024, ".tmp");

  // Write to a temporary file so a failed save never destroys the old one
  f = gzopen(tmpname, "wb");
  if(!f) {
    free(filename);
    free(tmpname);
    return;
  }
  if(stop) {
	  pauseRemovalThread();
  }
  else {
    pauseAudio();
  }

  header.magic      = STATE_MAGIC;
  header.version    = STATE_VERSION;
  header.rdram_size = STATE_RDRAM_SIZE;
  header.flags      = STATE_FLAGS;
  header.crc1       = ROM_HEADER.CRC1;
  header.crc2       = ROM_HEADER.CRC2;
  ok &= st_write(f, &header, sizeof(header));

  ok &= st_write(f, &rdram_register, sizeof(RDRAM_register));
  ok &= st_write(f, &MI_register, sizeof(mips_register));
  ok &= st_write(f, &pi_register, sizeof(PI_register));
  ok &= st_write(f, &sp_register, sizeof(SP_register));
  ok &= st_write(f, &rsp_register, sizeof(RSP_register));
  ok &= st_write(f, &si_register, sizeof(SI_register));
  ok &= st_write(f, &vi_register, sizeof(VI_register));
  ok &= st_write(f, &ri_register, sizeof(RI_register));
  ok &= st_write(f, &ai_register, sizeof(AI_register));
  ok &= st_write(f, &dpc_register, sizeof(DPC_register));
  ok &= st_write(f, &dps_register, sizeof(DPS_register));
  ok &= st_write(f, rdram, STATE_RDRAM_SIZE);
  ok &= st_write(f, SP_DMEM, 0x1000);
  ok &= st_write(f, SP_IMEM, 0x1000);
  ok &= st_write(f, PIF_RAM, 0x40);
	
  save_flashram_infos(buf);
  ok &= st_write(f, buf, 24);
#ifndef USE_TLB_CACHE
  ok &= st_write(f, tlb_LUT_r, STATE_TLB_PAGES*4);
  ok &= st_write(f, tlb_LUT_w, STATE_TLB_PAGES*4);
#else
  // Written as a count followed by (page, value) pairs
  TLBCache_dump_r((gzFile*)f);
  TLBCache_dump_w((gzFile*)f);
#endif

  ok &= st_write(f, &llbit, 4);
  ok &= st_write(f, reg, 32*8);
  for (i=0; i<32; i++) {
    // 8 bytes per register for compatibility with old versions
    ok &= st_write(f, reg_cop0+i, 4);
    ok &= st_write(f, &zero, 4);
  }
  ok &= st_write(f, &lo, 8);
  ok &= st_write(f, &hi, 8);
  ok &= st_write(f, reg_cop1_fgr_64, 32*8);
  ok &= st_write(f, &FCR0, 4);
  ok &= st_write(f, &FCR31, 4);
  ok &= st_write(f, tlb_e, 32*sizeof(tlb));
  ok &= st_write(f, &interp_addr, 4);    //Dynarec should be ok with just this

  ok &= st_write(f, &next_interupt, 4);
  ok &= st_write(f, &next_vi, 4);
  ok &= st_write(f, &vi_field, 4);
	
  len = save_eventqueue_infos(buf, sizeof(buf));
  ok &= st_write(f, buf, len);
	
  if(gzclose(f) != Z_OK) ok = 0;
  if(ok) {
    remove(filename);
    if(rename(tmpname, filename) != 0) remove(tmpname);
  }
  else remove(tmpname);
  free(filename);
  free(tmpname);

  if(stop) {
	  continueRemovalThread();
  }
  else {
    resumeAudio();
  }
}

static char st_scratch[4096];

// Read len bytes into dst when applying, otherwise only check they are present
static int st_read(gzFile f, void *dst, unsigned int len, int apply)
{
  if(apply) return gzread(f, dst, len) == (int)len;
  while(len) {
    unsigned int n = len > sizeof(st_scratch) ? sizeof(st_scratch) : len;
    if(gzread(f, st_scratch, n) != (int)n) return 0;
    len -= n;
  }
  return 1;
}

#ifdef USE_TLB_CACHE
static int st_read_tlb_cache(gzFile f, int apply, int legacy, void (*set)(unsigned int, unsigned int))
{
  unsigned int n, cntr, tlbpage, tlbvalue;
  if(legacy) {
    // Old builds dumped every page value
    for(cntr=0; cntr<STATE_TLB_PAGES; cntr++) {
      if(gzread(f, &tlbvalue, 4) != 4) return 0;
      if(apply && tlbvalue) set(cntr, tlbvalue);
    }
    return 1;
  }
  if(gzread(f, &n, 4) != 4 || n > STATE_TLB_PAGES) return 0;
  for(cntr=0; cntr<n; cntr++) {
    if(gzread(f, &tlbpage, 4) != 4) return 0;
    if(gzread(f, &tlbvalue, 4) != 4) return 0;
    if(tlbpage >= STATE_TLB_PAGES) return 0;
    if(apply) set(tlbpage, tlbvalue);
  }
  return 1;
}
#endif

// Walk the savestate. With apply == 0 nothing is modified: the file is only checked.
static int savestates_parse(gzFile f, int apply, int legacy)
{
  char buf[STATE_MAX_EVENTS*8+4];
  int len, i;

  if(!st_read(f, &rdram_register, sizeof(RDRAM_register), apply)) return 0;
  if(!st_read(f, &MI_register, sizeof(mips_register), apply)) return 0;
  if(!st_read(f, &pi_register, sizeof(PI_register), apply)) return 0;
  if(!st_read(f, &sp_register, sizeof(SP_register), apply)) return 0;
  if(!st_read(f, &rsp_register, sizeof(RSP_register), apply)) return 0;
  if(!st_read(f, &si_register, sizeof(SI_register), apply)) return 0;
  if(!st_read(f, &vi_register, sizeof(VI_register), apply)) return 0;
  if(!st_read(f, &ri_register, sizeof(RI_register), apply)) return 0;
  if(!st_read(f, &ai_register, sizeof(AI_register), apply)) return 0;
  if(!st_read(f, &dpc_register, sizeof(DPC_register), apply)) return 0;
  if(!st_read(f, &dps_register, sizeof(DPS_register), apply)) return 0;
  if(!st_read(f, rdram, STATE_RDRAM_SIZE, apply)) return 0;
  if(!st_read(f, SP_DMEM, 0x1000, apply)) return 0;
  if(!st_read(f, SP_IMEM, 0x1000, apply)) return 0;
  if(!st_read(f, PIF_RAM, 0x40, apply)) return 0;
  if(gzread(f, buf, 24) != 24) return 0;
  if(apply) load_flashram_infos(buf);
	
#ifndef USE_TLB_CACHE
  // Legacy states only stored the first quarter of each LUT
  if(apply && legacy) {
    memset(tlb_LUT_r, 0, STATE_TLB_PAGES*4);
    memset(tlb_LUT_w, 0, STATE_TLB_PAGES*4);
  }
  if(!st_read(f, tlb_LUT_r, legacy ? 0x100000 : STATE_TLB_PAGES*4, apply)) return 0;
  if(!st_read(f, tlb_LUT_w, legacy ? 0x100000 : STATE_TLB_PAGES*4, apply)) return 0;
#else
  if(apply) {
    TLBCache_deinit();
    TLBCache_init();
  }
  if(!st_read_tlb_cache(f, apply, legacy, TLBCache_set_r)) return 0;
  if(!st_read_tlb_cache(f, apply, legacy, TLBCache_set_w)) return 0;
#endif

  if(!st_read(f, &llbit, 4, apply)) return 0;
  if(!st_read(f, reg, 32*8, apply)) return 0;
  for (i=0; i<32; i++) 
  {
    if(!st_read(f, reg_cop0+i, 4, apply)) return 0;
    if(gzread(f, buf, 4) != 4) return 0; // for compatibility with old versions purpose
  }
  if(apply) {
    Index &= 0x8000001F;
    Wired &= 0x3F;
    set_fpr_pointers(Status);  // Status is reg_cop0[12]
  }
  if(!st_read(f, &lo, 8, apply)) return 0;
  if(!st_read(f, &hi, 8, apply)) return 0;
  if(!st_read(f, reg_cop1_fgr_64, 32*8, apply)) return 0;
  if(!st_read(f, &FCR0, 4, apply)) return 0;
  if(!st_read(f, &FCR31, 4, apply)) return 0;
  if(!st_read(f, tlb_e, 32*sizeof(tlb), apply)) return 0;
  if(apply) {
    for (i=0; i<0x100000; i++)
      invalid_code_set(i, 1);
  }
  if(!st_read(f, &interp_addr, 4, apply)) return 0;       //dynarec should be ok with just this
  if(!st_read(f, &next_interupt, 4, apply)) return 0;
  if(!st_read(f, &next_vi, 4, apply)) return 0;
  if(!st_read(f, &vi_field, 4, apply)) return 0;
	
  // Event queue: (type, count) pairs terminated by 0xFFFFFFFF
  len = 0;
  while(1)
  {
    if(len + 4 > (int)sizeof(buf)) return 0;
    if(gzread(f, buf+len, 4) != 4) return 0;
    if (*((unsigned long*)&buf[len]) == 0xFFFFFFFF) break;
    if(len + 8 + 4 > (int)sizeof(buf)) return 0;
    if(gzread(f, buf+len+4, 4) != 4) return 0;
    len += 8;
  }
  if(apply) load_eventqueue_infos(buf, len);
  return 1;
}

// Opens the savestate and positions it after the header. Returns NULL if it can't be used.
static gzFile savestates_open(const char *filename, int *legacy)
{
  savestate_header header;
  gzFile f = gzopen(filename, "rb");
  if(!f) return NULL;

  if(gzread(f, &header, sizeof(header)) != (int)sizeof(header)) {
    gzclose(f);
    return NULL;
  }
  if(header.magic != STATE_MAGIC) {
    // No header: an old savestate, starting with the RDRAM registers
    *legacy = 1;
    gzrewind(f);
    return f;
  }
  *legacy = 0;
  if(header.version != STATE_VERSION ||
     header.rdram_size != STATE_RDRAM_SIZE ||
     header.flags != STATE_FLAGS ||
     header.crc1 != ROM_HEADER.CRC1 ||
     header.crc2 != ROM_HEADER.CRC2) {
    gzclose(f);
    return NULL;
  }
  return f;
}

void savestates_load()
{
  gzFile f = NULL;
  char *filename;
  int legacy = 0, ok, was_stopped = stop;
		
  filename = malloc(1024);
  if(!filename) return;
  savestates_filename(filename, 1024, "");
	
  if(was_stopped) {
	  pauseRemovalThread();
  }
  else {
    pauseAudio();
  }

  // First pass: make sure the whole file is present and well formed
  f = savestates_open(filename, &legacy);
  ok = f && savestates_parse(f, 0, legacy);
  if(f) gzclose(f);

  // Second pass: only now overwrite the emulator state
  if(ok) {
    f = savestates_open(filename, &legacy);
    if(f) {
      if(!savestates_parse(f, 1, legacy)) stop = 1; // The media failed mid-load
      gzclose(f);
      last_addr = interp_addr;
    }
  }
  free(filename);

  if(was_stopped) {
	  continueRemovalThread();
  }
  else {
    resumeAudio();
  }
}
