/* Copyright 2013 tueidj All Rights Reserved
 * This code may not be used in any project
 * without explicit permission from the author.
 */

#include <gccore.h>
#include <ogc/libversion.h>
#include <stdlib.h>
#include <malloc.h>
#include <errno.h>
#include <ogc/machine/processor.h>
#if _V_MAJOR_ >= 3
#include <tuxedo/ppc/exception.h>
#endif

#include "../gc_memory/MEM2.h"
#include "wii_vm.h"

#include <stdio.h>
#include <string.h>

// Read-ahead window (in 4KB pages) for sequential NAND pagefile reads
#define VM_RA_PAGES      8

// maximum virtual memory size
#define MAX_VM_SIZE      (256*1024*1024)
// maximum physical memory size
#define MAX_MEM_SIZE     ( 16*1024*1024)
// minimum physical memory size
#define MIN_MEM_SIZE     (256*1024)
// page size as defined by hardware
#define PAGE_SIZE        4096
#define PAGE_MASK        (~(PAGE_SIZE-1))

#define VM_VSID          0
#define VM_SEGMENT       0x70000000

// use 64KB for PTEs
#define HTABMASK         0
#define PTE_SIZE         ((HTABMASK+1)*65536)
#define PTE_COUNT        (PTE_SIZE>>3)

#define VM_FILENAME      "/shared2/sys/pagefile.sys"
#define VM_TMPFILENAME   "/tmp/pagefile.sys"

// keeps a record of each currently mapped page
typedef union
{
	u32 data;
	struct
	{
		// is this a valid physical page?
		u32 valid      :  1;
		// can this page be flushed?
		u32 locked     :  1;
		// does this page contain changes?
		u32 dirty      :  1;
		// PTE for this physical page
		u32 pte_index  : 13;
		// virtual page index for this physical page
		u32 page_index : 16;
	};
} p_map;

// maps VM addresses to mapped pages
typedef struct
{
	// data must be fetched when paging in?
	u16 committed  :  1;
	// physical page index for this virtual page (pmap_max == 4096 needs 13+ bits)
	u16 p_map_index: 15;
} vm_map;

typedef union
{
	u32 data[2];
	struct
	{
		u32 valid  :  1;
		u32 VSID   : 24;
		u32 hash   :  1;
		u32 API    :  6;

		u32 RPN    : 20;
		u32 pad0   :  3;
		u32 R      :  1;
		u32 C      :  1;
		u32 WIMG   :  4;
		u32 pad1   :  1;
		u32 PP     :  2;
	};
} PTE;
typedef PTE* PTEG;

typedef u8 vm_page[PAGE_SIZE];

static p_map phys_map[4096];
static vm_map virt_map[65536];
static u16 pmap_max, pmap_head;
static u32 vm_pages_max;
static vm_page* vm_ra_buf = NULL;

static PTE* HTABORG;
static vm_page* VM_Base;
static vm_page* MEM_Base = (vm_page*)(ROMCACHE_LO);

static int pagefile_fd = -1;
static mutex_t vm_mutex = LWP_MUTEX_NULL;
static u32 vm_initialized = 0;

static __inline__ void tlbie(void* p)
{
	asm volatile("sync; tlbie %0; sync" :: "r"(p) : "memory");
}

// Flush and invalidate a PTE's cache line so hardware table walks see the write
// and subsequent reads don't observe stale R/C bits.
static __inline__ void pte_store(void* p)
{
	asm volatile("dcbf 0,%0; sync" :: "r"(p) : "memory");
}

// Invalidate a clean PTE cache line before reading hardware-updated R/C bits.
// Safe because every PTE write immediately runs pte_store (dcbf).
static __inline__ void pte_invalidate(void* p)
{
	asm volatile("dcbi 0,%0; sync" :: "r"(p) : "memory");
}

static u16 locate_oldest(void)
{
	u16 head = pmap_head;

	for(;;++head)
	{
		PTE *p;

		if (head >= pmap_max)
			head = 0;

		if (!phys_map[head].valid || phys_map[head].locked)
			continue;

		p = HTABORG+phys_map[head].pte_index;
		tlbie(VM_Base+phys_map[head].page_index);
		pte_invalidate(p);

		if (p->C)
		{
			p->C = 0;
			pte_store(p);
			phys_map[head].dirty = 1;
			continue;
		}

		if (p->R)
		{
			p->R = 0;
			pte_store(p);
			continue;
		}

		// Invalidate the PTE (in memory too: the table walk reads memory)
		p->data[0] = 0;
		pte_store(p);
		tlbie(VM_Base+phys_map[head].page_index);

		pmap_head = head+1;
		return head;
	}
}

