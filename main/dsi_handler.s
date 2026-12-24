#include <ogc/libversion.h>
#include <ogc/machine/asm.h>

#if _V_MAJOR_ >= 3
#include <tuxedo/ppc/exception.h>

/* The DSI handler of the virtual memory (wii_vm.c), for devkitPro libogc 3.x (tuxedo).
   PPCExcptEntryGeneral enters here with IR=1, DR=1, EE=0, FP=0, RI=0; SPRG0=r11,
   SPRG1=r12, __ppc_excpt_buf[0..2]={SRR0, SRR1, CR}, r11=PPC_EXCPT_DSI, and all other
   registers untouched. Save the volatile state and exception context onto the stack so
   vm_dsi_handler can run with MSR_RI=1 (and safely context-switch inside LWP/ISFS).
   Clear MSR_FP in the restored SRR1 so the faulting thread cleanly re-acquires FPU
   ownership through PPCExcptFpuHandler if vm_dsi_handler context-switched. */

#define DSI_FRAME_SIZE 112

	.section	.text.dsi_exceptionhandler,"ax",@progbits
	.globl	dsi_exceptionhandler
dsi_exceptionhandler:
	stwu	sp,-DSI_FRAME_SIZE(sp)
	stw		r0,32(sp)
	stw		r2,36(sp)
	stw		r3,40(sp)
	stw		r4,44(sp)
	stw		r5,48(sp)
	stw		r6,52(sp)
	stw		r7,56(sp)
	stw		r8,60(sp)
	stw		r9,64(sp)
	stw		r10,68(sp)
	stw		r13,80(sp)

	mfsprg	r3,0
	mfsprg	r4,1
	stw		r3,72(sp)
	stw		r4,76(sp)

	lis		r10,__ppc_excpt_buf@ha
	lwz		r3,__ppc_excpt_buf@l(r10)
	lwz		r4,(__ppc_excpt_buf+4)@l(r10)
	lwz		r5,(__ppc_excpt_buf+8)@l(r10)
	stw		r3,8(sp)
	stw		r4,12(sp)
	stw		r5,16(sp)

	mflr	r3
	mfctr	r4
	mfxer	r5
	stw		r3,20(sp)
	stw		r4,24(sp)
	stw		r5,28(sp)

	lis		r2,_SDA2_BASE_@h
	ori		r2,r2,_SDA2_BASE_@l
	lis		r13,_SDA_BASE_@h
	ori		r13,r13,_SDA_BASE_@l

	mfdsisr	r3
	mfdar	r4

	// SRR0/SRR1 are saved on the stack: mark recoverable before calling C code
	mfmsr	r0
	ori		r0,r0,MSR_RI
	mtmsr	r0
	isync

	bl		vm_dsi_handler
	cmpwi	r3,0
	bne		1f

	// Not the virtual memory's: restore tuxedo's entry state and delegate to PPCExcptDefaultHandler
	mfmsr	r0
	rlwinm	r0,r0,0,17,15
	rlwinm	r0,r0,0,31,29
	mtmsr	r0
	isync

	lis		r10,__ppc_excpt_buf@ha
	lwz		r3,8(sp)
	lwz		r4,12(sp)
	lwz		r5,16(sp)
	stw		r3,__ppc_excpt_buf@l(r10)
	stw		r4,(__ppc_excpt_buf+4)@l(r10)
	stw		r5,(__ppc_excpt_buf+8)@l(r10)

	lwz		r3,72(sp)
	lwz		r4,76(sp)
	mtsprg	0,r3
	mtsprg	1,r4

	lwz		r3,20(sp)
	mtlr	r3
	lwz		r3,24(sp)
	mtctr	r3
	lwz		r3,28(sp)
	mtxer	r3

	lwz		r13,80(sp)
	lwz		r10,68(sp)
	lwz		r9,64(sp)
	lwz		r8,60(sp)
	lwz		r7,56(sp)
	lwz		r6,52(sp)
	lwz		r5,48(sp)
	lwz		r4,44(sp)
	lwz		r3,40(sp)
	lwz		r2,36(sp)
	lwz		r0,32(sp)
	addi	sp,sp,DSI_FRAME_SIZE
	li		r11,PPC_EXCPT_DSI
	cmpwi	r11,0
	b		PPCExcptDefaultHandler

