/**
 * Wii64 - Recomp-Cache-Heap.c
 * Copyright (C) 2009, 2010 Mike Slegeir
 * 
 * Cache for recompiled code using a heap to maintain LRU order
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


#include <ogc/lwp_heap.h>
#include <ogc/cache.h>
#include <stdlib.h>
#include <malloc.h>
#include "../gc_memory/MEM2.h"
#include "r4300.h"
#include "ppc/Recompile.h"
#include "ppc/Wrappers.h"
#include "Invalid_Code.h"
#include "Recomp-Cache.h"
#include "ARAM-blocks.h"

typedef struct _meta_node {
	unsigned int  addr;
	PowerPC_func* func;
	unsigned int  size;
	int           index; // In cacheHeap
} CacheMetaNode;

unsigned int nextLRU __attribute__((section(".sbss"))) = 0;

static heap_cntrl* cache = NULL, * meta_cache = NULL;
static int cacheSize = 0;

#define HEAP_CHILD1(i) ((i<<1)+1)
#define HEAP_CHILD2(i) ((i<<1)+2)
#define HEAP_PARENT(i) (((i)-1)>>1)

#define INITIAL_HEAP_SIZE (64)
static unsigned int heapSize = 0;
static unsigned int maxHeapSize = 0;
static CacheMetaNode** cacheHeap = NULL;

// Functions that are in use by the caller of an allocation and must not be
// evicted by release() until the caller is done with them
#define MAX_PINNED 4
static PowerPC_func* pinned[MAX_PINNED];
static int numPinned = 0;

static void pin_func(PowerPC_func* func){
	if(numPinned < MAX_PINNED) pinned[numPinned++] = func;
}

static void unpin_funcs(int n){
	numPinned = n > numPinned ? 0 : numPinned - n;
}

static int is_pinned(PowerPC_func* func){
	int i;
	for(i=0; i<numPinned; ++i)
		if(pinned[i] == func) return 1;
	return 0;
}

static void release(int minNeeded);

static void heapSwap(int i, int j){
	CacheMetaNode* t = cacheHeap[i];
	cacheHeap[i] = cacheHeap[j];
	cacheHeap[j] = t;
	cacheHeap[i]->index = i;
	cacheHeap[j]->index = j;
}

static void heapUp(int i){
	// While the given element is out of order
	while(i && cacheHeap[i]->func->lru < cacheHeap[HEAP_PARENT(i)]->func->lru){
		// Swap the child with its parent
		heapSwap(i, HEAP_PARENT(i));
		// Consider its new position
		i = HEAP_PARENT(i);
	}
}

static void heapDown(int i){
	// While the given element is out of order
	while(1){
		unsigned int lru = cacheHeap[i]->func->lru;
		CacheMetaNode* c1 = (HEAP_CHILD1(i) < heapSize) ?
		                     cacheHeap[HEAP_CHILD1(i)] : NULL;
		CacheMetaNode* c2 = (HEAP_CHILD2(i) < heapSize) ?
		                     cacheHeap[HEAP_CHILD2(i)] : NULL;
		// Check against the children, swapping with the min if parent isn't
		if(c1 && lru > c1->func->lru &&
		   (!c2 || c1->func->lru < c2->func->lru)){
			heapSwap(i, HEAP_CHILD1(i));
			i = HEAP_CHILD1(i);
		} else if(c2 && lru > c2->func->lru){
			heapSwap(i, HEAP_CHILD2(i));
			i = HEAP_CHILD2(i);
		} else break;
	}
}

static void heapify(void){
	int i;
	for(i=1; i<heapSize; ++i) heapUp(i);
}

static void heapPush(CacheMetaNode* node){
	if(heapSize == maxHeapSize){
		unsigned int newMax = 3*maxHeapSize/2 + 10;
		CacheMetaNode** newHeap = realloc(cacheHeap, newMax*sizeof(void*));
		while(!newHeap){
			// Out of memory: make room by evicting code
			if(!heapSize) abort();
			release(1);
			newHeap = realloc(cacheHeap, newMax*sizeof(void*));
		}
		cacheHeap = newHeap;
		maxHeapSize = newMax;
	}
	// Simply add it to the end of the heap
	// No need to heapUp since its the most recently used
	node->index = heapSize;
	cacheHeap[heapSize++] = node;
}

static CacheMetaNode* heapPop(void){
	heapSwap(0, --heapSize);
	heapDown(0);
	return cacheHeap[heapSize];
}

void RecompCache_UnlinkIncoming(PowerPC_func* func){
	// Remove any incoming links to this func
	PowerPC_func_link_node* link, * next_link;
	for(link = func->links_in; link != NULL; link = next_link){
		next_link = link->next;
		
		GEN_ORI(*(link->branch-JUMPTO_LINK_BACK), 0, 0, 0);
		GEN_ORI(*(link->branch-(JUMPTO_LINK_BACK-1)), 0, 0, 0);
		GEN_BLR(*link->branch, 1); // Set the linking branch to blrl
		DCStoreRange(link->branch-JUMPTO_LINK_BACK, (JUMPTO_LINK_BACK+1)*sizeof(PowerPC_instr));
		ICInvalidateRange(link->branch-JUMPTO_LINK_BACK, (JUMPTO_LINK_BACK+1)*sizeof(PowerPC_instr));
		
		remove_func(&link->func->links_out, func);
		MetaCache_Free(link);
	}
	func->links_in = NULL;
}

static void unlink_func(PowerPC_func* func){
//	start_section(UNLINK_SECTION);
	
	// Remove any incoming links to this func
	PowerPC_func_link_node* link, * next_link;
	for(link = func->links_in; link != NULL; link = next_link){
		next_link = link->next;
		
		GEN_ORI(*(link->branch-JUMPTO_LINK_BACK), 0, 0, 0);
		GEN_ORI(*(link->branch-(JUMPTO_LINK_BACK-1)), 0, 0, 0);
		GEN_BLR(*link->branch, 1); // Set the linking branch to blrl
		DCStoreRange(link->branch-JUMPTO_LINK_BACK, (JUMPTO_LINK_BACK+1)*sizeof(PowerPC_instr));
		ICInvalidateRange(link->branch-JUMPTO_LINK_BACK, (JUMPTO_LINK_BACK+1)*sizeof(PowerPC_instr));
		
		remove_func(&link->func->links_out, func);
		MetaCache_Free(link);
	}
	func->links_in = NULL;
	
	// Remove any references to outgoing links from this func
	void remove_outgoing_links(PowerPC_func_node** node){
		if(!*node) return;
		if((*node)->left) remove_outgoing_links(&(*node)->left);
		if((*node)->right) remove_outgoing_links(&(*node)->right);

		// Remove any links this function has which point in the code
		PowerPC_func_link_node** link, ** next;
		for(link = &(*node)->function->links_in; *link != NULL; link = next){
			next = &(*link)->next;
			if((*link)->func == func){
				PowerPC_func_link_node* tmp = (*link)->next;
				MetaCache_Free(*link);
				*link = tmp;
				next = link;
			}
		}
		MetaCache_Free(*node); // Free the PowerPC_func_node*
	}
	remove_outgoing_links(&func->links_out);
	func->links_out = NULL;
	
//	end_section(UNLINK_SECTION);
}

// Make func unreachable: take it out of its block and remove every link
//   into or out of it. Its code is left untouched.
static void detach_func(PowerPC_func* func, unsigned int addr){
	PowerPC_block* block = blocks_get(addr>>12);
	if(block) remove_func(&block->funcs, func);
	jump_cache_clear_func(func);
	unlink_func(func);
}

// Release the memory of a detached func
static void release_func_memory(PowerPC_func* func){
	// Free the code associated with the func
	if(func->code) __lwp_heap_free(cache, func->code);
	if(func->code_addr) MetaCache_Free(func->code_addr);
	// Remove any holes into this func
	PowerPC_func_hole_node* hole, * next_hole;
	for(hole = func->holes; hole != NULL; hole = next_hole){
		next_hole = hole->next;
		free(hole);
	}
	free(func);
}

static void free_func(PowerPC_func* func, unsigned int addr){
	detach_func(func, addr);
	release_func_memory(func);
}

/* Nonzero while recompiled code runs (set by dyna_run). A func freed from a
   C helper the recompiled code called (SMC invalidation, CACHE, DMA, TLB
   writes) may be the func that is executing, or one whose code is about to be
   returned to: its memory is then only released once dynarec() regains
   control. It is detached at once, so nothing can find or link to it. */
