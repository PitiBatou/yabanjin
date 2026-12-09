/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Yabause - linkage_arm.s                                               *
 *   Copyright (C) 2009-2011 Ari64                                         *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.          *
 * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */
	/*.cpu arm9tdmi*/
       /* .fpu softvfp
	.eabi_attribute 20, 1
	.eabi_attribute 21, 1
	.eabi_attribute 23, 3
	.eabi_attribute 24, 1
	.eabi_attribute 25, 1
	.eabi_attribute 26, 2
	.eabi_attribute 30, 6
       .eabi_attribute 18, 4*/
	.file	"linkage_arm.s"
	.global	sh2_dynarec_target
	.global	dynarec_local
	.global	master_reg
	.global	master_cc
	.global	master_pc
	.global	master_ip
	.global	slave_reg
	.global	slave_cc
	.global	slave_pc
	.global	slave_ip
	.global	mini_ht_master
	.global	mini_ht_slave
	.global	restore_candidate
	.global	memory_map
	.global	rccount
	.bss
	.align	12
	.type	sh2_dynarec_target, %object
	.size	sh2_dynarec_target, 8388608
sh2_dynarec_target:
	.space	8388608
	.align	4
	.type	dynarec_local, %object
	.size	dynarec_local, 64
dynarec_local:
	.space	64+88+12+88+12+28+256+256+512+4194304
master_reg = dynarec_local + 64
	.type	master_reg, %object
	.size	master_reg, 88
master_cc = master_reg + 88
	.type	master_cc, %object
	.size	master_cc, 4
master_pc = master_cc + 4
	.type	master_pc, %object
	.size	master_pc, 4
master_ip = master_pc + 4
	.type	master_ip, %object
	.size	master_ip, 4
slave_reg = master_ip + 4
	.type	slave_reg, %object
	.size	slave_reg, 88
slave_cc = slave_reg + 88
	.type	slave_cc, %object
	.size	slave_cc, 4
slave_pc = slave_cc + 4
	.type	slave_pc, %object
	.size	slave_pc, 4
slave_ip = slave_pc + 4
	.type	slave_ip, %object
	.size	slave_ip, 4

m68kcenticycles = slave_ip + 4
	.type	m68kcenticycles, %object
	.size	m68kcenticycles, 4
m68kcycles = m68kcenticycles + 4
	.type	m68kcycles, %object
	.size	m68kcycles, 4
decilinecount = m68kcycles + 4
	.type	decilinecount, %object
	.size	decilinecount, 4
decilinecycles = decilinecount + 4
	.type	decilinecycles, %object
	.size	decilinecycles, 4
sh2cycles = decilinecycles + 4
	.type	sh2cycles, %object
	.size	sh2cycles, 4
scucycles = sh2cycles + 4
	.type	scucycles, %object
	.size	scucycles, 4
rccount = scucycles + 4
	.type	rccount, %object
	.size	rccount, 4

mini_ht_master = rccount + 4
	.type	mini_ht_master, %object
	.size	mini_ht_master, 256
mini_ht_slave = mini_ht_master + 256
	.type	mini_ht_slave, %object
	.size	mini_ht_slave, 256
restore_candidate = mini_ht_slave + 256
	.type	restore_candidate, %object
	.size	restore_candidate, 512
memory_map = restore_candidate + 512
	.type	memory_map, %object
	.size	memory_map, 4194304

	.text
	.align	2
/* int DynarecRunSlice(int slave, u32 cycles): one SH-2's slice for the frame loop in C
   (YabauseDynarecOneFrameExecC). Generated code ends the slice in slice_exit_master or
   slice_exit_slave, which return to the caller from here: generated code keeps sp. fp holds
   dynarec_local, r10 the cycle count. */
	.global	DynarecRunSlice
	.type	DynarecRunSlice, %function
