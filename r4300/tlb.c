/**
 * Mupen64 - tlb.c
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

#include "r4300.h"
#include "macros.h"
#include "ops.h"
#include "recomph.h"
#include "interupt.h"
#include "Invalid_Code.h"
#include "../main/md5.h"
#include "../gc_memory/memory.h"
#include "../gc_memory/TLB-Cache.h"
#include "ARAM-blocks.h"

#include <zlib.h>

uLong ZEXPORT adler32(uLong adler, const Bytef *buf, uInt len);

void TLBR()
{
   int index;
   index = Index & 0x1F;
   PageMask = tlb_e[index].mask << 13;
   EntryHi = ((tlb_e[index].vpn2 << 13) | tlb_e[index].asid);
   EntryLo0 = (tlb_e[index].pfn_even << 6) | (tlb_e[index].c_even << 3)
     | (tlb_e[index].d_even << 2) | (tlb_e[index].v_even << 1)
       | tlb_e[index].g;
   EntryLo1 = (tlb_e[index].pfn_odd << 6) | (tlb_e[index].c_odd << 3)
     | (tlb_e[index].d_odd << 2) | (tlb_e[index].v_odd << 1)
       | tlb_e[index].g;
   tlb_check_asid();
   PC++;
}

// The cached interpreter's blocks for every page an entry maps: invalid
static void invalidate_entry_pages(int idx)
{
   unsigned long i;
   if (tlb_e[idx].v_even)
     for (i=tlb_e[idx].start_even; i<tlb_e[idx].end_even; i+=0x1000)
       invalid_code_set(i>>12, 1);
   if (tlb_e[idx].v_odd)
     for (i=tlb_e[idx].start_odd; i<tlb_e[idx].end_odd; i+=0x1000)
       invalid_code_set(i>>12, 1);
}

/* The pages an entry maps (before and after the write) may now hold other
   code: they are recompiled when next run. (These used to compare an
   adler32 of the page to skip that, which hashed RDRAM even for pages
   mapping the cartridge and wrote through a NULL block pointer.) */
void TLBWI()
{
   invalidate_entry_pages(Index & 0x1F);
   tlb_write_entry(Index & 0x1F);
   invalidate_entry_pages(Index & 0x1F);
   PC++;
}

void TLBWR()
{
   update_count();
   {
      unsigned int w = Wired & 0x1F;
      Random = (w + (Count / count_per_op) % (32 - w)) & 0x1F;
   }
   invalidate_entry_pages(Random);
   tlb_write_entry(Random);
   invalidate_entry_pages(Random);
   PC++;
}

void TLBP()
{
   int i;
   Index |= 0x80000000;
   for (i=0; i<32; i++)
     {
	if (((tlb_e[i].vpn2 & (~tlb_e[i].mask)) ==
	     (((EntryHi & 0xFFFFE000) >> 13) & (~tlb_e[i].mask))) &&
	    ((tlb_e[i].g) ||
	     (tlb_e[i].asid == (EntryHi & 0xFF))))
	  {
	     Index = i;
	     break;
	  }
     }
   PC++;
}

int jump_marker = 0;

void ERET()
{
   update_count();
   if (Status & 0x4)
     {
	printf ("erreur dans ERET\n");
	stop=1;
     }
   else
     {
	Status &= 0xFFFFFFFD;
	jump_to(EPC);
     }
   llbit = 0;
   check_interupt();
   last_addr = PC->addr;
   if (next_interupt <= Count) gen_interupt();
}
