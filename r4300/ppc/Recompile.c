/**
 * Wii64 - Recompile.c
 * Copyright (C) 2007, 2008, 2009, 2010 Mike Slegeir
 * 
 * Recompiles a block of MIPS code to PPC
 *
 * Wii64 homepage: http://www.emulatemii.com
 * email address: tehpola@gmail.com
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

/* TODO: Try to conform more to the interface mupen64 uses.
         If we have the entire RAM and recompiled code in memory,
           we'll run out of room, we should implement a recompiled
           code cache (e.g. free blocks which haven't been used lately)
         If it's possible, only use the blocks physical addresses (saves space)
 */

#include <ogc/cache.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>
#include "../../gc_memory/memory.h"
#include "../Invalid_Code.h"
#include "../interupt.h"
#include "Recompile.h"
#include "../Recomp-Cache.h"
#include "Register-Cache.h"
#include "Wrappers.h"
#include "../ARAM-blocks.h"

#include "../../gui/DEBUG.h"

static MIPS_instr*    src;
static PowerPC_instr* dst;
static MIPS_instr*    src_last;
static MIPS_instr*    src_first;
static unsigned int   code_length;
static unsigned int   addr_first;
static unsigned int   addr_last;
static jump_node    jump_table[MAX_JUMPS];
static unsigned int current_jump;
static PowerPC_instr** code_addr;
static unsigned char isJmpDst[1024];

#define CODE_BUFFER_SIZE (1024*32)
#define COLD_BUFFER_SIZE (1024*16)
#define MAX_LABELS 4096
#define MAX_FIXUPS 8192
typedef struct { PowerPC_instr* at; int label; } LabelFixup;

/* Cold code (slow paths) is written to cold_buffer while the function is
   compiled, and placed after the function's code once it is done, out of the
   way of the hot code in the instruction cache. Branches between the two go
   through labels, resolved once the cold code has its place. If a
   conditional branch can't reach (bc reaches +/-32 KB), the function is
   compiled again with its cold code inline, each piece jumped over.
   On Wii, these compile-time scratch buffers live in MEM2 (RECOMPBUF_LO) so
   MEM1 stays free for executable JIT code and runtime allocations. */
#ifdef HW_RVL
typedef struct {
	PowerPC_instr  code_buffer[CODE_BUFFER_SIZE];
	PowerPC_instr  cold_buffer[COLD_BUFFER_SIZE];
	PowerPC_instr* labels[MAX_LABELS];
	LabelFixup     fixups[MAX_FIXUPS];
} RecompScratch;
_Static_assert(sizeof(RecompScratch) <= RECOMPBUF_SIZE, "RecompScratch exceeds RECOMPBUF_SIZE");
#define recomp_scratch ((RecompScratch*)RECOMPBUF_LO)
#define code_buffer    (recomp_scratch->code_buffer)
#define cold_buffer    (recomp_scratch->cold_buffer)
#define labels         (recomp_scratch->labels)
#define fixups         (recomp_scratch->fixups)
#else
static PowerPC_instr code_buffer[CODE_BUFFER_SIZE];
static PowerPC_instr cold_buffer[COLD_BUFFER_SIZE];
static PowerPC_instr* labels[MAX_LABELS];
static LabelFixup fixups[MAX_FIXUPS];
#endif
static PowerPC_instr* dst_limit;
static PowerPC_instr* hot_dst;   // The hot code's dst while in cold code
static PowerPC_instr* cold_dst;  // Where the next cold code goes
static PowerPC_instr* cold_skip; // Inline: the branch over the cold code
static int in_cold, cold_inline;
static int num_labels;
static int num_fixups;
static PowerPC_instr* code_addr_buffer[1024];
// Set when code_buffer or jump_table would overflow: the function is then
//   recompiled with fewer MIPS instructions
static int code_overflow;
// Instructions that ran out of host registers: they go through the interpreter
#define MAX_FORCED_INTERP 16
static unsigned int forced_interp_pc[MAX_FORCED_INTERP];
static int num_forced_interp;
static int regs_exhausted;
static unsigned int regs_exhausted_pc;
// Last resort when a function can't be compiled within the buffers:
//   every instruction goes through the interpreter
static int interpret_all;

unsigned int get_src_pc(void);

void regcache_exhausted(void){
	if(!regs_exhausted){
		regs_exhausted = 1;
		regs_exhausted_pc = get_src_pc();
	}
	code_overflow = 1;
}

int must_interpret(unsigned int pc){
	int i;
	if(interpret_all) return 1;
	for(i=0; i<num_forced_interp; ++i)
		if(forced_interp_pc[i] == pc) return 1;
	return 0;
}

PowerPC_func* current_func;
static struct func_list {
	PowerPC_func*     func;
	struct func_list* next;
} *freed_funcs = NULL;

static int pass0(PowerPC_block* ppc_block);
static void pass2(PowerPC_block* ppc_block);
//static void genRecompileBlock(PowerPC_block*);
static void genJumpPad(void);
void invalidate_block(PowerPC_block* ppc_block);