static PTE* StorePTE(PTEG pteg, u32 virtual, u32 physical, u8 WIMG, u8 PP, int secondary)
{
	int i;
	PTE p = {{0}};

	p.valid = 1;
	p.VSID = VM_VSID;
	p.hash = secondary ? 1:0;
	p.API = virtual >> 22;
	p.RPN = physical >> 12;
	p.WIMG = WIMG;
	p.PP = PP;

	for (i=0; i < 8; i++)
	{
		if ((i & 3) == 0)
			pte_invalidate(pteg+i);

		if (pteg[i].data[0] == p.data[0])
		{
//			printf("Error: address %08x already had a PTE entry\n", virtual);
//			abort();
		}
		else if (pteg[i].valid)
			continue;

		asm volatile("sync; tlbie %0; sync" : : "r"(virtual) : "memory");
		// Architected PTE update: the RPN word, then the valid word. The
		//   hardware table walk reads memory: flush & invalidate the PTE line.
		pteg[i].data[1] = p.data[1];
		asm volatile("eieio" ::: "memory");
		pteg[i].data[0] = p.data[0];
		pte_store(pteg+i);
//		if (i || secondary)
//			printf("PTE for address %08x/%08x in PTEG %p index %d (%s)\n", virtual, physical, pteg, i, secondary ? "secondary" : "primary");
		return pteg+i;
	}

	return NULL;
}

static PTEG CalcPTEG(u32 virtual, int secondary)
{
	uint32_t segment_index = (virtual >> 12) & 0xFFFF;
	u32 ptr = MEM_VIRTUAL_TO_PHYSICAL(HTABORG);
	u32 hash = segment_index ^ VM_VSID;

	if (secondary) hash = ~hash;

	hash &= (HTABMASK << 10) | 0x3FF;
	ptr |= hash << 6;

	return (PTEG)MEM_PHYSICAL_TO_K0(ptr);
}

// Whether the PTEG pair for virtual page index has room for another PTE
static int pteg_has_room(u16 index)
{
	u32 virtual = (u32)(VM_Base+index);
	int i, j;
	for (j=0; j < 2; j++)
	{
		PTEG pteg = CalcPTEG(virtual, j);
		for (i=0; i < 8; i++)
			if (!pteg[i].valid)
				return 1;
	}
	return 0;
}

// The mapped physical page whose PTE is in the primary PTEG of virtual
//   page index, to make room there (or pmap_max for none)
static u16 locate_in_pteg(u16 index)
{
	PTEG pteg = CalcPTEG((u32)(VM_Base+index), 0);
	u16 i;
	for (i=0; i < pmap_max; i++)
	{
		PTE *p;
		if (!phys_map[i].valid || phys_map[i].locked)
			continue;
		p = HTABORG+phys_map[i].pte_index;
		if (p >= pteg && p < pteg+8)
		{
			pte_invalidate(p);
			if (!p->valid)
				continue;
			tlbie(VM_Base+phys_map[i].page_index);
			if (p->C)
				phys_map[i].dirty = 1;
			p->data[0] = 0;
			pte_store(p);
			tlbie(VM_Base+phys_map[i].page_index);
			return i;
		}
	}
	return pmap_max;
}

static PTE* insert_pte(u16 index, u32 physical, u8 WIMG, u8 PP)
{
	PTE *pte;
	int i;
	u32 virtual = (u32)(VM_Base+index);

	for (i=0; i < 2; i++)
	{
		PTEG pteg = CalcPTEG(virtual, i);
		pte = StorePTE(pteg, virtual, physical, WIMG, PP, i);
		if (pte)
			return pte;
	}

//	printf("Failed to insert PTE for %p\n", VM_Base+index);
//	abort();

	return NULL;
}

static void tlbia(void)
{
	int i;
	for (i=0; i < 64; i++)
		asm volatile("tlbie %0" :: "r" (i*PAGE_SIZE));
}