int RecompCache_InJIT = 0;

typedef struct _pending_node {
	PowerPC_func*         func;
	struct _pending_node* next;
} PendingNode;
static PendingNode* pendingFree = NULL;

static void defer_free(PowerPC_func* func, unsigned int addr){
	detach_func(func, addr);
	PendingNode* p = malloc(sizeof(PendingNode));
	if(!p){
		// No memory to defer: leaking the func is safer than freeing
		//   code that may be executing
		return;
	}
	p->func = func;
	p->next = pendingFree;
	pendingFree = p;
}

void RecompCache_FlushPending(void){
	PendingNode* p, * next;
	for(p = pendingFree; p != NULL; p = next){
		next = p->next;
		// The dynarec must not link from or to this func any more
		mark_func_freed(p->func);
		release_func_memory(p->func);
		free(p);
	}
	pendingFree = NULL;
}

static void renumber_lru(void){
	// Handle nextLRU overflows
	// By heap-sorting and assigning new LRUs
	heapify();
	// Since you can't do an in-place min-heap ascending-sort
	//   I have to create a new heap
	CacheMetaNode** newHeap = malloc(maxHeapSize * sizeof(CacheMetaNode*));
	if(!newHeap){
		// Can't renumber now: try again on the next update
		nextLRU = 0x80000000;
		return;
	}
	int i, savedSize = heapSize;
	for(i=0; heapSize > 0; ++i){
		newHeap[i] = heapPop();
		newHeap[i]->func->lru = i;
	}
	free(cacheHeap);
	cacheHeap = newHeap;
	for(i=0; i<savedSize; ++i) cacheHeap[i]->index = i;

	nextLRU = heapSize = savedSize;
}