// Whether instr has a delay slot (pass0 treats the same instructions as jumps)
static int is_branch(MIPS_instr instr){
	int opcode = MIPS_GET_OPCODE(instr);
	int func   = MIPS_GET_FUNC(instr);
	return opcode == MIPS_OPCODE_J     || opcode == MIPS_OPCODE_JAL   ||
	       opcode == MIPS_OPCODE_BEQ   || opcode == MIPS_OPCODE_BNE   ||
	       opcode == MIPS_OPCODE_BLEZ  || opcode == MIPS_OPCODE_BGTZ  ||
	       opcode == MIPS_OPCODE_BEQL  || opcode == MIPS_OPCODE_BNEL  ||
	       opcode == MIPS_OPCODE_BLEZL || opcode == MIPS_OPCODE_BGTZL ||
	       opcode == MIPS_OPCODE_B     ||
	       (opcode == MIPS_OPCODE_R &&
	        (func == MIPS_FUNC_JR || func == MIPS_FUNC_JALR)) ||
	       (opcode == MIPS_OPCODE_COP1 && MIPS_GET_RS(instr) == MIPS_FRMT_BC);
}

MIPS_instr get_next_src(void) { return *(src++); }
MIPS_instr peek_next_src(void){ return *src;     }
int has_next_src(void){ return (src_last-src) > 0; }
// Hacks for delay slots
 // Undoes a get_next_src
 void unget_last_src(void){ --src; }
 // Used for finding how many instructions were generated
 PowerPC_instr* get_curr_dst(void){ return dst; }
 // Makes sure a branch to a NOP in the delay slot won't crash
 // This should be called ONLY after get_next_src returns a
 //   NOP in a delay slot
 void nop_ignored(void){ if(src<src_last) code_addr[src-1-src_first] = dst; }
 // Returns whether the current src instruction is branched to
 int is_j_dst(int i){ return isJmpDst[i + ((get_src_pc()&0xfff)>>2)]; }
// Returns the MIPS PC
unsigned int get_src_pc(void){ return addr_first + ((src-1-src_first)<<2); }
// The instruction rel instructions from the current one (0), if it is in the
//   function being compiled
int get_src_rel(int rel, MIPS_instr* mips){
	int i = (src-1-src_first) + rel;
	if(i < 0 || i >= src_last-src_first) return 0;
	*mips = src_first[i];
	return 1;
}
void set_next_dst(PowerPC_instr ppc){
	if(dst >= dst_limit){ code_overflow = 1; return; }
	*(dst++) = ppc; ++code_length;
}

int new_label(void){
	if(num_labels >= MAX_LABELS){
		code_overflow = 1;
		return MAX_LABELS-1;
	}
	labels[num_labels] = NULL;
	return num_labels++;
}

void set_label(int label){ labels[label] = dst; }

static void add_fixup(int label){
	if(num_fixups >= MAX_FIXUPS){ code_overflow = 1; return; }
	fixups[num_fixups].at = dst;
	fixups[num_fixups].label = label;
	++num_fixups;
}

void gen_bc_label(int bo, int bi, int label){
	PowerPC_instr ppc;
	add_fixup(label);
	GEN_BC(ppc, 0, 0, 0, bo, bi);
	set_next_dst(ppc);
}

void gen_b_label(int label){
	PowerPC_instr ppc;
	add_fixup(label);
	GEN_B(ppc, 0, 0, 0);
	set_next_dst(ppc);
}

void cold_begin(void){
	if(in_cold) return;
	in_cold = 1;
	if(cold_inline){
		// Jump over the cold code
		cold_skip = dst;
		set_next_dst(PPC_NOP);
		return;
	}
	hot_dst = dst;
	dst = cold_dst;
	dst_limit = cold_buffer + COLD_BUFFER_SIZE;
}

void cold_end(void){
	if(!in_cold) return;
	in_cold = 0;
	if(cold_inline){
		if(dst > cold_skip && !code_overflow){
			PowerPC_instr ppc;
			GEN_B(ppc, dst - cold_skip, 0, 0);
			*cold_skip = ppc;
		}
		return;
	}
	cold_dst = dst;
	dst = hot_dst;
	dst_limit = code_buffer + CODE_BUFFER_SIZE;
}

