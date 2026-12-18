/**
 * Mupen64 - dma.c
 * Copyright (C) 2002 Hacktarux
 *
 * Mupen64 homepage: http://mupen64.emulation64.com
 * email address: hacktarux@yahoo.fr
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

#ifdef USE_GUI
#include "../gui/GUI.h"
//#define PRINT GUI_print
#else
//#define PRINT printf
#endif

#include <stdio.h>
#include <gcbool.h>	// BOOL, TRUE, FALSE
#include <malloc.h>
#include "dma.h"
#include "memory.h"
#include "../main/rom.h"
#include "../main/ROM-Cache.h"
#include "../main/guifuncs.h"
#include "../r4300/r4300.h"
#include "../r4300/interupt.h"
#include "../r4300/macros.h"
#include "../r4300/ARAM-blocks.h"
#include "../r4300/Invalid_Code.h"
#include "../r4300/ops.h"
#include "../fileBrowser/fileBrowser.h"
#include "pif.h"
#include "flashram.h"
#include "Saves.h"

#ifdef USE_EXPANSION
	#define MEMMASK 0x7FFFFF
#else
	#define MEMMASK 0x3FFFFF
#endif

#ifdef HW_RVL
#include "MEM2.h"

#ifdef PPC_DYNAREC
// Frees the recompiled code over a physical range, a page at a time, under
//   KSEG0, KSEG1 and TLB-mapped aliases (r4300/ppc/Wrappers.c)
extern void invalidate_phys_range(unsigned int paddr, unsigned int size);
#endif
static unsigned char *const sram = (unsigned char*)(SRAM_LO);
#else //GC
static unsigned char sram[0x8000] __attribute__((aligned(32)));
#endif

BOOL sramWritten = FALSE;

int loadSram(fileBrowser_file* savepath){
	int i, result = 0;
	fileBrowser_file saveFile;
	memcpy(&saveFile, savepath, sizeof(fileBrowser_file));
	memset(&saveFile.name[0],0,FILE_BROWSER_MAX_PATH_LEN);
	snprintf((char*)saveFile.name,sizeof(saveFile.name),"%s/%s%s.sra",savepath->name,ROM_SETTINGS.goodname,saveregionstr());

	if(saveFile_readFile(&saveFile, &i, 4) == 4){ //file exists
		saveFile.offset = 0;
		if(saveFile_readFile(&saveFile, sram, 0x8000)!=0x8000) {  //error reading file
  		for (i=0; i<0x8000; i++) sram[i] = 0;
  		sramWritten = FALSE;
  		return -1;
		}
  	result = 1;
  	sramWritten = 1;
		return result;  //file read ok
	} else for (i=0; i<0x8000; i++) sram[i] = 0;  //file doesn't exist

	sramWritten = FALSE;

	return result;    //no file

}

int saveSram(fileBrowser_file* savepath){
  if(!sramWritten) return 0;
	fileBrowser_file saveFile;
	memcpy(&saveFile, savepath, sizeof(fileBrowser_file));
	memset(&saveFile.name[0],0,FILE_BROWSER_MAX_PATH_LEN);
	snprintf((char*)saveFile.name,sizeof(saveFile.name),"%s/%s%s.sra",savepath->name,ROM_SETTINGS.goodname,saveregionstr());

	if(saveFile_writeFile(&saveFile, sram, 0x8000)!=0x8000)
	  return -1;

	return 1;
}

// SRAM is 32 KB: clamp the transfer to it, and keep the RDRAM side inside rdram[]
static void dma_sram(int to_sram, unsigned long len)
{
   unsigned long off  = (pi_register.pi_cart_addr_reg-0x08000000)&0xFFFE;
   unsigned long dram = pi_register.pi_dram_addr_reg & MEMMASK;
   unsigned long i;

   if (off >= 0x8000) return;
   if (len > 0x8000 - off) len = 0x8000 - off;
   if (len > (MEMMASK+1) - dram) len = (MEMMASK+1) - dram;

   for (i=0; i<len; i++)
     {
	if (to_sram)
	  sram[(off+i)^S8] = ((unsigned char*)rdram)[(dram+i)^S8];
	else
	  ((unsigned char*)rdram)[(dram+i)^S8] = sram[(off+i)^S8];
     }
}

void dma_pi_read()
{
   unsigned long longueur;
   int i;

   if (pi_register.pi_cart_addr_reg < 0x10000000)
     {
	if (pi_register.pi_cart_addr_reg >= 0x08000000 &&
	    pi_register.pi_cart_addr_reg < 0x08010000)
	  {
	     if (use_flashram != 1)
	       {

		  sramWritten = TRUE;

		  dma_sram(1, (pi_register.pi_rd_len_reg & 0xFFFFFE)+2);

		  use_flashram = -1;
	       }
	     else
	       dma_write_flashram();
	  }
//	else
//	  printf("unknown dma read\n");

	pi_register.read_pi_status_reg |= 1;
	update_count();
	add_interupt_event(PI_INT, 0x1000/*pi_register.pi_rd_len_reg*/);

	return;
     }

   if (pi_register.pi_cart_addr_reg >= 0x1fc00000) // for paper mario
     {
	pi_register.read_pi_status_reg |= 1;
	update_count();
	add_interupt_event(PI_INT, 0x1000);
	return;
     }

   longueur = (pi_register.pi_rd_len_reg & 0xFFFFFE)+2;
   i = (pi_register.pi_cart_addr_reg-0x10000000)&0xFFFFFFE;
   longueur = (i + longueur) > rom_length ?
     (rom_length - i) : longueur;
   longueur = (pi_register.pi_dram_addr_reg + longueur) > MEMMASK ?
     (MEMMASK - pi_register.pi_dram_addr_reg) : longueur;

   if(i>rom_length || pi_register.pi_dram_addr_reg > MEMMASK)
     {
	pi_register.read_pi_status_reg |= 3;
	update_count();
	add_interupt_event(PI_INT, longueur/8);
	return;
     }

   ROMCache_write(rdramb + pi_register.pi_dram_addr_reg, i, longueur);

   if(!interpcore)
     {
#ifdef PPC_DYNAREC
	// Code run from the cartridge
	invalidate_phys_range(pi_register.pi_cart_addr_reg, longueur);
#else
	for (i=0; i<longueur; i++)
	  {
	     unsigned long rom_address1 = pi_register.pi_cart_addr_reg+i+0x80000000;
	     unsigned long rom_address2 = pi_register.pi_cart_addr_reg+i+0xa0000000;

	     invalidate_func(rom_address1);
	     invalidate_func(rom_address2);
	  }
#endif
     }

   pi_register.read_pi_status_reg |= 3;
   update_count();
   add_interupt_event(PI_INT, longueur/8);
   return;
}