void LoadingBar_showBar(float percent, const char* string);
#if _V_MAJOR_ < 3
void __exception_sethandler(u32 nExcept, void (*pHndl)());
extern void default_exceptionhandler();
#endif
extern void dsi_exceptionhandler();

// Undo a partial VM_Init
static void vm_init_cleanup(void)
{
	if (pagefile_fd >= 0)
	{
		ISFS_Close(pagefile_fd);
		pagefile_fd = -1;
	}
	if (vm_mutex != LWP_MUTEX_NULL)
	{
		LWP_MutexDestroy(vm_mutex);
		vm_mutex = LWP_MUTEX_NULL;
	}
	if (vm_ra_buf)
	{
		free(vm_ra_buf);
		vm_ra_buf = NULL;
	}
}

// Page I/O with retries; returns nonzero on success
#define VM_IO_RETRIES 3
static int vm_page_write(u32 offset, void* src, u32 len)
{
	int tries;
	for (tries = 0; tries < VM_IO_RETRIES; tries++)
		if (ISFS_Seek(pagefile_fd, offset, SEEK_SET) == (s32)offset &&
		    ISFS_Write(pagefile_fd, src, len) == (s32)len)
			return 1;
	return 0;
}

static int vm_page_read(u32 offset, void* dst, u32 len)
{
	int tries;
	for (tries = 0; tries < VM_IO_RETRIES; tries++)
		if (ISFS_Seek(pagefile_fd, offset, SEEK_SET) == (s32)offset &&
		    ISFS_Read(pagefile_fd, dst, len) == (s32)len)
			return 1;
	return 0;
}

// Set when the pagefile could not be read or written: ROM data is lost
int vm_io_error = 0;
extern int stop;