// Places the cold code after the hot code and resolves the labels.
//   Returns 0 if a branch can't reach its label.
static int place_cold_code(void){
	int i, cold_len = cold_dst - cold_buffer;
	PowerPC_instr* base = dst;
	if(cold_len){
		if(dst + cold_len > code_buffer + CODE_BUFFER_SIZE){
			code_overflow = 1;
			return 1;
		}
		memcpy(base, cold_buffer, cold_len * sizeof(PowerPC_instr));
		dst += cold_len;
		#define RELOCATE(p) if((p) >= cold_buffer && (p) < cold_buffer + COLD_BUFFER_SIZE) \
		                      (p) = base + ((p) - cold_buffer)
		for(i = 0; i < num_labels; ++i) RELOCATE(labels[i]);
		for(i = 0; i < num_fixups; ++i) RELOCATE(fixups[i].at);
		for(i = 0; i < current_jump; ++i) RELOCATE(jump_table[i].dst_instr);
		#undef RELOCATE
	}
	for(i = 0; i < num_fixups; ++i){
		PowerPC_instr* at = fixups[i].at;
		PowerPC_instr* to = labels[fixups[i].label];
		if(!to) abort(); // A label never placed: a compiler bug
		int disp = to - at;
		if(PPC_GET_OPCODE(*at) == PPC_OPCODE_BC){
			if(disp >= (1<<13) || disp < -(1<<13)) return 0;
			*at &= ~(PPC_BD_MASK << PPC_BD_SHIFT);
			PPC_SET_BD(*at, disp);
		} else {
			*at &= ~(PPC_LI_MASK << PPC_LI_SHIFT);
			PPC_SET_LI(*at, disp);
		}
	}
	return 1;
}
// Adjusts the code_addr for the current instruction to account for flushes
void reset_code_addr(void){ if(src<=src_last) code_addr[src-1-src_first] = dst; }

int add_jump(int old_jump, int is_j, int is_call){
	if(current_jump >= MAX_JUMPS){
		// Reuse the last slot: this compile will be discarded
		code_overflow = 1;
		current_jump = MAX_JUMPS-1;
	}
	int id = current_jump;
	jump_node* jump = &jump_table[current_jump++];
	jump->old_jump  = old_jump;
	jump->new_jump  = 0;     // This should be filled in when known
	jump->src_instr = src-1; // src points to the next
	jump->dst_instr = dst;   // set_next hasn't happened
	jump->type      = (is_j    ? JUMP_TYPE_J    : 0)
	                | (is_call ? JUMP_TYPE_CALL : 0);
	return id;
}

int add_jump_special(int is_j){
	if(current_jump >= MAX_JUMPS){
		// Reuse the last slot: this compile will be discarded
		code_overflow = 1;
		current_jump = MAX_JUMPS-1;
	}
	int id = current_jump;
	jump_node* jump = &jump_table[current_jump++];
	jump->new_jump  = 0;     // This should be filled in when known
	jump->dst_instr = dst;   // set_next hasn't happened
	jump->type      = JUMP_TYPE_SPEC | (is_j ? JUMP_TYPE_J : 0);
	return id;
}

void set_jump_special(int which, int new_jump){
	jump_node* jump = &jump_table[which];
	if(!(jump->type & JUMP_TYPE_SPEC)) return;
	jump->new_jump = new_jump;
}

// Collects the functions in the tree that overlap func (excluding func)
static int collect_overlaps(PowerPC_func_node* root, PowerPC_func* func,
                            PowerPC_func** out, int max){
	// A page holds at most 1024 functions: so does the walk's stack
	PowerPC_func_node* stack[1024];
	int sp = 0, n = 0;
	if(root) stack[sp++] = root;
	while(sp > 0){
		PowerPC_func_node* node = stack[--sp];
		PowerPC_func* f = node->function;
		if(f != func && f->start_addr < func->end_addr &&
		   f->end_addr > func->start_addr && n < max)
			out[n++] = f;
		if(node->left  && sp < 1024) stack[sp++] = node->left;
		if(node->right && sp < 1024) stack[sp++] = node->right;
	}
	return n;
}

