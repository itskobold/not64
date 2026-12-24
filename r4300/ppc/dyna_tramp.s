/* Wii64 - dyna_tramp.s
 *
 * Called by recompiled code (bl, with r3 = the MIPS address and r28 = the size of a store to
 * a constant address that may hold recompiled code) to free that code without disturbing
 * the register cache: unlike a plain C call, every volatile register the cache may hold
 * (r3-r12, f1-f13) and the CR survive. The caller restores its own LR from 12(r1).
 */

	.section	.text.dyna_invalidate_saveall,"ax",@progbits
	.globl	dyna_invalidate_saveall
dyna_invalidate_saveall:
	stwu	1,-176(1)
	mflr	0
	stw		0,180(1)
	mfcr	0
	stw		0,8(1)
	stw		3,12(1)
	stw		4,16(1)
	stw		5,20(1)
	stw		6,24(1)
	stw		7,28(1)
	stw		8,32(1)
	stw		9,36(1)
	stw		10,40(1)
	stw		11,44(1)
	stw		12,48(1)
	stfd	1,56(1)
	stfd	2,64(1)
	stfd	3,72(1)
	stfd	4,80(1)
	stfd	5,88(1)
	stfd	6,96(1)
	stfd	7,104(1)
	stfd	8,112(1)
	stfd	9,120(1)
	stfd	10,128(1)
	stfd	11,136(1)
	stfd	12,144(1)
	stfd	13,152(1)

	/* The size: r4 can't carry it in, it may hold a cached MIPS register */
	mr		4,28
	bl		invalidate_range

	lfd		13,152(1)
	lfd		12,144(1)
	lfd		11,136(1)
	lfd		10,128(1)
	lfd		9,120(1)
	lfd		8,112(1)
	lfd		7,104(1)
	lfd		6,96(1)
	lfd		5,88(1)
	lfd		4,80(1)
	lfd		3,72(1)
	lfd		2,64(1)
	lfd		1,56(1)
	lwz		12,48(1)
	lwz		11,44(1)
	lwz		10,40(1)
	lwz		9,36(1)
	lwz		8,32(1)
	lwz		7,28(1)
	lwz		6,24(1)
	lwz		5,20(1)
	lwz		4,16(1)
	lwz		3,12(1)
	lwz		0,8(1)
	mtcr	0
	lwz		0,180(1)
	mtlr	0
	addi	1,1,176
	blr


/* unsigned int dyna_enter(PowerPC_func* func, PowerPC_instr* code, void* rdram,
 *                         PowerPC_instr** link_branch, PowerPC_func** last_func)
 *
 * Runs recompiled code from code (in func) until it returns to the trampoline,
 * and returns the MIPS address it returned. The recompiled code may use every
 * register but r1, r2 and r13 (r29 = rdram, r30 = the func running, r31 = 0
 * on entry): this saves the non-volatile ones and the CR around it, which C
 * can't express without pinning every register (GCC miscompiled that).
 * *last_func gets the func that returned, and *link_branch the blrl it
 * returned through (a jump that can be linked), or NULL.
 *
 * Frame: 0 back chain, 4 LR save of callees, 8 CR, 12 link_branch,
 * 16 last_func, 20-91 r14-r31, 96-239 f14-f31.
 */
	.section	.text.dyna_enter,"ax",@progbits
	.globl	dyna_enter
dyna_enter:
	stwu	1,-240(1)
	mflr	0
	stw		0,244(1)
	mfcr	0
	stw		0,8(1)
	stw		6,12(1)
	stw		7,16(1)
	stmw	14,20(1)
	stfd	14,96(1)
	stfd	15,104(1)
	stfd	16,112(1)
	stfd	17,120(1)
	stfd	18,128(1)
	stfd	19,136(1)
	stfd	20,144(1)
	stfd	21,152(1)
	stfd	22,160(1)
	stfd	23,168(1)
	stfd	24,176(1)
	stfd	25,184(1)
	stfd	26,192(1)
	stfd	27,200(1)
	stfd	28,208(1)
	stfd	29,216(1)
	stfd	30,224(1)
	stfd	31,232(1)

	mr		30,3
	mtctr	4
	mr		29,5
	li		31,0
	/* The recompiled code returns with blr (lr = its return address,
	   reloaded from 12(r1)) or blrl from a jump that can be linked */
	bl		1f
	mflr	6
	lwz		5,12(1)
	addi	1,1,8
	li		4,0
	cmplw	6,5
	beq		2f
	addi	4,6,-4
2:	lwz		7,12(1)
	stw		4,0(7)
	lwz		7,16(1)
	stw		30,0(7)

	lfd		31,232(1)
	lfd		30,224(1)
	lfd		29,216(1)
	lfd		28,208(1)
	lfd		27,200(1)
	lfd		26,192(1)
	lfd		25,184(1)
	lfd		24,176(1)
	lfd		23,168(1)
	lfd		22,160(1)
	lfd		21,152(1)
	lfd		20,144(1)
	lfd		19,136(1)
	lfd		18,128(1)
	lfd		17,120(1)
	lfd		16,112(1)
	lfd		15,104(1)
	lfd		14,96(1)
	lmw		14,20(1)
	lwz		0,8(1)
	mtcr	0
	lwz		0,244(1)
	mtlr	0
	addi	1,1,240
	blr

	/* The recompiled code's frame: its return address at 12(r1) */
1:	stwu	1,-8(1)
	mflr	0
	stw		0,12(1)
	bctr