static inline void update_lru(PowerPC_func* func){
	func->lru = nextLRU++;
	// Its LRU only grew: sift it down, so the heap stays ordered and
	//   release() can pop without rebuilding it
	CacheMetaNode* n = func->cache_node;
	if(n && n->index < heapSize && cacheHeap[n->index] == n)
		heapDown(n->index);

	if(!nextLRU || nextLRU>0x80000000)
		renumber_lru();
}

static void release(int minNeeded){
	// Frees alloc'ed blocks so that at least minNeeded bytes are available
	int toFree = minNeeded * 2; // Free 2x what is needed
	CacheMetaNode* kept[MAX_PINNED];
	int numKept = 0;
	// The heap is kept ordered (update_lru, heapPush), so the LRU is on top
	// Release nodes' memory until we've freed enough
	while(toFree > 0 && heapSize > 0){
		// Pop the LRU to be freed
		CacheMetaNode* n = heapPop();
		// Never evict a function the caller is still using
		if(is_pinned(n->func) && numKept < MAX_PINNED){
			kept[numKept++] = n;
			continue;
		}
		// Recompiled code jumped out of it since it was last considered
		//   (linked jumps don't update the LRU): give it another chance
		if(n->func->referenced){
			n->func->referenced = 0;
			n->func->lru = nextLRU++;
			heapPush(n);
			heapUp(heapSize-1);
			continue;
		}
		// Let the dynarec know this function no longer exists
		mark_func_freed(n->func);
		// Free the function it contains
		if(RecompCache_InJIT) defer_free(n->func, n->addr);
		else free_func(n->func, n->addr);
		toFree    -= n->size;
		cacheSize -= n->size;
		// And the cache node itself
		free(n);
	}
	// Put the pinned functions back
	while(numKept > 0){
		heapPush(kept[--numKept]);
		heapUp(heapSize-1);
	}
	if(!nextLRU || nextLRU>0x80000000)
		renumber_lru();
}