// Converts a sequence of MIPS instructions to a PowerPC block
PowerPC_func* recompile_block(PowerPC_block* ppc_block, unsigned int addr){
	src_first = ppc_block->mips_code + ((addr&0xfff)>>2);
	addr_first = ppc_block->start_address + (addr&0xfff);
	code_addr = NULL; // Just to make sure this isn't used here

	int need_pad = pass0(ppc_block); // Sets src_last, addr_last

	code_length = 0;

	// Create a PowerPC_func for this function
	PowerPC_func* func = calloc(1, sizeof(PowerPC_func));
	if(!func) abort();
	func->start_addr = addr_first;
	func->end_addr = addr_last;
	// We'll need to insert this func into the block
	int needInsert = 1;

	// Check for and remove any overlapping functions. The overlapping
	//   functions are collected first: freeing one restructures the tree
	PowerPC_func* overlaps[1024];
	int num_overlaps, i_ov;
restart_overlap:
	num_overlaps = collect_overlaps(ppc_block->funcs, func, overlaps, 1024);
	for(i_ov = 0; i_ov < num_overlaps; ++i_ov){
		PowerPC_func* other = overlaps[i_ov];
		if(other->start_addr > func->start_addr &&
		   other->end_addr == func->end_addr){
			// other is a hole in func
			PowerPC_func_hole_node* hole = malloc(sizeof(PowerPC_func_hole_node));
			if(hole){
				hole->addr = other->start_addr;
				hole->next = func->holes;
				func->holes = hole;
				// Add all holes from the hole to the end of func->holes
				PowerPC_func_hole_node* fhn;
				for(fhn=func->holes; fhn->next; fhn=fhn->next);
				fhn->next = other->holes;
				// Make sure those holes aren't freed
				other->holes = NULL;
			}
			// Free the hole (this marks it freed for the dynarec)
			RecompCache_Free(other->start_addr);

		} else if(needInsert &&
		          func->start_addr > other->start_addr &&
		          func->end_addr == other->end_addr){
			// func is a hole in other
			PowerPC_func_hole_node* hole = malloc(sizeof(PowerPC_func_hole_node));
			if(hole){
				hole->addr = func->start_addr;
				hole->next = other->holes;
				other->holes = hole;
			}
			// Free this func since its just a hole now
			free(func);
			// Move all our pointers to the outer function
			func = other;
			addr_first = func->start_addr;
			src_first = ppc_block->mips_code + ((addr_first&0xfff)>>2);
			addr = addr_first;
			need_pad = pass0(ppc_block);
			RecompCache_Update(func);
			// Make sure we don't insert the old func again
			needInsert = 0;
			// Recheck the overlaps against the outer function
			goto restart_overlap;

		} else {
			// We have some other non-containment overlap
			RecompCache_Free(other->start_addr);
		}
	}
	if(needInsert) insert_func(&ppc_block->funcs, func);
	current_func = func;

	PowerPC_func_hole_node* hole;
	for(hole = func->holes; hole != NULL; hole = hole->next){
		isJmpDst[ (hole->addr&0xfff) >> 2 ] = 1;
	}

	int retries = 0;
	num_forced_interp = 0;
	interpret_all = 0;
	cold_inline = 0;
retry:
	regs_exhausted = 0;
	src = src_first;
	dst = code_buffer; // Use buffer to avoid guessing length
	dst_limit = code_buffer + CODE_BUFFER_SIZE;
	cold_dst = cold_buffer;
	in_cold = 0;
	num_labels = num_fixups = 0;
	code_length = 0;
	current_jump = 0;
	code_overflow = 0;
	code_addr = code_addr_buffer;
	memset(code_addr, 0, addr_last - addr_first);

	start_new_block();
	isJmpDst[src-ppc_block->mips_code] = 1;
	// If the final instruction is a branch delay slot and is branched to
	//   we will need a jump pad so that execution will continue after it
	need_pad |= isJmpDst[src_last-1-ppc_block->mips_code];

	while(has_next_src() && !code_overflow){
		unsigned int offset = src - ppc_block->mips_code;

		if(isJmpDst[offset]){
			src++; start_new_mapping(); src--;
		}

		//ppc_block->code_addr[offset] = dst;
		convert();
	}

	// Flush any remaining mapped registers
	flushRegisters(); //start_new_mapping();
	// In case we couldn't compile the whole function, use a pad
	if(need_pad)
		genJumpPad();

	cold_end(); // In case compiling stopped in cold code (an overflow)
	if(!code_overflow && !place_cold_code()){
		if(!cold_inline){
			// A branch can't reach the cold code: put it inline
			cold_inline = 1;
			goto retry;
		}
		code_overflow = 1; // Still too far: compile less
	}

	if(regs_exhausted && !interpret_all &&
	   num_forced_interp < MAX_FORCED_INTERP &&
	   !must_interpret(regs_exhausted_pc)){
		// An instruction needed more host registers than exist
		forced_interp_pc[num_forced_interp++] = regs_exhausted_pc;
		goto retry;
	} else if(code_overflow){
		int n = (src - src_first) / 2;
		if(!interpret_all && retries++ < 8){
			// Too much PowerPC code (or too many jumps) for the buffers:
			//   compile only the first half of what fit, and pad to the rest
		} else if(!interpret_all){
			// Still no good: interpret every instruction, which always fits
			interpret_all = 1;
			goto retry;
		} else if(src_last - src_first > 2){
			// Interpreting everything didn't fit either: take just one
			//   instruction (with its delay slot) at a time
			n = 1;
		} else {
			// Never execute truncated code
			abort();
		}
		if(n < 1) n = 1;
		// Never separate a branch from its delay slot
		if(n < src_last - src_first && is_branch(src_first[n-1])) ++n;
		if(n < src_last - src_first){
			src_last  = src_first + n;
			addr_last = addr_first + (n << 2);
			func->end_addr = addr_last;
		}
		need_pad = 1;
		goto retry;
	}

	// Allocate the func buffers and copy the code
	if(!func->code){
		// We aren't recompiling from a hole
#ifdef USE_RECOMP_CACHE
		RecompCache_Alloc(code_length * sizeof(PowerPC_instr), addr, func);
#else
		func->code = malloc(code_length * sizeof(PowerPC_instr));
#endif
	} else {
		// We're recompiling from a hole, and we need to adjust the buffer size
		RecompCache_Realloc(func, code_length * sizeof(PowerPC_instr));
	}
	memcpy(func->code, code_buffer, code_length * sizeof(PowerPC_instr));
	memcpy(func->code_addr, code_addr_buffer, addr_last - addr_first);

	// Readjusting pointers to the func buffers
	code_addr = func->code_addr;
	dst = func->code + (dst - code_buffer);
	int i;
	for(i=0; i<src-src_first; ++i)
		if(code_addr[i])
			code_addr[i] = func->code + (code_addr[i] - code_buffer);
	for(i=0; i<current_jump; ++i)
		jump_table[i].dst_instr = func->code +
		                          (jump_table[i].dst_instr - code_buffer);

	// Here we recompute jumps and branches
	pass2(ppc_block);

	// Since this is a fresh block of code,
	// Make sure it wil show up in the ICache
	DCStoreRange(func->code, code_length*sizeof(PowerPC_instr));
	ICInvalidateRange(func->code, code_length*sizeof(PowerPC_instr));

	return func;
}

