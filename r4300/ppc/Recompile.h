/**
 * Wii64 - Recompile.h
 * Copyright (C) 2007, 2008, 2009, 2010 Mike Slegeir
 * 
 * Functions and data structures for recompiling blocks of code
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

#ifndef RECOMPILE_H
#define RECOMPILE_H

#include "MIPS-to-PPC.h"

typedef unsigned int uint;

typedef struct hole_node {
	unsigned short addr;
	struct hole_node* next;
} PowerPC_func_hole_node;

struct func;

typedef struct func_node {
	struct func* function;
	struct func_node* left;
	struct func_node* right;
} PowerPC_func_node;

typedef struct link_node {
	PowerPC_instr*    branch;
	struct func*      func;
	struct link_node* next;
} PowerPC_func_link_node;

typedef struct func {
	unsigned int start_addr;
	unsigned int end_addr;
	PowerPC_instr* code;
	unsigned int   lru;
	PowerPC_func_hole_node* holes;
	PowerPC_func_link_node* links_in;
	PowerPC_func_node*      links_out;
	PowerPC_instr** code_addr;
	// Set (nonzero) by the recompiled code whenever it jumps out of this
	//   func: its second chance when the code cache evicts by LRU
	unsigned int   referenced;
	// Its node in the code cache's heap (Recomp-Cache-Heap.c)
	void*          cache_node;
} PowerPC_func;

// A jump out of a func that can be linked (genJumpTo) ends with a blrl that
//   is patched into a branch to the destination, and begins with two nops,
//   this far before the blrl, patched to load the destination func into r30
#define JUMPTO_LINK_BACK 7

PowerPC_func* find_func(PowerPC_func_node** root, unsigned int addr);
void insert_func(PowerPC_func_node** root, PowerPC_func* func);
void remove_func(PowerPC_func_node** root, PowerPC_func* func);

typedef struct {
	MIPS_instr*     mips_code;     // The code to recompile
	uint            start_address; // The address this code begins for the 64
	uint            end_address;
	//PowerPC_instr** code_addr;     // table of block offsets to code pointer,
	                               //   its length is end_addr - start_addr
	PowerPC_func_node* funcs;      // BST of functions in this block
	unsigned long   adler32;       // Used for TLB
	// For a TLB-mapped block: the physical (KSEG0) page its code came from
	uint            phys_page;
	// For an RDRAM (KSEG0) block: TLB-mapped virtual pages (+1, 0 for none)
	//   whose code was compiled from this physical page
#define PPC_BLOCK_ALIASES 4
	uint            aliases[PPC_BLOCK_ALIASES];
} PowerPC_block;

#define MAX_JUMPS        4096
#define JUMP_TYPE_J      1   // uses a long immed & abs addr
#define JUMP_TYPE_CALL   2   // the jump is to a C function
#define JUMP_TYPE_SPEC   4   // special jump, destination precomputed
typedef struct {
	MIPS_instr*    src_instr;
	PowerPC_instr* dst_instr;
	int            old_jump;
	int            new_jump;
	uint           type;
} jump_node;

MIPS_instr get_next_src(void);
MIPS_instr peek_next_src(void);
int        has_next_src(void);
void       set_next_dst(PowerPC_instr);
int        add_jump(int old_jump, int is_j, int is_out);
int        is_j_out(int branch, int is_aa);
// Use these for jumps that won't be known until later in compile time
int        add_jump_special(int is_j);
void       set_jump_special(int which, int new_jump);

// Register-cache exhaustion: the instruction being compiled is retried
//   through the interpreter
void regcache_exhausted(void);
int  must_interpret(unsigned int pc);

void mark_func_freed(PowerPC_func*);
int  func_was_freed(PowerPC_func*);
void clear_freed_funcs(void);

/* These functions are used to initialize, recompile, and deinit a block
   init assumes that all pointers in the block fed it it are NULL or allocated
   memory. Deinit frees a block with the same preconditions.
 */
PowerPC_func* recompile_block(PowerPC_block* ppc_block, unsigned int addr);
void init_block  (PowerPC_block* ppc_block);
void deinit_block(PowerPC_block* ppc_block);
void invalidate_block(PowerPC_block* ppc_block);

// Whether addr is translated through the TLB (outside KSEG0/KSEG1)
#define IS_TLB_ADDR(addr) ((addr) < 0x80000000 || (addr) >= 0xC0000000)

// Free all the recompiled code in the block of the given page that overlaps
//   [start, end): safe while recompiled code is running
void free_funcs_in_range(PowerPC_block* block, unsigned int start, unsigned int end);
// The TLB mapping of a virtual page is about to change: remove every direct
//   link into its code so that it is entered through the dynarec
void dyna_tlb_page_changed(unsigned int vpage);
// Code in the physical (KSEG0) page range [start, end) changed: free any
//   code compiled from it through a TLB-mapped alias
void invalidate_phys_aliases(unsigned int start, unsigned int end);

/* The indirect jump cache: JR and JALR look their target up here in the
   recompiled code, and jump straight to its code on a hit. dynarec() fills it.
   An entry is cleared when its func is freed or moved, or when the TLB mapping
   of its page changes. */
typedef struct {
	unsigned int   mips_pc;
	PowerPC_instr* code;
	PowerPC_func*  func;
	unsigned int   pad;
} JumpCacheEntry;
#define JUMP_CACHE_SIZE 4096 // A power of 2
#define JUMP_CACHE_INDEX(pc) (((pc) >> 2) & (JUMP_CACHE_SIZE-1))
extern JumpCacheEntry* jump_cache;
void jump_cache_init(void);
void jump_cache_flush(void);
void jump_cache_clear_func(PowerPC_func* func);
void jump_cache_clear_page(unsigned int page);
static inline void jump_cache_fill(unsigned int pc, PowerPC_func* func, PowerPC_instr* code){
	JumpCacheEntry* e = &jump_cache[JUMP_CACHE_INDEX(pc)];
	e->mips_pc = pc;
	e->code = code;
	e->func = func;
}

#ifdef HW_RVL
#include "../../gc_memory/MEM2.h"
extern PowerPC_block **const blocks;
#else
#ifndef ARAM_BLOCKCACHE
extern PowerPC_block *blocks[0x100000];
#endif
#endif

#endif