DynarecRunSlice:
	stmfd	sp!, {r4, r5, r6, r7, r8, r9, sl, fp, ip, lr} /* ten words: sp stays 8-byte aligned */
	ldr	fp, .dlptr
	sub	fp, fp, #28
	mov	r6, r1 /* cycles of this slice */
	ldr	r8, .nioptr
	ldr	r9, .csh2ptr
	ldr	r8, [r8] /* NumberOfInterruptsOffset */
	tst	r0, r0
	bne	1f
	ldr	r7, .msh2ptr
	ldr	r2, .damptr
	ldr	r3, .mmc0ptr
	ldr	r7, [r7] /* MSH2 */
	ldr	r2, [r2] /* dataarray_map[0]: the master's data array */
	str	r7, [r9] /* CurrentSH2 */
	str	r2, [r3] /* memory_map[0xC0000] */
	ldr	r12, [r7, r8]
	tst	r12, r12
	blne	DynarecMasterHandleInterrupts
	ldr	r10, [fp, #master_cc-dynarec_local]
	ldr	r14, [fp, #master_ip-dynarec_local]
	sub	r10, r10, r6
	mov	pc, r14
1:	ldr	r7, .ssh2ptr
	ldr	r2, .damptr
	ldr	r3, .mmc0ptr
	ldr	r7, [r7] /* SSH2 */
	ldr	r2, [r2, #4] /* dataarray_map[1]: the slave's data array */
	str	r7, [r9] /* CurrentSH2 */
	str	r2, [r3] /* memory_map[0xC0000] */
	ldr	r12, [r7, r8]
	tst	r12, r12
	blne	DynarecSlaveHandleInterrupts
	ldr	r10, [fp, #slave_cc-dynarec_local]
	ldr	r4, [fp, #slave_ip-dynarec_local]
	sub	r10, r10, r6
	mov	pc, r4
	.size	DynarecRunSlice, .-DynarecRunSlice

/* The master's slice ends (bl from generated code: its resume address in lr) */
	.global	slice_exit_master
	.type	slice_exit_master, %function
slice_exit_master:
	str	r10, [fp, #master_cc-dynarec_local]
	str	r14, [fp, #master_ip-dynarec_local]
	b	slice_return
	.size	slice_exit_master, .-slice_exit_master

/* The slave's slice ends (b from generated code: its resume address in r8) */
	.global	slice_exit_slave
	.type	slice_exit_slave, %function
slice_exit_slave:
	str	r10, [fp, #slave_cc-dynarec_local]
	str	r8, [fp, #slave_ip-dynarec_local]
slice_return:
	ldmfd	sp!, {r4, r5, r6, r7, r8, r9, sl, fp, ip, pc}
	.size	slice_exit_slave, .-slice_exit_slave

.dlptr:
	.word	dynarec_local+28
.msh2ptr:
	.word	MSH2
.ssh2ptr:
	.word	SSH2
.nioptr:
	.word	NumberOfInterruptsOffset
.csh2ptr:
	.word	CurrentSH2
.damptr:
	.word	dataarray_map
.mmc0ptr:
	.word	memory_map+0x300000 /* &memory_map[0xC0000000>>12] */
.ccptr:
	.word	cached_code

	.align	2
	.global	dyna_linker
	.type	dyna_linker, %function
dyna_linker:
	/* r0 = virtual target address */
	/* r1 = instruction to patch */
	mov	r6, #2048
	ldr	r3, .jiptr
	mvn	r2, #0x20000
	ldr	r7, [r1]
	sub	r6, r6, #1
	and	r2, r2, r0, lsr #12
	and	r6, r6, r0, lsr #12
	cmp	r2, #1024
	add	r12, r7, #2
	orrcs	r2, r6, #1024
	ldr	r5, [r3, r2, lsl #2]
	lsl	r12, r12, #8
	/* jump_in lookup */
.B1:
	movs	r4, r5
	beq	.B3
	ldr	r3, [r5]
	ldr	r5, [r4, #12]
	teq	r3, r0
	bne	.B1
	ldr	r4, [r4, #8]
.B2:
	mov	r5, r1
	add	r1, r1, r12, asr #6
	teq	r1, r4
	moveq	pc, r4 /* Stale i-cache */
	bl	add_link
	/* The branch's 24-bit offset, (target - (branch + 8)) / 4, masked before it goes in, so that a
	   target at branch + 4 (offset -1) cannot borrow into the condition and opcode bits */
	sub	r2, r4, r5
	sub	r2, r2, #8
	and	r1, r7, #0xff000000
	lsl	r2, r2, #6
	orr	r1, r1, r2, lsr #8
	str	r1, [r5]
	mov	pc, r4
.B3:
	/* hash_table lookup */
	ldr	r3, .jdptr
	eor	r4, r0, r0, lsl #16
	ldr	r6, .htptr
	lsr	r4, r4, #12
	bic	r4, r4, #15
	ldr	r5, [r3, r2, lsl #2]
	ldr	r7, [r6, r4]!
	teq	r7, r0
	ldreq	pc, [r6, #4]
	ldr	r7, [r6, #8]
	teq	r7, r0
	ldreq	pc, [r6, #12]
	/* jump_dirty lookup */
.B6:
	movs	r4, r5
	beq	.B8
	ldr	r3, [r5]
	ldr	r5, [r4, #12]
	teq	r3, r0
	bne	.B6
.B7:
	ldr	r1, [r4, #8]
	/* hash_table insert */
	ldr	r2, [r6]
	ldr	r3, [r6, #4]
	str	r0, [r6]
	str	r1, [r6, #4]
	str	r2, [r6, #8]
	str	r3, [r6, #12]
	mov	pc, r1
.B8:
	mov	r4, r0
	mov	r5, r1
	bl	sh2_recompile_block
	tst	r0, r0
	mov	r0, r4
	mov	r1, r5
	beq	dyna_linker
	/* shouldn't happen */
	b	.-8
.jiptr:
	.word	jump_in
.jdptr:
	.word	jump_dirty
.htptr:
	.word	hash_table
	.align	2
	.global	jump_vaddr_r0_master
	.type	jump_vaddr_r0_master, %function
jump_vaddr_r0_master:
	eor	r2, r0, r0, lsl #16
	b	jump_vaddr
	.size	jump_vaddr_r0_master, .-jump_vaddr_r0_master
	.global	jump_vaddr_r1_master
	.type	jump_vaddr_r1_master, %function
jump_vaddr_r1_master:
	eor	r2, r1, r1, lsl #16
	mov	r0, r1
	b	jump_vaddr
	.size	jump_vaddr_r1_master, .-jump_vaddr_r1_master
	.global	jump_vaddr_r2_master
	.type	jump_vaddr_r2_master, %function
jump_vaddr_r2_master:
	mov	r0, r2
	eor	r2, r2, r2, lsl #16
	b	jump_vaddr
	.size	jump_vaddr_r2_master, .-jump_vaddr_r2_master
	.global	jump_vaddr_r3_master
	.type	jump_vaddr_r3_master, %function
jump_vaddr_r3_master:
	eor	r2, r3, r3, lsl #16
	mov	r0, r3
	b	jump_vaddr
	.size	jump_vaddr_r3_master, .-jump_vaddr_r3_master
	.global	jump_vaddr_r4_master
	.type	jump_vaddr_r4_master, %function
jump_vaddr_r4_master:
	eor	r2, r4, r4, lsl #16
	mov	r0, r4
	b	jump_vaddr
	.size	jump_vaddr_r4_master, .-jump_vaddr_r4_master
	.global	jump_vaddr_r5_master
	.type	jump_vaddr_r5_master, %function
jump_vaddr_r5_master:
	eor	r2, r5, r5, lsl #16
	mov	r0, r5
	b	jump_vaddr
	.size	jump_vaddr_r5_master, .-jump_vaddr_r5_master
	.global	jump_vaddr_r6_master
	.type	jump_vaddr_r6_master, %function
jump_vaddr_r6_master:
	eor	r2, r6, r6, lsl #16
	mov	r0, r6
	b	jump_vaddr
	.size	jump_vaddr_r6_master, .-jump_vaddr_r6_master
	.global	jump_vaddr_r7_master
	.type	jump_vaddr_r7_master, %function
jump_vaddr_r7_master:
	eor	r2, r7, r7, lsl #16
	mov	r0, r7
	b	jump_vaddr
	.size	jump_vaddr_r7_master, .-jump_vaddr_r7_master
	.global	jump_vaddr_r8_master
	.type	jump_vaddr_r8_master, %function
jump_vaddr_r8_master:
	eor	r2, r8, r8, lsl #16
	mov	r0, r8
	b	jump_vaddr
	.size	jump_vaddr_r8_master, .-jump_vaddr_r8_master
	.global	jump_vaddr_r9_master
	.type	jump_vaddr_r9_master, %function
jump_vaddr_r9_master:
	eor	r2, r9, r9, lsl #16
	mov	r0, r9
	b	jump_vaddr
	.size	jump_vaddr_r9_master, .-jump_vaddr_r9_master
	.global	jump_vaddr_r12_master
	.type	jump_vaddr_r12_master, %function
jump_vaddr_r12_master:
	eor	r2, r12, r12, lsl #16
	mov	r0, r12
	b	jump_vaddr
	.size	jump_vaddr_r12_master, .-jump_vaddr_r12_master
	.global	jump_vaddr_r0_slave
	.type	jump_vaddr_r0_slave, %function
jump_vaddr_r0_slave:
	add	r0, r0, #1
	b	jump_vaddr_slave
	.size	jump_vaddr_r0_slave, .-jump_vaddr_r0_slave
	.global	jump_vaddr_r1_slave
	.type	jump_vaddr_r1_slave, %function
jump_vaddr_r1_slave:
	add	r0, r1, #1
	b	jump_vaddr_slave
	.size	jump_vaddr_r1_slave, .-jump_vaddr_r1_slave
	.global	jump_vaddr_r2_slave
	.type	jump_vaddr_r2_slave, %function
jump_vaddr_r2_slave:
	add	r0, r2, #1
	b	jump_vaddr_slave
	.size	jump_vaddr_r2_slave, .-jump_vaddr_r2_slave
	.global	jump_vaddr_r3_slave
	.type	jump_vaddr_r3_slave, %function
jump_vaddr_r3_slave:
	add	r0, r3, #1
	b	jump_vaddr_slave
	.size	jump_vaddr_r3_slave, .-jump_vaddr_r3_slave
	.global	jump_vaddr_r4_slave
	.type	jump_vaddr_r4_slave, %function
jump_vaddr_r4_slave:
	add	r0, r4, #1
	b	jump_vaddr_slave
	.size	jump_vaddr_r4_slave, .-jump_vaddr_r4_slave
	.global	jump_vaddr_r5_slave
	.type	jump_vaddr_r5_slave, %function
jump_vaddr_r5_slave:
	add	r0, r5, #1
	b	jump_vaddr_slave
	.size	jump_vaddr_r5_slave, .-jump_vaddr_r5_slave
	.global	jump_vaddr_r6_slave
	.type	jump_vaddr_r6_slave, %function
jump_vaddr_r6_slave:
	add	r0, r6, #1
	b	jump_vaddr_slave
	.size	jump_vaddr_r6_slave, .-jump_vaddr_r6_slave
	.global	jump_vaddr_r7_slave
	.type	jump_vaddr_r7_slave, %function
jump_vaddr_r7_slave:
	add	r0, r7, #1
	b	jump_vaddr_slave
	.size	jump_vaddr_r7_slave, .-jump_vaddr_r7_slave
	.global	jump_vaddr_r8_slave
	.type	jump_vaddr_r8_slave, %function
jump_vaddr_r8_slave:
	add	r0, r8, #1
	b	jump_vaddr_slave
	.size	jump_vaddr_r8_slave, .-jump_vaddr_r8_slave
	.global	jump_vaddr_r9_slave
	.type	jump_vaddr_r9_slave, %function
jump_vaddr_r9_slave:
	add	r0, r9, #1
	b	jump_vaddr_slave
	.size	jump_vaddr_r9_slave, .-jump_vaddr_r9_slave
	.global	jump_vaddr_r12_slave
	.type	jump_vaddr_r12_slave, %function
jump_vaddr_r12_slave:
	add	r0, r12, #1
	b	jump_vaddr_slave
	.size	jump_vaddr_r12_slave, .-jump_vaddr_r12_slave
	.global	jump_vaddr_slave
	.type	jump_vaddr_slave, %function
jump_vaddr_slave:
	/* r0 = the slave's key, pc + 1 (pc is even). Hash the key itself, as the
	   master path and the C side do (ht_index() in sh2_dynarec.c, also
	   dyna_linker below): adding 0x10000 to the master's hash instead gave
	   another bin whenever address bit 16 was set, so those lookups always
	   missed and walked jump_in. Falls through into jump_vaddr. */
	eor	r2, r0, r0, lsl #16
	.size	jump_vaddr_slave, .-jump_vaddr_slave
	.global	jump_vaddr
	.type	jump_vaddr, %function
jump_vaddr:
	ldr	r1, .htptr
	mvn	r3, #15
	and	r2, r3, r2, lsr #12
	ldr	r2, [r1, r2]!
	teq	r2, r0
	ldreq	pc, [r1, #4]
	ldr	r2, [r1, #8]
	teq	r2, r0
	ldreq	pc, [r1, #12]
	bl	get_addr
	mov	pc, r0
	.size	jump_vaddr, .-jump_vaddr
	.align	2
	.global	verify_code
	.type	verify_code, %function
verify_code:
	/* r1 = source */
	/* r2 = target */
	/* r3 = length */
	tst	r3, #4
	mov	r4, #0
	add	r3, r1, r3
	mov	r5, #0
	ldrne	r4, [r1], #4
	mov	r12, #0
	ldrne	r5, [r2], #4
	teq	r1, r3
	beq	.D3
.D2:
	ldr	r7, [r1], #4
	eor	r9, r4, r5
	ldr	r8, [r2], #4
	orrs	r9, r9, r12
	bne	.D4
	ldr	r4, [r1], #4
	eor	r12, r7, r8
	ldr	r5, [r2], #4
	cmp	r1, r3
	bcc	.D2
	teq	r7, r8
.D3:
	teqeq	r4, r5
.D4:
	moveq	pc, lr
.D5:
	bl	get_addr
	mov	pc, r0
	.size	verify_code, .-verify_code


	.align	2
	.global	div1
	.type	div1, %function
div1:
	/* r0 = dividend (Rn), r1 = divisor (Rm), r2 = SR; returns Rn in r0 and
	   SR in r2. As sh2int.c: q = old bit 31 of Rn, Rn = Rn<<1 | T, then
	   Rn -= Rm if old Q == M (q ^= borrow) else Rn += Rm (q ^= carry),
	   Q = q ^ M, T = (Q == M) */
	lsrs	r3, r2, #1 /* carry = T */
	adcs	r0, r0, r0 /* rn=(rn<<1)+T, carry = old bit 31 */
	mov	r3, #0
	adc	r3, r3, #0 /* q */
	eor	r4, r2, r2, lsr #1 /* bit 8: old Q ^ M */
	tst	r4, #0x100
	bne	1f
	subs	r0, r0, r1
	eorcc	r3, r3, #1 /* borrow */
	b	2f
1:
	adds	r0, r0, r1
	eorcs	r3, r3, #1 /* carry */
2:
	tst	r2, #0x200
	eorne	r3, r3, #1 /* Q = q ^ M */
	bic	r2, r2, #0x100
	bic	r2, r2, #1
	orr	r2, r2, r3, lsl #8
	eor	r4, r3, r2, lsr #9 /* bit 0: Q ^ M */
	and	r4, r4, #1
	eor	r4, r4, #1
	orr	r2, r2, r4 /* T = (Q == M) */
	mov	pc, lr
	.size	div1, .-div1

	.align	2
	.global	macl
	.type	macl, %function
macl:
	/* r4 = sr */
	/* r5 = multiplicand address */
	/* r6 = multiplicand address */
	/* r0 = return MACL */
	/* r1 = return MACH */
	/* Operands in mapped memory (work RAM, BIOS, the data array) are read
	   directly, as generated loads do: memory_map[addr>>12] >= 0 gives the
	   host address addr + entry*4, a long there is stored halfword-swapped.
	   Anything else goes through DynarecReadLong, in the same order. */
	push	{r2-r4, r7-r12, lr} /* every register but the results (r0, r1) and the two addresses (r5, r6) is kept: r10 is the cycle count, and a delay slot relies on it */
	mov	r8, r0 /* MACL */
	mov	r9, r1 /* MACH */
	ldr	r2, .macmmptr
	lsr	r3, r6, #12
	ldr	r3, [r2, r3, lsl #2]
	tst	r3, r3
	bmi	1f
	ldr	r10, [r6, r3, lsl #2]
	ror	r10, r10, #16
	b	2f
1:
	mov	r0, r6
	bl	DynarecReadLong
	mov	r10, r0
	ldr	r2, .macmmptr
2:
	lsr	r3, r5, #12
	ldr	r3, [r2, r3, lsl #2]
	tst	r3, r3
	bmi	3f
	ldr	r12, [r5, r3, lsl #2]
	ror	r12, r12, #16
	b	4f
3:
	mov	r0, r5
	bl	DynarecReadLong
	mov	r12, r0
4:
	add	r5, r5, #4
	add	r6, r6, #4
	mov	r0, r8
	mov	r1, r9
	smlal	r0, r1, r10, r12
	tst	r4, #2
	popeq	{r2-r4, r7-r12, pc}
macl_saturation:
	/* S=1: a sum outside 48 bits is limited towards the sign of the
	   product (the manual's text, and Mednafen), also when the 64-bit sum
	   wrapped */
	add	r7, r1, #0x8000
	cmp	r7, #0x10000
	poplo	{r2-r4, r7-r12, pc} /* MACH within -0x8000..0x7FFF */
	teq	r10, r12
	mov	r7, #0x8000
	movmi	r0, #0
	rsbmi	r1, r7, #0 /* 0xFFFF8000 */
	mvnpl	r0, #0
	subpl	r1, r7, #1 /* 0x00007FFF */
	pop	{r2-r4, r7-r12, pc}
	.size	macl, .-macl

	.align	2
	.global	macw
	.type	macw, %function
macw:
	/* r4 = sr */
	/* r5 = multiplicand address */
	/* r6 = multiplicand address */
	/* r0 = return MACL */
	/* r1 = return MACH */
	/* direct reads for mapped memory as in macl; a word is stored as is */
	push	{r2-r4, r7-r12, lr} /* every register but the results (r0, r1) and the two addresses (r5, r6) is kept: r10 is the cycle count, and a delay slot relies on it */
	mov	r8, r0 /* MACL */
	mov	r9, r1 /* MACH */
	ldr	r2, .macmmptr
	lsr	r3, r6, #12
	ldr	r3, [r2, r3, lsl #2]
	tst	r3, r3
	bmi	1f
	add	r3, r6, r3, lsl #2
	ldrh	r10, [r3]
	lsl	r10, r10, #16
	b	2f
1:
	mov	r0, r6
	bl	DynarecReadWord
	/*sxth	r10, r0*/
	lsl	r10, r0, #16
	ldr	r2, .macmmptr
2:
	lsr	r3, r5, #12
	ldr	r3, [r2, r3, lsl #2]
	tst	r3, r3
	bmi	3f
	add	r3, r5, r3, lsl #2
	ldrh	r12, [r3]
	b	4f
3:
	mov	r0, r5
	bl	DynarecReadWord
	mov	r12, r0
4:
	add	r5, r5, #2
	add	r6, r6, #2
	lsl	r12, r12, #16
	/*sxth	r12, r0*/
	mov	r0, r8
	mov	r1, r9
	asr	r10, r10, #16
	asr	r12, r12, #16
	tst	r4, #2
	bne	macw_saturation
	smlal	r0, r1, r10, r12
	pop	{r2-r4, r7-r12, pc}
macw_saturation:
	/* S=1: MACL alone takes the sum; on overflow it is limited towards the
	   sign of the product and bit 0 of MACH is set (the manual's text, and
	   Mednafen) */
	mul	r7, r10, r12
	adds	r0, r0, r7
	popvc	{r2-r4, r7-r12, pc}
	orr	r1, r1, #1
	cmp	r7, #0
	mvnge	r0, #0x80000000 /* 0x7FFFFFFF */
	movlt	r0, #0x80000000
	pop	{r2-r4, r7-r12, pc}
	.size	macw, .-macw
.macmmptr:
	.word	memory_map

	.align	2
	.global	master_handle_bios
	.type	master_handle_bios, %function
master_handle_bios:
	/*movw	r1, #:lower16:MSH2*/
	str	r0, [fp, #master_pc-dynarec_local]
	/*movt	r1, #:upper16:MSH2*/
	ldr	r1, .msh2ptr
	str	r10, [fp, #master_cc-dynarec_local]
	str	r14, [fp, #master_ip-dynarec_local]
	ldr	r0, [r1] /* MSH2 */
	bl	BiosHandleFunc
	ldr	r14, [fp, #master_ip-dynarec_local]
	ldr	r10, [fp, #master_cc-dynarec_local]
	mov	pc, lr
	.size	master_handle_bios, .-master_handle_bios

	.align	2
	.global	slave_handle_bios
	.type	slave_handle_bios, %function
slave_handle_bios:
	/*movw	r1, #:lower16:SSH2*/
	str	r0, [fp, #slave_pc-dynarec_local]
	/*movt	r1, #:upper16:SSH2*/
	ldr	r1, .ssh2ptr
	str	r10, [fp, #slave_cc-dynarec_local]
	str	r14, [fp, #slave_ip-dynarec_local]
	ldr	r0, [r1] /* SSH2 */
	bl	BiosHandleFunc
	ldr	r14, [fp, #slave_ip-dynarec_local]
	ldr	r10, [fp, #slave_cc-dynarec_local]
	mov	pc, lr
	.size	slave_handle_bios, .-slave_handle_bios

/* __clear_cache syscall for Linux OS with broken libraries */
	.align	2
	.global	clear_cache
	.type	clear_cache, %function
clear_cache:
	push	{r7, lr}
	mov	r7, #2
	mov	r2, #0
	orr	r7, #0xf0000
	svc	0x00000000
	pop	{r7, pc}
	.size	clear_cache, .-clear_cache

	.align	2
	.global	breakpoint
	.type	breakpoint, %function
breakpoint:
	/* Set breakpoint here for debugging */
	mov	pc, lr
	.size	breakpoint, .-breakpoint
	.section	.note.GNU-stack,"",%progbits