// Free every func of the block (post-order, so freeing never restructures
//   the part of the tree still to be visited)
static PowerPC_func_node* free_tree(PowerPC_func_node* node){
	if(!node) return NULL;
	node->left = free_tree(node->left);
	node->right = free_tree(node->right);
	RecompCache_Free(node->function->start_addr);
	return NULL;
}

// Drop all the code of a TLB-mapped virtual page: it is recompiled (and
//   registered as an alias again) when it next runs
static void drop_virtual_page(unsigned int vpage){
	PowerPC_block* block = blocks_get(vpage);
	if(!block) return;
	block->funcs = free_tree(block->funcs);
	invalid_code_set(vpage, 1);
}

// Record that the TLB-mapped virtual page vpage holds code compiled from
//   the physical page of pblock
static void add_alias(PowerPC_block* pblock, unsigned int vpage){
	int i;
	for(i = 0; i < PPC_BLOCK_ALIASES; ++i)
		if(pblock->aliases[i] == vpage + 1) return;
	for(i = 0; i < PPC_BLOCK_ALIASES; ++i)
		if(!pblock->aliases[i]){
			pblock->aliases[i] = vpage + 1;
			return;
		}
	// No room: forget the oldest alias, dropping its code so that it can't
	//   run stale after this physical page changes
	unsigned int oldest = pblock->aliases[0] - 1;
	for(i = 1; i < PPC_BLOCK_ALIASES; ++i)
		pblock->aliases[i-1] = pblock->aliases[i];
	pblock->aliases[PPC_BLOCK_ALIASES-1] = vpage + 1;
	PowerPC_block* old = blocks_get(oldest);
	if(old && old->phys_page == pblock->start_address)
		drop_virtual_page(oldest);
}

void init_block(PowerPC_block* ppc_block){
	PowerPC_block* temp_block;

	// FIXME: Equivalent addresses should point to the same code/funcs?
	if(ppc_block->end_address < 0x80000000 || ppc_block->start_address >= 0xc0000000){
		unsigned long paddr;

		paddr = virtual_to_physical_address(ppc_block->start_address, 2);
		ppc_block->phys_page = paddr & ~0xFFF;
		invalid_code_set(paddr>>12, 0);
		temp_block = blocks_get(paddr>>12);
		if(!temp_block){
			temp_block = calloc(1, sizeof(PowerPC_block));
			if(!temp_block) abort();
			blocks_set(paddr>>12, temp_block);
			temp_block->start_address = paddr & ~0xFFF;
			temp_block->end_address   = (paddr & ~0xFFF) + 0x1000;
			init_block(temp_block);
		}
		// Stores and DMA to the physical page must reach this code too
		if(paddr >= 0x80000000 && paddr < 0x80800000)
			add_alias(temp_block, ppc_block->start_address >> 12);

		paddr += ppc_block->end_address - ppc_block->start_address - 4;
		invalid_code_set(paddr>>12, 0);
		temp_block = blocks_get(paddr>>12);
		if(!temp_block){
			temp_block = calloc(1, sizeof(PowerPC_block));
			if(!temp_block) abort();
			blocks_set(paddr>>12, temp_block);
			temp_block->start_address = paddr & ~0xFFF;
			temp_block->end_address   = (paddr & ~0xFFF) + 0x1000;
			init_block(temp_block);
		}
	} else {
		unsigned long paddr;

		paddr = ppc_block->start_address ^ 0x20000000;
		invalid_code_set(paddr>>12, 0);
		temp_block = blocks_get(paddr>>12);
		if(!temp_block){
			temp_block = calloc(1, sizeof(PowerPC_block));
			if(!temp_block) abort();
			blocks_set(paddr>>12, temp_block);
			temp_block->start_address = paddr & ~0xFFF;
			temp_block->end_address   = (paddr & ~0xFFF) + 0x1000;
			init_block(temp_block);
		}
	}

	invalid_code_set(ppc_block->start_address>>12, 0);
}

