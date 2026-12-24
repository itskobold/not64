/**
 * glN64_GX - N64.cpp
 * Copyright (C) 2003 Orkin
 *
 * glN64 homepage: http://gln64.emulation64.com
 * Wii64 homepage: http://www.emulatemii.com
 *
**/

#ifdef __GX__
#include <gccore.h>
#endif // __GX__

#ifndef __LINUX__
# include <windows.h>
#else
# include "../main/winlnxdefs.h"
#endif // __LINUX__
#include <string.h>
#include "N64.h"
#include "Types.h"

u8 *DMEM;
u8 *IMEM;
// TMEM is 512 u64 words; the upper 512 entries mirror them (TMEM_UpdateMirror),
// so that a texel row or hash starting near the end wraps the way real TMEM does
u64 TMEM[TMEM_SIZE * 2] ATTRIBUTE_ALIGN(32);

// Bumped whenever TMEM is written, so that what was computed from TMEM (the
//   texture cache's hashes) is known to still hold while it is unchanged
u32 TMEMgen = 1;

// TMEM words start..end-1 were written: mirror them
void TMEM_UpdateMirror( u32 start, u32 end )
{
	if (end > TMEM_SIZE) end = TMEM_SIZE;
	if (start < end)
		memcpy( &TMEM[TMEM_SIZE + start], &TMEM[start], (end - start) * sizeof( u64 ) );
	if (++TMEMgen == 0) TMEMgen = 1;
}
u8 *RDRAM;
u32 RDRAMSize;

N64Regs REG;