void RecompCache_Alloc(unsigned int size, unsigned int address, PowerPC_func* func){
	// Allocate new memory for this code
	void* code = __lwp_heap_allocate(cache, size);
	while(!code){
		if(!heapSize) abort(); // Nothing left to evict: the code can never fit
		release(size);
		code = __lwp_heap_allocate(cache, size);
	}
	// The code must survive the evictions needed for its metadata
	func->code = code;
	pin_func(func);
	int num_instrs = (func->end_addr - func->start_addr) >> 2;
	void* code_addr = MetaCache_Alloc(num_instrs * sizeof(void*));

	CacheMetaNode* newBlock = malloc(sizeof(CacheMetaNode));
	while(!newBlock){
		if(!heapSize) abort();
		release(sizeof(CacheMetaNode));
		newBlock = malloc(sizeof(CacheMetaNode));
	}
	unpin_funcs(1);
	newBlock->addr = address;
	newBlock->size = size;
	newBlock->func = func;

	cacheSize += size;
	newBlock->func->code = code;
	newBlock->func->code_addr = code_addr;
	func->cache_node = newBlock;
	// Add it to the heap
	heapPush(newBlock);
	// Make this function the LRU
	update_lru(func);
}

void RecompCache_Realloc(PowerPC_func* func, unsigned int new_size){
	// Remove any func links first since the code is about to change:
	//   nothing may patch the old code once it is freed
	unlink_func(func);
	jump_cache_clear_func(func);
	// There should be no need for the code to be preserved
	__lwp_heap_free(cache, func->code);
	func->code = NULL;
	// func must survive the evictions needed to make room for its code
	pin_func(func);
	func->code = __lwp_heap_allocate(cache, new_size);
	while(!func->code){
		if(heapSize <= 1) abort();
		release(new_size);
		func->code = __lwp_heap_allocate(cache, new_size);
	}
	// The function may have grown since its code_addr table was allocated
	//   (it is recompiled from its start, which may be lower than before):
	//   always size the table for its current extent
	int num_instrs = (func->end_addr - func->start_addr) >> 2;
	if(func->code_addr) MetaCache_Free(func->code_addr);
	func->code_addr = NULL;
	func->code_addr = MetaCache_Alloc(num_instrs * sizeof(void*));
	unpin_funcs(1);
	
	// Update the size for the cache
	CacheMetaNode* n = func->cache_node;
	if(n && n->index < heapSize && cacheHeap[n->index] == n){
		cacheSize += new_size - n->size;
		n->size = new_size;
	}
}

// The heap index of the func compiled from addr, or -1
static int find_node(unsigned int addr){
	int i;
	PowerPC_block* block = blocks_get(addr>>12);
	if(block){
		PowerPC_func* func = find_func(&block->funcs, addr);
		CacheMetaNode* n = func ? func->cache_node : NULL;
		if(n && n->addr == addr && n->index < heapSize && cacheHeap[n->index] == n)
			return n->index;
	}
	// Not found through its block: search the heap
	for(i=heapSize-1; i>=0; --i)
		if(cacheHeap[i]->addr == addr) return i;
	return -1;
}

void RecompCache_Free(unsigned int addr){
	// Find the corresponding node
	int i = find_node(addr);
	if(i < 0) return;
	CacheMetaNode* n = cacheHeap[i];
	// Remove from the heap, keeping the moved element in order
	heapSwap(i, --heapSize);
	if(i < heapSize){
		heapUp(i);
		heapDown(i);
	}
	cacheSize -= n->size;
	if(RecompCache_InJIT){
		// It may be executing: only make it unreachable for now
		defer_free(n->func, addr);
	} else {
		// The dynarec must not link from this func any more
		mark_func_freed(n->func);
		free_func(n->func, addr);
	}
	// Free the cache node
	free(n);
}