// Whether any alias of the physical KSEG0 page still holds compiled code
//   (KSEG0 itself, KSEG1, or a TLB-mapped virtual page). genCheckMemory only
//   checks invalid_code[KSEG0 page], so it must stay 0 while any alias has code.
static int phys_page_has_code(unsigned long paddr){
	unsigned long kseg0 = (paddr & ~0xFFF) & ~0x20000000;
	if(kseg0 < 0x80000000 || kseg0 >= 0xA0000000) return 0;
	PowerPC_block* pblock = blocks_get(kseg0 >> 12);
	if(pblock){
		if(pblock->funcs) return 1;
		for(int i = 0; i < PPC_BLOCK_ALIASES; ++i){
			unsigned int a = pblock->aliases[i];
			if(!a) continue;
			PowerPC_block* vb = blocks_get(a - 1);
			if(vb && vb->phys_page == kseg0 && vb->funcs) return 1;
		}
	}
	PowerPC_block* kseg1 = blocks_get((kseg0 ^ 0x20000000) >> 12);
	if(kseg1 && kseg1->funcs) return 1;
	return 0;
}

void deinit_block(PowerPC_block* ppc_block){
	PowerPC_block* temp_block;
	invalidate_block(ppc_block);

	invalid_code_set(ppc_block->start_address>>12, 1);

	// Update alias pages, keeping invalid_code[KSEG0 page] == 0 whenever
	//   another alias of the same physical page still holds live code
	if(ppc_block->end_address < 0x80000000 || ppc_block->start_address >= 0xc0000000){
		unsigned long paddr = virtual_to_physical_address(ppc_block->start_address, 2);
		unsigned long saved = ppc_block->phys_page;
		if(saved && !phys_page_has_code(saved)){
			temp_block = blocks_get(saved>>12);
			if(temp_block) invalid_code_set(saved>>12, 1);
		}
		if(paddr){
			temp_block = blocks_get(paddr>>12);
			if(temp_block && !phys_page_has_code(paddr))
				invalid_code_set(paddr>>12, 1);

			paddr += ppc_block->end_address - ppc_block->start_address - 4;
			temp_block = blocks_get(paddr>>12);
			if(temp_block && !phys_page_has_code(paddr))
				invalid_code_set(paddr>>12, 1);
		}
	} else {
		unsigned long paddr = ppc_block->start_address ^ 0x20000000;
		unsigned long kseg0 = ppc_block->start_address & ~0x20000000;
		temp_block = blocks_get(paddr>>12);
		if(temp_block && (paddr != kseg0 || !phys_page_has_code(kseg0)))
			invalid_code_set(paddr>>12, 1);
		if(phys_page_has_code(kseg0))
			invalid_code_set(kseg0>>12, 0);
	}
}

int is_j_out(int branch, int is_aa){
	if(is_aa)
		return ((branch << 2 | (addr_first & 0xF0000000)) <  addr_first ||
		        (branch << 2 | (addr_first & 0xF0000000)) >= addr_last);
	else {
		int dst_instr = (src-1 - src_first) + branch;
		return (dst_instr < 0 || dst_instr >= (addr_last-addr_first)>>2);
	}
}

// Pass 2 fills in all the new addresses
static void pass2(PowerPC_block* ppc_block){
	int i;
	PowerPC_instr* current;
	for(i=0; i<current_jump; ++i){
		current = jump_table[i].dst_instr;

		// Special jump, its been filled out
		if(jump_table[i].type & JUMP_TYPE_SPEC){
			if(!(jump_table[i].type & JUMP_TYPE_J)){
				// We're filling in a branch instruction
				*current &= ~(PPC_BD_MASK << PPC_BD_SHIFT);
				PPC_SET_BD(*current, jump_table[i].new_jump);
			} else {
				// We're filling in a jump instrucion
				*current &= ~(PPC_LI_MASK << PPC_LI_SHIFT);
				PPC_SET_LI(*current, jump_table[i].new_jump);
			}
			continue;
		}

		if(jump_table[i].type & JUMP_TYPE_CALL){ // Call to C function code
			// old_jump is the address of the function to call
			int jump_offset = ((int)jump_table[i].old_jump -
			                   (int)current)/4;
			// bl reaches only +/-32 MB: the code cache is kept in MEM1 for
			//   this (RecompCache_Init), so this can't happen
			if(jump_offset >= (1<<23) || jump_offset < -(1<<23)) abort();
			// We're filling in a jump instrucion
			*current &= ~(PPC_LI_MASK << PPC_LI_SHIFT);
			PPC_SET_LI(*current, jump_offset);

		} else if(!(jump_table[i].type & JUMP_TYPE_J)){ // Branch instruction
			int jump_offset = (unsigned int)jump_table[i].old_jump +
				         ((unsigned int)jump_table[i].src_instr - (unsigned int)src_first)/4;

			jump_table[i].new_jump = code_addr[jump_offset] - current;

#if 0
			// FIXME: Reenable this when blocks are small enough to BC within
			//          Make sure that branch is using BC/B as appropriate
			*current &= ~(PPC_BD_MASK << PPC_BD_SHIFT);
			PPC_SET_BD(*current, jump_table[i].new_jump);
#else
			*current &= ~(PPC_LI_MASK << PPC_LI_SHIFT);
			PPC_SET_LI(*current, jump_table[i].new_jump);
#endif

		} else { // Jump instruction
			// The destination is actually calculated from the delay slot
			unsigned int jump_addr = (jump_table[i].old_jump << 2) |
			                         (ppc_block->start_address & 0xF0000000);

			// We're jumping within this block, find out where
			int jump_offset = (jump_addr - addr_first) >> 2;
			jump_table[i].new_jump = code_addr[jump_offset] - current;

			*current &= ~(PPC_LI_MASK << PPC_LI_SHIFT);
			PPC_SET_LI(*current, jump_table[i].new_jump);

		}
	}
}

