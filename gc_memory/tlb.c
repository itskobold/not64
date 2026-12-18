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

#include "memory.h"
#include "../r4300/r4300.h"
#include "../r4300/exception.h"
#include "../r4300/macros.h"
#include "TLB-Cache.h"
#ifdef USE_EXPANSION
	#define MEMMASK 0x7FFFFF
	#define TOPOFMEM 0x800000
#else
	#define MEMMASK 0x3FFFFF
	#define TOPOFMEM 0x400000
#endif


#ifndef USE_TLB_CACHE
#include "MEM2.h"
unsigned long *const tlb_LUT_r = (unsigned long*)(TLBLUT_LO);
unsigned long *const tlb_LUT_w = (unsigned long*)(TLBLUT_LO+0x400000);
#endif

#ifndef USE_TLB_CACHE
void tlb_mem2_init()
{
	long i;
	for(i = 0; i<(0x400000/4); i++)
	{	
		tlb_LUT_r[i] = 0;
		tlb_LUT_w[i] = 0;
	}
}
#endif

extern unsigned long interp_addr;

#ifdef USE_TLB_CACHE
#define LUT_SET_R(page, val) TLBCache_set_r(page, val)
#define LUT_SET_W(page, val) TLBCache_set_w(page, val)
#else
#define LUT_SET_R(page, val) (tlb_LUT_r[page] = (val))
#define LUT_SET_W(page, val) (tlb_LUT_w[page] = (val))
#endif

#ifdef PPC_DYNAREC
void dyna_tlb_page_changed(unsigned int vpage);
#endif

// The address space of the current ASID (EntryHi.ASID) is what the LUTs hold
static int lut_asid = 0;

static int tlb_entry_visible(int idx)
{
   return tlb_e[idx].g || tlb_e[idx].asid == lut_asid;
}

// Tell the dynarec that the mapping of an entry's pages is about to change
static void tlb_notify_entry(int idx)
{
#ifdef PPC_DYNAREC
   unsigned long i;
   if (tlb_e[idx].v_even)
      for (i=tlb_e[idx].start_even; i<tlb_e[idx].end_even; i+=0x1000)
	 dyna_tlb_page_changed(i>>12);
   if (tlb_e[idx].v_odd)
      for (i=tlb_e[idx].start_odd; i<tlb_e[idx].end_odd; i+=0x1000)
	 dyna_tlb_page_changed(i>>12);
#endif
}

static void tlb_lut_clear(int idx)
{
   unsigned long i;
   if (tlb_e[idx].v_even)
     {
	for (i=tlb_e[idx].start_even; i<tlb_e[idx].end_even; i+=0x1000)
	  LUT_SET_R(i>>12, 0);
	if (tlb_e[idx].d_even)
	  for (i=tlb_e[idx].start_even; i<tlb_e[idx].end_even; i+=0x1000)
	    LUT_SET_W(i>>12, 0);
     }
   if (tlb_e[idx].v_odd)
     {
	for (i=tlb_e[idx].start_odd; i<tlb_e[idx].end_odd; i+=0x1000)
	  LUT_SET_R(i>>12, 0);
	if (tlb_e[idx].d_odd)
	  for (i=tlb_e[idx].start_odd; i<tlb_e[idx].end_odd; i+=0x1000)
	    LUT_SET_W(i>>12, 0);
     }
}

static void tlb_lut_fill_range(unsigned long start, unsigned long end,
                               unsigned long phys, int d)
{
   unsigned long i;
   if (!(start < end &&
         !(start >= 0x80000000 && end < 0xC0000000) &&
         phys < 0x20000000))
     return;
   for (i=start; i<end; i+=0x1000)
     LUT_SET_R(i>>12, 0x80000000 | (phys + (i - start + 0xFFF)));
   if (d)
     for (i=start; i<end; i+=0x1000)
       LUT_SET_W(i>>12, 0x80000000 | (phys + (i - start + 0xFFF)));
}

static void tlb_lut_fill(int idx)
{
   if (!tlb_entry_visible(idx)) return;
   if (tlb_e[idx].v_even)
     tlb_lut_fill_range(tlb_e[idx].start_even, tlb_e[idx].end_even,
                        tlb_e[idx].phys_even, tlb_e[idx].d_even);
   if (tlb_e[idx].v_odd)
     tlb_lut_fill_range(tlb_e[idx].start_odd, tlb_e[idx].end_odd,
                        tlb_e[idx].phys_odd, tlb_e[idx].d_odd);
}