void* VM_Init(size_t VMSize, size_t MEMSize)
{
	u32 i;
	s32 file_size;
	u16 index, v_index;

	if (vm_initialized)
	{
		vm_initialized++;
		return VM_Base;
	}

	// parameter checking
	if (VMSize>MAX_VM_SIZE || MEMSize<MIN_MEM_SIZE || MEMSize>MAX_MEM_SIZE)
	{
		errno = EINVAL;
		return NULL;
	}

	VMSize = (VMSize+PAGE_SIZE-1)&PAGE_MASK;
	MEMSize = (MEMSize+PAGE_SIZE-1)&PAGE_MASK;
	VM_Base = (vm_page*)(0x80000000 - VMSize);
	vm_pages_max = VMSize / PAGE_SIZE;
	pmap_max = MEMSize / PAGE_SIZE;

//	printf("VMSize %08x MEMSize %08x VM_Base %p pmap_max %u\n", VMSize, MEMSize, VM_Base, pmap_max);

	if (VMSize <= MEMSize)
	{
		errno = EINVAL;
		return NULL;
	}

	if (LWP_MutexInit(&vm_mutex, 0) != 0)
	{
		errno = ENOLCK;
		return NULL;
	}

	vm_ra_buf = (vm_page*)memalign(32, VM_RA_PAGES * PAGE_SIZE);

	ISFS_Initialize();

	pagefile_fd = ISFS_Open(VM_FILENAME, ISFS_OPEN_RW);
	if (pagefile_fd < 0)
	{
		// doesn't matter if this fails, will be caught when file is opened
		ISFS_CreateFile(VM_TMPFILENAME, 0, ISFS_OPEN_RW, ISFS_OPEN_RW, ISFS_OPEN_RW);

		pagefile_fd = ISFS_Open(VM_TMPFILENAME, ISFS_OPEN_RW);
		if (pagefile_fd < 0)
		{
			pagefile_fd = -1;
			vm_init_cleanup();
			errno = ENOENT;
			return NULL;
		}
	}

	tlbia();
	DCZeroRange(MEM_Base, MEMSize);
	HTABORG = (PTE*)(((u32)MEM_Base+0xFFFF)&~0xFFFF);
	DCFlushRange(HTABORG, PTE_SIZE);
	asm volatile("sync" ::: "memory");
//	printf("HTABORG: %p\n", HTABORG);

	/* Attempt to make the pagefile the correct size.
	 * it's not enough to just check for free space;
	 * IOS might download something in the background,
	 * plus we need to be able to quickly seek to any page
	 * within the file.
	 */
	file_size = ISFS_Seek(pagefile_fd, 0, SEEK_END);
	if (file_size < 0)
	{
		vm_init_cleanup();
		errno = EIO;
		return NULL;
	}
	i = file_size;
	while (i<VMSize)
	{
		u32 to_write = VMSize - i;
		if (to_write > MEMSize)
			to_write = MEMSize;

		LoadingBar_showBar((float)i/VMSize, "Growing NAND pagefile");
		if (ISFS_Write(pagefile_fd, MEM_Base, to_write) != (s32)to_write)
		{
			vm_init_cleanup();
			errno = ENOSPC;
			return NULL;
		}
//		printf("Wrote %u bytes to offset %u\n", to_write, i);
		i += to_write;
	}

	// initial commit: map pmap_max pages to fill PTEs with valid RPNs
	for (index=0,v_index=0; index<pmap_max; ++index,++v_index)
	{
		if (MEM_VIRTUAL_TO_PHYSICAL(MEM_Base+index) == MEM_VIRTUAL_TO_PHYSICAL(HTABORG))
		{
//			printf("p_map hole: %u -> %u\n", index, index+(PTE_SIZE/PAGE_SIZE));
			for (i=0; i<(PTE_SIZE/PAGE_SIZE); ++i,++index)
				phys_map[index].valid = 0;

			--index, --v_index;
			continue;
		}

		phys_map[index].valid = 1;
		phys_map[index].locked = 0;
		phys_map[index].dirty = 0;
		phys_map[index].page_index = v_index;
		{
			PTE* pte = insert_pte(v_index, MEM_VIRTUAL_TO_PHYSICAL(MEM_Base+index), 0, 0b10);
			if (!pte)
			{
				// Consecutive pages spread over the PTEGs: can't happen
				vm_init_cleanup();
				errno = ENOMEM;
				return NULL;
			}
			phys_map[index].pte_index = pte - HTABORG;
		}
		virt_map[v_index].committed = 0;
		virt_map[v_index].p_map_index = index;
	}

	// all indexes up to 65536
	for (; v_index; ++v_index)
	{
		virt_map[v_index].committed = 0;
		virt_map[v_index].p_map_index = pmap_max;
	}

	pmap_head = 0;

	// The page table was zeroed and filled in the data cache: the hardware
	//   table walk reads memory
	DCFlushRange(HTABORG, PTE_SIZE);
	asm volatile("sync" ::: "memory");

	// set SDR1 and SR
	asm volatile("sync" ::: "memory");
	mtspr(25, MEM_VIRTUAL_TO_PHYSICAL(HTABORG)|HTABMASK);
//	printf("SDR1: %08x\n", MEM_VIRTUAL_TO_PHYSICAL(HTABORG));
	// enable SR
	asm volatile("mtsrin %0,%1; isync" :: "r"(VM_VSID), "r"(VM_Base) : "memory");
	// hook DSI (flush __ppc_excpt_table to physical RAM: exception entry reads it with DR=0)
#if _V_MAJOR_ >= 3
	PPCExcptSetHandler(PPC_EXCPT_DSI, dsi_exceptionhandler);
	DCStoreRange(&__ppc_excpt_table[PPC_EXCPT_DSI], sizeof(PPCExcptHandlerFn));
	asm volatile("sync" ::: "memory");
#else
	__exception_sethandler(EX_DSI, dsi_exceptionhandler);
#endif

	vm_initialized = 1;
	vm_io_error = 0;

	return VM_Base;
}

void VM_Deinit(void)
{
	if (!vm_initialized || --vm_initialized)
		return;

	// disable SR
	asm volatile("sync; mtsrin %0,%1; isync" :: "r"(0x80000000), "r"(VM_Base) : "memory");
	// restore default DSI handler
#if _V_MAJOR_ >= 3
	PPCExcptSetHandler(PPC_EXCPT_DSI, PPCExcptDefaultHandler);
	DCStoreRange(&__ppc_excpt_table[PPC_EXCPT_DSI], sizeof(PPCExcptHandlerFn));
	asm volatile("sync" ::: "memory");
#else
	__exception_sethandler(EX_DSI, default_exceptionhandler);
#endif

	if (vm_mutex != LWP_MUTEX_NULL)
	{
		LWP_MutexDestroy(vm_mutex);
		vm_mutex = LWP_MUTEX_NULL;
	}

	if (pagefile_fd >= 0)
	{
		ISFS_Close(pagefile_fd);
		pagefile_fd = -1;
	}
	if (vm_ra_buf)
	{
		free(vm_ra_buf);
		vm_ra_buf = NULL;
	}
}