static int pass0(PowerPC_block* ppc_block){
	// Scan over the MIPS code for this function and detect any
	//   any local branches and mark their destinations (for flushing).
	//   Determine src_last and addr_last by the end of the block
	//   (if reached) or the end of the function (exclusive of the
	//   delay slot as it will be recompiled ahead of the J/JR and
	//   does not need to be recompiled after the J/JR as it belongs
	//   to the next function if its used in that way.
	// If the function continues into the next block, we'll need to use
	//   a jump pad at the end of the block.
	unsigned int pc = addr_first >> 2;
	// Set this to the end address of the block for is_j_out
	addr_last = ppc_block->end_address;
	// Zero out the jump destinations table
	memset(isJmpDst, 0, 1024);
	// Go through each instruction and map every branch instruction's destination
	for(src = src_first; (pc < addr_last >> 2); ++src, ++pc){
		int opcode = MIPS_GET_OPCODE(*src);
		int func = MIPS_GET_FUNC(*src);
		int index = pc - (ppc_block->start_address >> 2);
		if(opcode == MIPS_OPCODE_J || opcode == MIPS_OPCODE_JAL){
			unsigned int li = MIPS_GET_LI(*src);
			src+=2; ++pc;
			if(!is_j_out(li, 1)){
				assert( ((li&0x3FF) >= 0) && ((li&0x3FF) < 1024) );
				isJmpDst[ li & 0x3FF ] = 1;
			}
			--src;
			if(opcode == MIPS_OPCODE_JAL && index + 2 < 1024)
				isJmpDst[ index + 2 ] = 1;
			if(opcode == MIPS_OPCODE_J){ ++src, ++pc; break; }
		} else if(opcode == MIPS_OPCODE_BEQ   ||
		          opcode == MIPS_OPCODE_BNE   ||
		          opcode == MIPS_OPCODE_BLEZ  ||
		          opcode == MIPS_OPCODE_BGTZ  ||
		          opcode == MIPS_OPCODE_BEQL  ||
		          opcode == MIPS_OPCODE_BNEL  ||
		          opcode == MIPS_OPCODE_BLEZL ||
		          opcode == MIPS_OPCODE_BGTZL ||
		          opcode == MIPS_OPCODE_B     ||
		          (opcode == MIPS_OPCODE_COP1 &&
		           MIPS_GET_RS(*src) == MIPS_FRMT_BC)){
			short bd = MIPS_GET_SIMMED(*src);
			src+=2; ++pc;
			if(!is_j_out(bd, 0)){
				assert( index + 1 + bd >= 0 && index + 1 + bd < 1024 );
				isJmpDst[ index + 1 + bd ] = 1;
			}
			--src;
			if(index + 2 < 1024)
				isJmpDst[ index + 2 ] = 1;
		} else if(opcode == MIPS_OPCODE_R &&
		          (func == MIPS_FUNC_JR   ||
		           func == MIPS_FUNC_JALR)){
			++src, ++pc;
			if(func == MIPS_FUNC_JALR && index + 2 < 1024)
				isJmpDst[ index + 2 ] = 1;
			if(func == MIPS_FUNC_JR){ ++src, ++pc; break; }
		} else if(opcode == MIPS_OPCODE_COP0 &&
		          func == MIPS_FUNC_ERET){
			++src, ++pc;
			break;
		}
	}
	if(pc < addr_last >> 2){
		src_last = src;
		addr_last = pc << 2;
		return 0;
	} else {
		src_last = ppc_block->mips_code + 1024;
		addr_last = ppc_block->end_address;
		return 1;
	}
}

extern int stop;
inline unsigned long update_invalid_addr(unsigned long addr);
void jump_to(unsigned int address){
	stop = 1;
}
extern unsigned long jump_to_address;
void dyna_jump(){ jump_to(jump_to_address); }
void dyna_stop(){ }
void jump_to_func(){ jump_to(jump_to_address); }

static void genJumpPad(void){
	PowerPC_instr ppc = NEW_PPC_INSTR();

	// noCheckInterrupt = 1
	GEN_LI(ppc, R0, 1);
	set_next_dst(ppc);
	GEN_STW(ppc, R0, SDAREL(noCheckInterrupt), R13);
	set_next_dst(ppc);

	// Set the next address to the first address in the next block if
	//   we've really reached the end of the block, not jumped to the pad
	GEN_LIS(ppc, R3, (get_src_pc()+4)>>16);
	set_next_dst(ppc);
	GEN_ORI(ppc, R3, R3, get_src_pc()+4);
	set_next_dst(ppc);

	// return destination
	GEN_BLR(ppc, 0);
	set_next_dst(ppc);
}