// TLBWI/TLBWR: write entry idx from EntryHi, EntryLo0/1 and PageMask
void tlb_write_entry(int idx)
{
   tlb* e = &tlb_e[idx & 0x1F];
   idx &= 0x1F;

   // Code may run from the pages that are about to be unmapped
   tlb_notify_entry(idx);
   tlb_lut_clear(idx);

   e->g = (EntryLo0 & EntryLo1 & 1);
   e->pfn_even = (EntryLo0 & 0x3FFFFFC0) >> 6;
   e->pfn_odd = (EntryLo1 & 0x3FFFFFC0) >> 6;
   e->c_even = (EntryLo0 & 0x38) >> 3;
   e->c_odd = (EntryLo1 & 0x38) >> 3;
   e->d_even = (EntryLo0 & 0x4) >> 2;
   e->d_odd = (EntryLo1 & 0x4) >> 2;
   e->v_even = (EntryLo0 & 0x2) >> 1;
   e->v_odd = (EntryLo1 & 0x2) >> 1;
   e->asid = (EntryHi & 0xFF);
   e->vpn2 = (EntryHi & 0xFFFFE000) >> 13;
   e->mask = (PageMask & 0x1FFE000) >> 13;

   // For pages larger than 4 KB the low bits of VPN2 and of the PFNs
   //   under the mask are ignored
   e->start_even = (e->vpn2 & ~e->mask) << 13;
   e->end_even = e->start_even + (e->mask << 12) + 0xFFF;
   e->phys_even = (e->pfn_even & ~e->mask) << 12;

   e->start_odd = e->end_even + 1;
   e->end_odd = e->start_odd + (e->mask << 12) + 0xFFF;
   e->phys_odd = (e->pfn_odd & ~e->mask) << 12;

   // Writing an entry makes EntryHi's ASID the current one
   lut_asid = EntryHi & 0xFF;
   tlb_lut_fill(idx);
   // And any code compiled for the newly mapped pages may be stale
   tlb_notify_entry(idx);
}

// EntryHi may have changed: if its ASID did, the pages of the entries that
//   aren't global come and go
void tlb_check_asid(void)
{
   int i, nonglobal = 0;
   int asid = EntryHi & 0xFF;
   if (asid == lut_asid) return;
   for (i=0; i<32; i++)
     if (!tlb_e[i].g && (tlb_e[i].v_even || tlb_e[i].v_odd))
       nonglobal = 1;
   if (!nonglobal)
     {
	// Only global entries: the address space doesn't depend on the ASID
	lut_asid = asid;
	return;
     }
   for (i=0; i<32; i++)
     if (!tlb_e[i].g && tlb_entry_visible(i))
       {
	  tlb_notify_entry(i);
	  tlb_lut_clear(i);
       }
   lut_asid = asid;
   // Refill everything visible (global entries too, in case a cleared
   //   entry overlapped one of them)
   for (i=0; i<32; i++)
     if (tlb_entry_visible(i))
       {
	  tlb_lut_fill(i);
	  if (!tlb_e[i].g) tlb_notify_entry(i);
       }
}

// After the TLB was replaced wholesale (savestates): follow EntryHi's ASID
void tlb_reset_asid(void)
{
   lut_asid = EntryHi & 0xFF;
}
unsigned long virtual_to_physical_address(unsigned long addresse, int w)
{
   if (w == 1)
     {
#ifdef USE_TLB_CACHE
     	unsigned long paddr = TLBCache_get_w(addresse>>12);
     	if(paddr) return (paddr&0xFFFFF000)|(addresse&0xFFF);
#else
	if (tlb_LUT_w[addresse>>12])
	  return (tlb_LUT_w[addresse>>12]&0xFFFFF000)|(addresse&0xFFF);
#endif
     }
   else
     {
#ifdef USE_TLB_CACHE
	unsigned long paddr = TLBCache_get_r(addresse>>12);
	if(paddr) return (paddr&0xFFFFF000)|(addresse&0xFFF);
#else
	if (tlb_LUT_r[addresse>>12])
	  return (tlb_LUT_r[addresse>>12]&0xFFFFF000)|(addresse&0xFFF);
#endif
     }
   //printf("tlb exception !!! @ %x, %x, add:%x\n", addresse, w, interp_addr);
   //getchar();
   TLB_refill_exception(addresse,w);
   //return 0x80000000;
   return 0x00000000;
   /*int i;
   for (i=0; i<32; i++)
     {
	if ((tlb_e[i].vpn2 & ~(tlb_e[i].mask))
	    == ((addresse >> 13) & ~(tlb_e[i].mask)))
	  {
	     if (tlb_e[i].g || (tlb_e[i].asid == (EntryHi & 0xFF)))
	       {
		  if (addresse & tlb_e[i].check_parity_mask)
		    {
		       if (tlb_e[i].v_odd)
			 {
			    if (tlb_e[i].d_odd && w)
			      {
				 TLB_mod_exception();
				 return 0;
			      }
			    return ((addresse & ((tlb_e[i].mask << 12)|0xFFF))
				    | ((tlb_e[i].pfn_odd << 12) &
				       ~((tlb_e[i].mask << 12)|0xFFF)) 
				    | 0x80000000);
			 }
		       else
			 {
			    TLB_invalid_exception();
			    return 0;
			 }
		    }
		  else
		    {
		       if (tlb_e[i].v_even)
			 {
			    if (tlb_e[i].d_even && w)
			      {
				 TLB_mod_exception();
				 return 0;
			      }
			    return ((addresse & ((tlb_e[i].mask << 12)|0xFFF))
				    | ((tlb_e[i].pfn_even << 12) &
				       ~((tlb_e[i].mask << 12)|0xFFF))
				    | 0x80000000);
			 }
		       else
			 {
			    TLB_invalid_exception();
			    return 0;
			 }
		    }
	       }
	     else
	       {
		  printf("tlb refill inconnu\n");
		  TLB_refill_exception(addresse,w);
	       }
	  }
     }
   BadVAddr = addresse;
   TLB_refill_exception(addresse,w);
   //printf("TLB refill exception\n");
   return 0x80000000;*/
}

int probe_nop(unsigned long address)
{
   unsigned long *mem = fast_mem_access(address);
   return mem != NULL && *mem == 0;
}