1:	// Disable EE and RI before restoring SRR0/SRR1
	mfmsr	r0
	rlwinm	r0,r0,0,17,15
	rlwinm	r0,r0,0,31,29
	mtmsr	r0
	isync

	lwz		r0,16(sp)
	mtcr	r0
	lwz		r0,20(sp)
	mtlr	r0
	lwz		r0,24(sp)
	mtctr	r0
	lwz		r0,28(sp)
	mtxer	r0
	lwz		r0,8(sp)
	mtsrr0	r0
	lwz		r0,12(sp)
	rlwinm	r0,r0,0,19,17
	mtsrr1	r0

	lwz		r13,80(sp)
	lwz		r12,76(sp)
	lwz		r11,72(sp)
	lwz		r10,68(sp)
	lwz		r9,64(sp)
	lwz		r8,60(sp)
	lwz		r7,56(sp)
	lwz		r6,52(sp)
	lwz		r5,48(sp)
	lwz		r4,44(sp)
	lwz		r3,40(sp)
	lwz		r2,36(sp)
	lwz		r0,32(sp)
	addi	sp,sp,DSI_FRAME_SIZE
	rfi

#else /* libogc 2.x */

/* The DSI handler of the virtual memory (wii_vm.c), for devkitPro libogc. Its exception entry
   (exceptionhandler_start) builds the frame below the stack pointer without lowering it, and
   saves only r0-r5, CR, LR, CTR, XER, MSR, DAR, SRR0 and SRR1, with MSR_FP=0 and MSR_RI=0.
   devkitPro libogc uses lazy FPU context switching (_cpu_context_switch clears MSR_FP) and
   treats any exception taken with MSR_RI=0 as fatal. vm_dsi_handler and its callees (ISFS,
   LWP mutexes, DCZeroRange) are integer-only, so we leave MSR_FP=0, set MSR_RI=1 around
   vm_dsi_handler, and clear MSR_FP in the restored SRR1 so the faulting thread cleanly
   re-acquires FPU ownership via fpu_exceptionhandler if vm_dsi_handler context-switched. */

	.section	.text.dsi_exceptionhandler,"ax",@progbits
	.globl	dsi_exceptionhandler
dsi_exceptionhandler:
	stwu	sp,-EXCEPTION_FRAME_END(sp)
	stw		r6,GPR6_OFFSET(sp)
	stw		r7,GPR7_OFFSET(sp)
	stw		r8,GPR8_OFFSET(sp)
	stw		r9,GPR9_OFFSET(sp)
	stw		r10,GPR10_OFFSET(sp)
	stw		r11,GPR11_OFFSET(sp)
	stw		r12,GPR12_OFFSET(sp)

	mfdsisr	r3
	mfdar	r4

	// SRR0/SRR1 are saved on the stack: mark recoverable before calling C code
	mfmsr	r0
	ori		r0,r0,MSR_RI
	mtmsr	r0
	isync

	bl		vm_dsi_handler
	cmpwi	r3,0
	bne		1f

	// not the virtual memory's: libogc's report (it doesn't return), with the whole frame
	mfspr	r0,912
	stw		r0,GQR0_OFFSET(sp)
	mfspr	r0,913
	stw		r0,GQR1_OFFSET(sp)
	mfspr	r0,914
	stw		r0,GQR2_OFFSET(sp)
	mfspr	r0,915
	stw		r0,GQR3_OFFSET(sp)
	mfspr	r0,916
	stw		r0,GQR4_OFFSET(sp)
	mfspr	r0,917
	stw		r0,GQR5_OFFSET(sp)
	mfspr	r0,918
	stw		r0,GQR6_OFFSET(sp)
	mfspr	r0,919
	stw		r0,GQR7_OFFSET(sp)
	stmw	r13,GPR13_OFFSET(sp)
	addi	r3,sp,0x08
	b		c_default_exceptionhandler

1:	// disable EE and RI before restoring SRR0/SRR1
	mfmsr	r0
	rlwinm	r0,r0,0,17,15
	rlwinm	r0,r0,0,31,29
	mtmsr	r0
	isync

	lwz		r0,CR_OFFSET(sp)
	mtcr	r0
	lwz		r0,LR_OFFSET(sp)
	mtlr	r0
	lwz		r0,CTR_OFFSET(sp)
	mtctr	r0
	lwz		r0,XER_OFFSET(sp)
	mtxer	r0
	lwz		r0,SRR0_OFFSET(sp)
	mtsrr0	r0
	lwz		r0,SRR1_OFFSET(sp)
	rlwinm	r0,r0,0,19,17
	mtsrr1	r0
	lwz		r12,GPR12_OFFSET(sp)
	lwz		r11,GPR11_OFFSET(sp)
	lwz		r10,GPR10_OFFSET(sp)
	lwz		r9,GPR9_OFFSET(sp)
	lwz		r8,GPR8_OFFSET(sp)
	lwz		r7,GPR7_OFFSET(sp)
	lwz		r6,GPR6_OFFSET(sp)
	lwz		r5,GPR5_OFFSET(sp)
	lwz		r4,GPR4_OFFSET(sp)
	lwz		r3,GPR3_OFFSET(sp)
	lwz		r2,GPR2_OFFSET(sp)
	lwz		r0,GPR0_OFFSET(sp)
	addi	sp,sp,EXCEPTION_FRAME_END
	rfi
#endif