void invalidate_block(PowerPC_block* ppc_block){
	// Free the code for all the functions in this block
	ppc_block->funcs = free_tree(ppc_block->funcs);
	// Now that we've handled the invalidation, reinit ourselves
	init_block(ppc_block);
}

void free_funcs_in_range(PowerPC_block* block, unsigned int start, unsigned int end){
	PowerPC_func* overlaps[1024];
	PowerPC_func range;
	int i, n;
	if(!block || !block->funcs) return;
	range.start_addr = start;
	range.end_addr = end;
	// Collect first: freeing restructures the tree
	n = collect_overlaps(block->funcs, &range, overlaps, 1024);
	for(i = 0; i < n; ++i)
		RecompCache_Free(overlaps[i]->start_addr);
}

static void unlink_tree(PowerPC_func_node* node){
	if(!node) return;
	unlink_tree(node->left);
	unlink_tree(node->right);
	RecompCache_UnlinkIncoming(node->function);
}

void dyna_tlb_page_changed(unsigned int vpage){
	if(vpage >= (0x80000000>>12) && vpage < (0xC0000000>>12)) return;
	// Jumps through JR/JALR to this page must go through dynarec() too
	jump_cache_clear_page(vpage);
	PowerPC_block* block = blocks_get(vpage);
	if(!block) return;
	// Every way into this page's code now goes through dynarec(), which
	//   recompiles it if the page now maps other physical memory
	unlink_tree(block->funcs);
}

void invalidate_phys_aliases(unsigned int start, unsigned int end){
	unsigned int page;
	unsigned int len;
	if(end <= start) return;
	len   = end - start;
	start = (start & 0x1FFFFFFF) | 0x80000000;
	end   = start + len;
	for(page = start & ~0xFFF; page < end; page += 0x1000){
		PowerPC_block* pblock;
		int i;
		if(invalid_code_get(page>>12)) continue; // No code here
		pblock = blocks_get(page>>12);
		if(!pblock) continue;
		unsigned int rlo = start > page ? start : page;
		unsigned int rhi = end < page + 0x1000 ? end : page + 0x1000;
		for(i = 0; i < PPC_BLOCK_ALIASES; ++i){
			PowerPC_block* vblock;
			unsigned int vbase;
			if(!pblock->aliases[i]) continue;
			vbase = (pblock->aliases[i] - 1) << 12;
			vblock = blocks_get(vbase >> 12);
			// Only if that virtual page still holds code from this page
			if(!vblock || vblock->phys_page != page) continue;
			free_funcs_in_range(vblock, vbase + (rlo - page), vbase + (rhi - page));
		}
	}
}

JumpCacheEntry* jump_cache = NULL;

void jump_cache_init(void){
	if(!jump_cache){
		// In MEM1, aligned so that an entry never straddles a cache line
		jump_cache = memalign(32, JUMP_CACHE_SIZE * sizeof(JumpCacheEntry));
		if(!jump_cache) abort();
	}
	jump_cache_flush();
}

void jump_cache_flush(void){
	if(!jump_cache) return;
	// mips_pc 1 is never a jump target (it isn't word aligned)
	int i;
	for(i = 0; i < JUMP_CACHE_SIZE; ++i){
		jump_cache[i].mips_pc = 1;
		jump_cache[i].code = NULL;
		jump_cache[i].func = NULL;
	}
}

void jump_cache_clear_func(PowerPC_func* func){
	unsigned int pc;
	if(!jump_cache) return;
	for(pc = func->start_addr; pc < func->end_addr; pc += 4){
		JumpCacheEntry* e = &jump_cache[JUMP_CACHE_INDEX(pc)];
		if(e->func == func){
			e->mips_pc = 1;
			e->func = NULL;
		}
	}
}

void jump_cache_clear_page(unsigned int page){
	unsigned int pc;
	if(!jump_cache) return;
	for(pc = page << 12; pc < (page << 12) + 0x1000; pc += 4){
		JumpCacheEntry* e = &jump_cache[JUMP_CACHE_INDEX(pc)];
		if(e->mips_pc == pc){
			e->mips_pc = 1;
			e->func = NULL;
		}
	}
}

// Records a function freed outside of recompile_block (e.g. cache eviction)
void mark_func_freed(PowerPC_func* func){
	struct func_list* freed = malloc(sizeof(struct func_list));
	if(!freed) return;
	freed->func = func, freed->next = freed_funcs;
	freed_funcs = freed;
}

int func_was_freed(PowerPC_func* func){
	struct func_list* node;
	for(node = freed_funcs; node != NULL; node = node->next)
		if(node->func == func) return 1;
	return 0;
}

void clear_freed_funcs(void){
	struct func_list* node, * next;
	for(node = freed_funcs; node != NULL; node = next){
		next = node->next;
		free(node);
	}
	freed_funcs = NULL;
}
