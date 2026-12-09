/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The SH-2 check, Yabanjin's side: into the recompiler's code for one slice. It pushes the frame
   DynarecRunSlice does, so the slice's end (slice_exit_master, slice_exit_slave in
   linkage_arm64.s) returns from here. */

/* offsets in dynarec_local, as linkage_arm64.s's */
DL_MASTER_CC = 152
DL_MASTER_IP = 160
DL_SLAVE_CC = 256
DL_SLAVE_IP = 264

	.text
	.align	2
/* void sh2check_enter(int slave, int cycles): runs that CPU's compiled code from its saved
   address until a cycle check finds the cycles used up. Every register compiled code may
   allocate, and the code generator's scratch registers, hold junk on the way in: a slice's end
   leaves nothing in them the code may use. */
	.global	sh2check_enter
	.type	sh2check_enter, %function
sh2check_enter:
	stp	x29, x30, [sp, #-96]!
	mov	x29, sp
	stp	x19, x20, [sp, #16]
	stp	x21, x22, [sp, #32]
	stp	x23, x24, [sp, #48]
	stp	x25, x26, [sp, #64]
	stp	x27, x28, [sp, #80]
	adrp	x28, dynarec_local
	add	x28, x28, #:lo12:dynarec_local
	cbnz	w0, 1f
	ldr	w25, [x28, #DL_MASTER_CC]
	ldr	x9, [x28, #DL_MASTER_IP]
	b	2f
1:	ldr	w25, [x28, #DL_SLAVE_CC]
	ldr	x9, [x28, #DL_SLAVE_IP]
2:	sub	w25, w25, w1
	mov	x0, #0xFFFFFFFFDEA0FFFF
	mov	x1, #0xFFFFFFFFDEA1FFFF
	mov	x2, #0xFFFFFFFFDEA2FFFF
	mov	x3, #0xFFFFFFFFDEA3FFFF
	mov	x19, #0xFFFFFFFFDEA4FFFF
	mov	x20, #0xFFFFFFFFDEA5FFFF
	mov	x21, #0xFFFFFFFFDEA6FFFF
	mov	x22, #0xFFFFFFFFDEA7FFFF
	mov	x23, #0xFFFFFFFFDEA8FFFF
	mov	x24, #0xFFFFFFFFDEA9FFFF
	mov	x26, #0xFFFFFFFFDEACFFFF
	mov	x10, #0xFFFFFFFFDEB0FFFF
	mov	x11, #0xFFFFFFFFDEB1FFFF
	mov	x12, #0xFFFFFFFFDEB2FFFF
	mov	x13, #0xFFFFFFFFDEB3FFFF
	mov	x14, #0xFFFFFFFFDEB4FFFF
	mov	x15, #0xFFFFFFFFDEB5FFFF
	mov	x16, #0xFFFFFFFFDEB6FFFF
	mov	x17, #0xFFFFFFFFDEB7FFFF
	mov	x30, #0xFFFFFFFFDEBEFFFF
	msr	nzcv, x17
	br	x9
	.size	sh2check_enter, .-sh2check_enter

	.section	.note.GNU-stack,"",%progbits