void VM_InvalidateAll(void)
{
	u16 index;
	u32 irq;

	if (!vm_initialized)
		return;

	LWP_MutexLock(vm_mutex);

	_CPU_ISR_Disable(irq);

	tlbia();

	for (index=0; index < pmap_max; index++)
	{
		if (phys_map[index].valid)
		{
			PTE *p = HTABORG+phys_map[index].pte_index;

			// clear reference bits
			pte_invalidate(p);
			p->R = 0;
			p->C = 0;
			pte_store(p);
			// unlock
			phys_map[index].locked = 0;
			// page is clean
			phys_map[index].dirty = 0;
			// clear physical memory
			DCZeroRange(MEM_Base+index, PAGE_SIZE);
		}

		virt_map[index].committed = 0;
	}

	for (; index; index++)
		virt_map[index].committed = 0;

	pmap_head = 0;

	_CPU_ISR_Restore(irq);

//	printf("VM was invalidated\n");

	LWP_MutexUnlock(vm_mutex);
}

int vm_dsi_handler(u32 dsisr, u32 dar)
{
	u16 virt_index;
	u16 phys_index;
	u16 flush_v_index;

	if (dar<(u32)VM_Base || dar>=0x80000000)
		return 0;
	if ((dsisr&~0x02000000)!=0x40000000)
		return 0;
	if (!vm_initialized)
		return 0;

	LWP_MutexLock(vm_mutex);

	dar &= ~0xFFF;
	virt_index = (vm_page*)dar - VM_Base;

	// The new PTE must fit in its PTEG pair: if that is full, replace a page
	//   mapped through it rather than the oldest page
	int from_oldest = 0;
	phys_index = pmap_max;
	if (!pteg_has_room(virt_index))
		phys_index = locate_in_pteg(virt_index);
	if (phys_index >= pmap_max) {
		phys_index = locate_oldest();
		from_oldest = 1;
	}

	// Mark the evicted virtual page as no longer mapped in RAM (whether clean or dirty)
	if (phys_map[phys_index].valid)
	{
		u16 old_v = phys_map[phys_index].page_index;
		if (virt_map[old_v].p_map_index == phys_index)
			virt_map[old_v].p_map_index = pmap_max;
	}

	// purge phys_index if it's dirty
	if (phys_map[phys_index].dirty)
	{
		unsigned int pages_to_flush;

		flush_v_index = phys_map[phys_index].page_index;
		virt_map[flush_v_index].committed = 1;
		// mark this virtual page as unmapped
		virt_map[flush_v_index].p_map_index = pmap_max;
		phys_map[phys_index].dirty = 0;

		// optimize by flushing up to four dirty pages at once (only when pmap_head == phys_index+1)
		for (pages_to_flush=1; from_oldest && pages_to_flush < 4; pages_to_flush++)
		{
			PTE *p;

			// check for end of physical mem
			if (phys_index+pages_to_flush >= pmap_max)
				break;

			// check for p_map hole
			if (!phys_map[pmap_head].valid)
				break;

			// make sure physical pages hold consecutive virtual pages
			if (phys_map[pmap_head].page_index != flush_v_index+pages_to_flush)
				break;

			// page should only be flushed if it's dirty
			p = HTABORG+phys_map[pmap_head].pte_index;
			pte_invalidate(p);
			if (p->C)
			{
				tlbie(VM_Base+phys_map[pmap_head].page_index);
				p->C = 0;
				pte_store(p);
			}
			else if (!phys_map[pmap_head].dirty)
				break;

			virt_map[flush_v_index+pages_to_flush].committed = 1;
			phys_map[pmap_head].dirty = 0;
			pmap_head++;
		}

		if (!vm_page_write(flush_v_index*PAGE_SIZE, MEM_Base+phys_index, PAGE_SIZE*pages_to_flush))
		{
			// The pages are lost: stop emulation rather than run on bad data
			vm_io_error = 1;
			stop = 1;
		}
//		printf("VM page %d was purged (%d)\n", phys_map[phys_index].page_index, pages_to_flush);
	}

	// fetch virtual_index if it has been previously committed
	u32 ra_count = 0;
	if (virt_map[virt_index].committed)
	{
		// Batch up to VM_RA_PAGES consecutive committed, unmapped pages in one
		//   ISFS_Read to amortize NAND seek/IPC latency during sequential DMA.
		if (vm_ra_buf)
		{
			ra_count = 1;
			while (ra_count < VM_RA_PAGES &&
			       (u32)virt_index + ra_count < vm_pages_max &&
			       virt_map[virt_index + ra_count].committed &&
			       virt_map[virt_index + ra_count].p_map_index >= pmap_max)
			{
				ra_count++;
			}
		}

		if (ra_count > 1)
		{
			if (!vm_page_read(virt_index*PAGE_SIZE, vm_ra_buf, ra_count*PAGE_SIZE))
			{
				DCZeroRange(MEM_Base+phys_index, PAGE_SIZE);
				vm_io_error = 1;
				stop = 1;
				ra_count = 0;
			}
			else
			{
				memcpy(MEM_Base+phys_index, vm_ra_buf, PAGE_SIZE);
			}
		}
		else if (!vm_page_read(virt_index*PAGE_SIZE, MEM_Base+phys_index, PAGE_SIZE))
		{
			// Don't map the previous page's data in its place
			DCZeroRange(MEM_Base+phys_index, PAGE_SIZE);
			vm_io_error = 1;
			stop = 1;
		}
//		printf("VM page %d was fetched\n", virt_index);
	}
	else
		DCZeroRange(MEM_Base+phys_index, PAGE_SIZE);

//	printf("VM page %u (0x%08x) replaced page %u (%p) @ %p\n", virt_index, DAR, phys_map[phys_index].page_index, VM_Base+phys_map[phys_index].page_index, MEM_Base+phys_index);

	{
		PTE* pte = insert_pte(virt_index, MEM_VIRTUAL_TO_PHYSICAL(MEM_Base+phys_index), 0, 0b10);
		if (!pte)
		{
			// No room even after freeing a slot in the PTEG: the access
			//   can't be satisfied (a DSI loop otherwise)
			phys_map[phys_index].valid = 0;
			vm_io_error = 1;
			stop = 1;
			LWP_MutexUnlock(vm_mutex);
			return 0;
		}
		virt_map[virt_index].p_map_index = phys_index;
		phys_map[phys_index].page_index = virt_index;
		phys_map[phys_index].pte_index = pte - HTABORG;
	}

	// Map any prefetched read-ahead pages into RAM now
	for (u32 r = 1; r < ra_count; r++)
	{
		u16 rv = virt_index + r;
		u16 rp = pmap_max;
		if (!pteg_has_room(rv))
			rp = locate_in_pteg(rv);
		if (rp >= pmap_max)
			rp = locate_oldest();

		if (phys_map[rp].valid)
		{
			u16 old_v = phys_map[rp].page_index;
			if (virt_map[old_v].p_map_index == rp)
				virt_map[old_v].p_map_index = pmap_max;
		}
		if (phys_map[rp].dirty)
		{
			u16 fv = phys_map[rp].page_index;
			virt_map[fv].committed = 1;
			phys_map[rp].dirty = 0;
			if (!vm_page_write(fv*PAGE_SIZE, MEM_Base+rp, PAGE_SIZE))
			{
				vm_io_error = 1;
				stop = 1;
				break;
			}
		}

		memcpy(MEM_Base+rp, vm_ra_buf + r, PAGE_SIZE);
		PTE* rpte = insert_pte(rv, MEM_VIRTUAL_TO_PHYSICAL(MEM_Base+rp), 0, 0b10);
		if (!rpte)
		{
			phys_map[rp].valid = 0;
			break;
		}
		virt_map[rv].p_map_index = rp;
		phys_map[rp].page_index = rv;
		phys_map[rp].pte_index = rpte - HTABORG;
	}

	LWP_MutexUnlock(vm_mutex);

	return 1;
}