void RecompCache_Update(PowerPC_func* func){
	update_lru(func);
}

void RecompCache_Link(PowerPC_func* src_func, PowerPC_instr* src_instr,
                      PowerPC_func* dst_func, PowerPC_instr* dst_instr){
//	start_section(LINK_SECTION);
	
	// Neither function may be evicted while the link is set up
	pin_func(src_func);
	pin_func(dst_func);
	// Setup book-keeping
	// Create the incoming link info
	PowerPC_func_link_node* fln =
		MetaCache_Alloc(sizeof(PowerPC_func_link_node));
	// Never patch a branch whose target is out of reach
	int disp = (PowerPC_instr*)dst_instr - src_instr;
	if(disp >= (1<<23) || disp < -(1<<23)){
		MetaCache_Free(fln);
		unpin_funcs(2);
		return;
	}
	fln->branch = src_instr;
	fln->func = src_func;
	fln->next = dst_func->links_in;
	dst_func->links_in = fln;
	// Create the outgoing link info
	insert_func(&src_func->links_out, dst_func);
	unpin_funcs(2);
	
	// Actually link the funcs
	GEN_LIS(*(src_instr-JUMPTO_LINK_BACK), DYNAREG_FUNC, (unsigned int)dst_func>>16);
	GEN_ORI(*(src_instr-(JUMPTO_LINK_BACK-1)), DYNAREG_FUNC,DYNAREG_FUNC, (unsigned int)dst_func);
	GEN_B(*src_instr, (PowerPC_instr*)dst_instr-src_instr, 0, 0);
	DCStoreRange(src_instr-JUMPTO_LINK_BACK, (JUMPTO_LINK_BACK+1)*sizeof(PowerPC_instr));
	ICInvalidateRange(src_instr-JUMPTO_LINK_BACK, (JUMPTO_LINK_BACK+1)*sizeof(PowerPC_instr));
	
//	end_section(LINK_SECTION);
}

void RecompCache_Init(void){
	jump_cache_init();
	if(!cache){
		cache = malloc(sizeof(heap_cntrl));
		if(!cache) abort();
		/* The recompiled code calls C helpers in .text with bl, which reaches
		   only +/-32 MB: the cache must lie in MEM1. If MEM1 can't hold the
		   full size (libogc's malloc carries on into MEM2 once MEM1 is full),
		   settle for a smaller cache. */
		unsigned int size = RECOMP_CACHE_SIZE;
		void* base = NULL;
		while(size >= 2*1024*1024){
			base = memalign(32, size);
			if(base && (unsigned int)base >= 0x80000000 &&
			   (unsigned int)base + size <= 0x81800000)
				break;
			if(base) free(base);
			base = NULL;
			size -= 1024*1024;
		}
		if(!base) abort();
		__lwp_heap_init(cache, base, size, 32);
	}
	if(!meta_cache){
		meta_cache = malloc(sizeof(heap_cntrl));
		if(!meta_cache) abort();
#ifdef HW_RVL		
		__lwp_heap_init(meta_cache, RECOMPMETA_LO,
		                RECOMPMETA_SIZE, 32);
#else
		void* meta = memalign(32,1*1024*1024);
		if(!meta) abort();
		__lwp_heap_init(meta_cache, meta, 1*1024*1024, 32);
#endif
	}
}

void* MetaCache_Alloc(unsigned int size){
	void* ptr = __lwp_heap_allocate(meta_cache, size);
	// While there's no room to allocate, call release
	while(!ptr){
		if(!heapSize) abort(); // Nothing left to evict
		release(size);
		ptr = __lwp_heap_allocate(meta_cache, size);
	}
	
	return ptr;
}

void MetaCache_Free(void* ptr){
	__lwp_heap_free(meta_cache, ptr);
}
