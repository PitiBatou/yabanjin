/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The SH-2 check, Yabanjin's side on x86-64 (build.sh x64): into the recompiler's code for one
   slice, as yab_enter.s does on AArch64. It pushes the frame DynarecRunSlice does, so the
   slice's end (slice_exit_master, slice_exit_slave in linkage_x64.s) returns from here. */

/* offsets in dynarec_local, as linkage_x64.s's */
DL_MASTER_CC = 152
DL_MASTER_IP = 160
DL_SLAVE_CC = 256
DL_SLAVE_IP = 264

	.text
/* void sh2check_enter(int slave, int cycles): runs that CPU's compiled code from its saved
   address until a cycle check finds the cycles used up. Every register compiled code may
   allocate, and the code generator's scratch registers, hold junk on the way in: a slice's end
   leaves nothing in them the code may use. The stack pointer is a multiple of 16 in compiled
   code. */
	.global	sh2check_enter
	.type	sh2check_enter, @function
sh2check_enter:
	push	%rbp
	push	%rbx
	push	%r12
	push	%r13
	push	%r14
	push	%r15
	sub	$8, %rsp
	test	%edi, %edi
	jnz	1f
	mov	dynarec_local+DL_MASTER_CC(%rip), %r15d
	mov	dynarec_local+DL_MASTER_IP(%rip), %rax
	jmp	2f
1:	mov	dynarec_local+DL_SLAVE_CC(%rip), %r15d
	mov	dynarec_local+DL_SLAVE_IP(%rip), %rax
2:	sub	%esi, %r15d
	mov	%rax, (%rsp)
	mov	$0xFFFFFFFFDEA0FFFF, %rax
	mov	$0xFFFFFFFFDEA1FFFF, %rsi
	mov	$0xFFFFFFFFDEA2FFFF, %rdx
	mov	$0xFFFFFFFFDEA3FFFF, %rcx
	mov	$0xFFFFFFFFDEA4FFFF, %rbx
	mov	$0xFFFFFFFFDEA5FFFF, %rbp
	mov	$0xFFFFFFFFDEA6FFFF, %r12
	mov	$0xFFFFFFFFDEA7FFFF, %r13
	mov	$0xFFFFFFFFDEA8FFFF, %r14
	mov	$0xFFFFFFFFDEA9FFFF, %r8
	mov	$0xFFFFFFFFDEACFFFF, %r9
	mov	$0xFFFFFFFFDEB0FFFF, %rdi
	mov	$0xFFFFFFFFDEB1FFFF, %r11
	mov	$0xFFFFFFFFDEB2FFFF, %r10
	push	$0x8C6 /* the flags: zero, sign and overflow set */
	popf
	jmp	*(%rsp)
	.size	sh2check_enter, .-sh2check_enter

	.section	.note.GNU-stack,"",@progbits