void dma_pi_write()
{
   unsigned long longueur;
   int i;

   if (pi_register.pi_cart_addr_reg < 0x10000000)
     {
	if (pi_register.pi_cart_addr_reg >= 0x08000000 &&
	    pi_register.pi_cart_addr_reg < 0x08010000)
	  {
	     if (use_flashram != 1)
	       {

		  dma_sram(0, (pi_register.pi_wr_len_reg & 0xFFFFFE)+2);
		  use_flashram = -1;
	       }
	     else
	       dma_read_flashram();
	  }
	else if (pi_register.pi_cart_addr_reg >= 0x06000000 &&
		 pi_register.pi_cart_addr_reg < 0x08000000)
	  {
	  }
//	else
//	  printf("unknown dma write:%x\n", (int)pi_register.pi_cart_addr_reg);

	pi_register.read_pi_status_reg |= 1;
	update_count();
	add_interupt_event(PI_INT, /*pi_register.pi_wr_len_reg*/0x1000);

	return;
     }

   if (pi_register.pi_cart_addr_reg >= 0x1fc00000) // for paper mario
     {
	pi_register.read_pi_status_reg |= 1;
	update_count();
	add_interupt_event(PI_INT, 0x1000);
	return;
     }

   longueur = (pi_register.pi_wr_len_reg & 0xFFFFFE)+2;
   i = (pi_register.pi_cart_addr_reg-0x10000000)&0xFFFFFFE;
   longueur = (i + longueur) > rom_length ?
     (rom_length - i) : longueur;
   longueur = (pi_register.pi_dram_addr_reg + longueur) > MEMMASK ?
     (MEMMASK - pi_register.pi_dram_addr_reg) : longueur;

   if(i>rom_length || pi_register.pi_dram_addr_reg > MEMMASK)
     {
	pi_register.read_pi_status_reg |= 3;
	update_count();
	add_interupt_event(PI_INT, longueur/8);
	return;
     }

   ROMCache_read(rdramb + pi_register.pi_dram_addr_reg, i, longueur);

   if(!interpcore)
     {
#ifdef PPC_DYNAREC
	// The DMA overwrote RDRAM: a page at a time rather than two lookups a
	//   byte, and code mapped through the TLB too
	invalidate_phys_range(pi_register.pi_dram_addr_reg, longueur);
#else
	for (i=0; i<longueur; i++)
	  {
	     unsigned long rdram_address1 = pi_register.pi_dram_addr_reg+i+0x80000000;
	     unsigned long rdram_address2 = pi_register.pi_dram_addr_reg+i+0xa0000000;

	     invalidate_func(rdram_address1);
	     invalidate_func(rdram_address2);
	  }
#endif
     }

   // Set the RDRAM memory size when copying main ROM code
   // (This is just a convenient way to run this code once at the beginning)
   if (pi_register.pi_cart_addr_reg == 0x10001000)
     {
	switch(CIC_Chip)
	  {
	   case 1:
	   case 2:
	   case 3:
	   case 6:
	   case 7:
#ifdef USE_EXPANSION
	     rdram[0x318/4] = 0x800000;
#else
	     rdram[0x318/4] = 0x400000;
#endif
	     break;
	   case 5:
#ifdef USE_EXPANSION
	     rdram[0x3F0/4] = 0x800000;
#else
	     rdram[0x3F0/4] = 0x400000;
#endif
	     break;
	  }
	  /* DK64 Fix */
	/*if(strncmp(ROM_HEADER->nom, "DONKEY KONG 64", 14) == 0)
		rdram[0x2FE1C0/4] = 0xAD170014;*/
     }

   pi_register.read_pi_status_reg |= 3;
   update_count();
   add_interupt_event(PI_INT, longueur/8);
   return;
}

