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

void TMEM_UpdateMirror()
{
	memcpy( &TMEM[TMEM_SIZE], &TMEM[0], TMEM_SIZE * sizeof( u64 ) );
}
u8 *RDRAM;
u32 RDRAMSize;

N64Regs REG;
