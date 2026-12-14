/* Copyright 2013 tueidj All Rights Reserved
 * This code may not be used in any project
 * without explicit permission from the author.
 */

#ifdef __cplusplus
extern "C" {
#endif

void* VM_Init(size_t VMSize, size_t MEMSize);
void VM_Deinit(void);
// Nonzero once the NAND pagefile failed: emulation has been stopped
extern int vm_io_error;

// clears entire VM range to zero, unlocks any locked pages
void VM_InvalidateAll(void);

#ifdef __cplusplus
}
#endif