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