// SP DMA: the SP side wraps inside the selected 4 KB bank (DMEM or IMEM)
// and the RDRAM side wraps at the end of RDRAM, as on the real hardware.
static void dma_sp(int to_sp, unsigned int l)
{
   unsigned int i;

   unsigned int length = ((l & 0xfff) | 7) + 1;
   unsigned int count = ((l >> 12) & 0xff) + 1;
   unsigned int skip = ((l >> 20) & 0xfff);

   unsigned int bank = sp_register.sp_mem_addr_reg & 0x1000;
   unsigned int mem  = sp_register.sp_mem_addr_reg & 0xff8;
   unsigned int dram = sp_register.sp_dram_addr_reg & MEMMASK & ~7;

   for(i=0; i<count; i++) {
     unsigned int rem = length;
     while(rem) {
       unsigned int n = rem;
       unsigned char *spmem = SP_DMEMb + bank + mem;
       unsigned char *dmem  = rdramb + dram;
       if(n > 0x1000 - mem) n = 0x1000 - mem;
       if(n > (MEMMASK+1) - dram) n = (MEMMASK+1) - dram;
       if(to_sp) memcpy(spmem, dmem, n);
       else      memcpy(dmem, spmem, n);
       rem -= n;
       mem  = (mem + n) & 0xfff;
       dram = (dram + n) & MEMMASK;
     }
     dram = (dram + skip) & MEMMASK;
   }
}

void dma_sp_write()
{
   dma_sp(1, sp_register.sp_rd_len_reg);
}

void dma_sp_read()
{
   dma_sp(0, sp_register.sp_wr_len_reg);
}

void dma_si_write()
{
   int i;
   if (si_register.si_pif_addr_wr64b != 0x1FC007C0)
     {
//	printf("unknown SI use\n");
	stop=1;
     }
   for (i=0; i<(64/4); i++)
     PIF_RAM[i] = sl(rdram[((si_register.si_dram_addr + i*4) & MEMMASK)/4]);
   update_pif_write();
   update_count();
   add_interupt_event(SI_INT, /*0x100*/0x900);
}

void dma_si_read()
{
   int i;
   if (si_register.si_pif_addr_rd64b != 0x1FC007C0)
     {
//	printf("unknown SI use\n");
	stop=1;
     }
   update_pif_read();
   for (i=0; i<(64/4); i++)
     rdram[((si_register.si_dram_addr + i*4) & MEMMASK)/4] = sl(PIF_RAM[i]);
   update_count();
   add_interupt_event(SI_INT, /*0x100*/0x900);
}
