/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Yabause - linkage_x64.s                                               *
 *   x86-64 linkage for the SH2 recompiler, after linkage_arm64.s          *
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

/* The frame loop and the helpers of linkage_arm64.s, for the System V
   x86-64 calling convention. Registers in generated code (assem_x64.h): r15
   the cycle count; rax, rsi, rdx, rcx, rbx, rbp, r12, r13, r14, r8 and r9 the
   allocator's; r10, r11 and rdi scratch. The stack pointer is a multiple of
   16 while generated code runs, so a call from it into C needs no adjusting,
   and nothing of the generated code's is on the stack: the master's return
   address is in r11 at its jump to slave_entry, the slave's in r14 at its
   jump to cc_interrupt. Only the cycle count is
   live when generated code enters the frame loop, so rbx, rbp and r12-r14
   hold values across calls there.

   The core is position independent: every variable is addressed from rip.
   Those defined in C are marked hidden here, so the linker binds the
   references inside the core with or without link.T. */

	.file	"linkage_x64.s"

/* Offsets in dynarec_local (also listed in assem_x64.c) */
DL_MASTER_REG = 64
DL_MASTER_CC = 152
DL_MASTER_PC = 156
DL_MASTER_IP = 160
DL_SLAVE_REG = 168
DL_SLAVE_CC = 256
DL_SLAVE_PC = 260
DL_SLAVE_IP = 264
DL_M68KCENTICYCLES = 272
DL_M68KCYCLES = 276
DL_DECILINECOUNT = 280
DL_DECILINECYCLES = 284
DL_SH2CYCLES = 288
DL_SCUCYCLES = 292
DL_RCCOUNT = 296
DL_MINI_HT_MASTER = 304
DL_MINI_HT_SLAVE = 816
DL_RESTORE_CANDIDATE = 1328
DL_MEMORY_MAP = 1840
DL_SIZE = DL_MEMORY_MAP + 8388608

	.hidden	hash_table
	.hidden	dataarray_map
	.hidden	CurrentSH2
	.hidden	MSH2
	.hidden	SSH2
	.hidden	NumberOfInterruptsOffset
	.hidden	decilinestop_p
	.hidden	decilineusec_p
	.hidden	SH2CycleFrac_p
	.hidden	UsecFrac_p
	.hidden	yabsys_timing_bits
	.hidden	yabsys_timing_mask
	.hidden	linecount_p
	.hidden	vblanklinecount_p
	.hidden	maxlinecount_p
	.hidden	m68k_line_cycles
	.hidden	m68k_owed_decilines
	.hidden	invalidate_count

	.hidden	sh2_dynarec_target
	.hidden	dynarec_local
	.hidden	master_reg
	.hidden	master_cc
	.hidden	master_pc
	.hidden	master_ip
	.hidden	slave_reg
	.hidden	slave_cc
	.hidden	slave_pc
	.hidden	slave_ip
	.hidden	mini_ht_master
	.hidden	mini_ht_slave
	.hidden	restore_candidate
	.hidden	memory_map
	.hidden	rccount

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
	.align	4096
	.type	sh2_dynarec_target, @object
	.size	sh2_dynarec_target, 16777216
sh2_dynarec_target:
	.space	16777216
	.align	16
	.type	dynarec_local, @object
	.size	dynarec_local, DL_SIZE
dynarec_local:
	.space	DL_SIZE
master_reg = dynarec_local + DL_MASTER_REG
	.type	master_reg, @object
	.size	master_reg, 88
master_cc = dynarec_local + DL_MASTER_CC
	.type	master_cc, @object
	.size	master_cc, 4
master_pc = dynarec_local + DL_MASTER_PC
	.type	master_pc, @object
	.size	master_pc, 4
master_ip = dynarec_local + DL_MASTER_IP
	.type	master_ip, @object
	.size	master_ip, 8
slave_reg = dynarec_local + DL_SLAVE_REG
	.type	slave_reg, @object
	.size	slave_reg, 88
slave_cc = dynarec_local + DL_SLAVE_CC
	.type	slave_cc, @object
	.size	slave_cc, 4
slave_pc = dynarec_local + DL_SLAVE_PC
	.type	slave_pc, @object
	.size	slave_pc, 4
slave_ip = dynarec_local + DL_SLAVE_IP
	.type	slave_ip, @object
	.size	slave_ip, 8
rccount = dynarec_local + DL_RCCOUNT
	.type	rccount, @object
	.size	rccount, 4
mini_ht_master = dynarec_local + DL_MINI_HT_MASTER
	.type	mini_ht_master, @object
	.size	mini_ht_master, 512
mini_ht_slave = dynarec_local + DL_MINI_HT_SLAVE
	.type	mini_ht_slave, @object
	.size	mini_ht_slave, 512
restore_candidate = dynarec_local + DL_RESTORE_CANDIDATE
	.type	restore_candidate, @object
	.size	restore_candidate, 512
memory_map = dynarec_local + DL_MEMORY_MAP
	.type	memory_map, @object
	.size	memory_map, 8388608

/* memory_map[0xC0000] (the data array) = dataarray_map[\n] */
.macro map_dataarray n
	mov	dataarray_map+\n*8(%rip), %rax
	mov	%rax, dynarec_local+DL_MEMORY_MAP+0xC0000*8(%rip)
.endm

/* The master's code goes on, with the cycles of this part of the line in
   ebx */
.macro run_master
	mov	MSH2(%rip), %rdi
	mov	NumberOfInterruptsOffset(%rip), %rcx
	mov	%rdi, CurrentSH2(%rip)
	/* the master's data array */
	map_dataarray 0
	cmpl	$0, (%rdi,%rcx)
	jne	master_handle_interrupts
	mov	dynarec_local+DL_MASTER_CC(%rip), %r15d
	sub	%ebx, %r15d
	jmp	*dynarec_local+DL_MASTER_IP(%rip)
.endm

	.text

/* void YabauseDynarecOneFrameExec(int m68kcycles, int m68kcenticycles) */
	.global	YabauseDynarecOneFrameExec
	.type	YabauseDynarecOneFrameExec, @function
YabauseDynarecOneFrameExec:
	push	%rbp
	push	%rbx
	push	%r12
	push	%r13
	push	%r14
	push	%r15
	sub	$8, %rsp /* the stack pointer a multiple of 16 */
	mov	%edi, dynarec_local+DL_M68KCYCLES(%rip)
	mov	%esi, dynarec_local+DL_M68KCENTICYCLES(%rip)
	mov	%edi, m68k_line_cycles(%rip) /* m68k_line_cycles (scsp.c): the owed 68K chunks' lengths */
	mov	%esi, m68k_line_cycles+4(%rip)
	movl	$0, dynarec_local+DL_DECILINECOUNT(%rip)
newline:
	mov	decilinestop_p(%rip), %rax
	mov	yabsys_timing_bits(%rip), %ecx
	mov	SH2CycleFrac_p(%rip), %rsi
	mov	yabsys_timing_mask(%rip), %edx
	mov	(%rax), %eax /* decilinestop */
	lea	(%rax,%rax,4), %edi
	add	%edi, %edi /* cyclesinc=decilinestop*10 */
	shr	%cl, %eax /* decilinecycles = decilinestop>>yabsys_timing_bits */
	mov	%eax, dynarec_local+DL_DECILINECYCLES(%rip)
	lea	(%rax,%rax,8), %r8d /* decilinecycles*9 */
	add	(%rsi), %edi /* cyclesinc+=SH2CycleFrac */
	lea	1(%rdx,%rdx), %edx /* ((YABSYS_TIMING_MASK << 1) | 1) */
	and	%edi, %edx /* SH2CycleFrac &= ... */
	mov	%edx, (%rsi) /* SH2CycleFrac */
	inc	%ecx /* yabsys_timing_bits+1 */
	shr	%cl, %edi /* scucycles */
	mov	%edi, dynarec_local+DL_SCUCYCLES(%rip)
	lea	(%rdi,%rdi), %ebx /* sh2cycles=scucycles*2 */
	sub	%r8d, %ebx /* sh2cycles(full line) -= decilinecycles*9 */
	mov	%ebx, dynarec_local+DL_SH2CYCLES(%rip)
	run_master
/* ebx = cycles of this part of the line */
master_handle_interrupts:
	call	DynarecMasterHandleInterrupts@PLT
	mov	dynarec_local+DL_MASTER_CC(%rip), %r15d
	sub	%ebx, %r15d
	jmp	*dynarec_local+DL_MASTER_IP(%rip)
	.size	YabauseDynarecOneFrameExec, .-YabauseDynarecOneFrameExec

/* The master's slice ends (jmp from generated code, return address in r11):
   run the slave */
	.global	slave_entry
	.type	slave_entry, @function
slave_entry:
	mov	%r11, dynarec_local+DL_MASTER_IP(%rip)
	mov	%r15d, dynarec_local+DL_MASTER_CC(%rip)
	mov	dynarec_local+DL_SH2CYCLES(%rip), %edi
	call	DynarecFRTExec@PLT
	mov	dynarec_local+DL_SLAVE_IP(%rip), %r12
	test	%r12, %r12
	jz	cc_interrupt_master
	mov	dynarec_local+DL_SH2CYCLES(%rip), %ebx
	mov	SSH2(%rip), %rdi
	mov	NumberOfInterruptsOffset(%rip), %rcx
	mov	%rdi, CurrentSH2(%rip)
	/* the slave's data array */
	map_dataarray 1
	cmpl	$0, (%rdi,%rcx)
	jne	slave_handle_interrupts
	mov	dynarec_local+DL_SLAVE_CC(%rip), %r15d
	sub	%ebx, %r15d
	jmp	*%r12
slave_handle_interrupts:
	call	DynarecSlaveHandleInterrupts@PLT
	mov	dynarec_local+DL_SLAVE_CC(%rip), %r15d
	sub	%ebx, %r15d
	jmp	*dynarec_local+DL_SLAVE_IP(%rip)
	.size	slave_entry, .-slave_entry

/* int DynarecRunSlice(int slave, u32 cycles): one SH-2's slice for the frame loop in C
   (YabauseDynarecOneFrameExecC, YAB_CLOOP=1), entered as the loop above enters it. Generated code
   ends the slice in slice_exit_master or slice_exit_slave, which return to the caller from here. */
	.global	DynarecRunSlice
	.type	DynarecRunSlice, @function
DynarecRunSlice:
	push	%rbp
	push	%rbx
	push	%r12
	push	%r13
	push	%r14
	push	%r15
	sub	$8, %rsp /* the stack pointer a multiple of 16 */
	mov	%esi, %ebx /* cycles of this slice */
	test	%edi, %edi
	jnz	2f
	run_master
2:	mov	SSH2(%rip), %rdi
	mov	NumberOfInterruptsOffset(%rip), %rcx
	mov	%rdi, CurrentSH2(%rip)
	/* the slave's data array */
	map_dataarray 1
	cmpl	$0, (%rdi,%rcx)
	jne	slave_handle_interrupts
	mov	dynarec_local+DL_SLAVE_CC(%rip), %r15d
	sub	%ebx, %r15d
	jmp	*dynarec_local+DL_SLAVE_IP(%rip)
	.size	DynarecRunSlice, .-DynarecRunSlice

/* The master's slice ends (jmp from generated code, its resume address in r11) */
	.global	slice_exit_master
	.type	slice_exit_master, @function
slice_exit_master:
	mov	%r11, dynarec_local+DL_MASTER_IP(%rip)
	mov	%r15d, dynarec_local+DL_MASTER_CC(%rip)
	jmp	slice_return
	.size	slice_exit_master, .-slice_exit_master

/* The slave's slice ends (jmp from generated code, its resume address in r14) */
	.global	slice_exit_slave
	.type	slice_exit_slave, @function
slice_exit_slave:
	mov	%r15d, dynarec_local+DL_SLAVE_CC(%rip)
	mov	%r14, dynarec_local+DL_SLAVE_IP(%rip)
slice_return:
	add	$8, %rsp
	pop	%r15
	pop	%r14
	pop	%r13
	pop	%r12
	pop	%rbx
	pop	%rbp
	ret
	.size	slice_exit_slave, .-slice_exit_slave

/* The slave's slice ends (jmp from generated code, return address in r14) */
	.global	cc_interrupt
	.type	cc_interrupt, @function
cc_interrupt:
	mov	%r15d, dynarec_local+DL_SLAVE_CC(%rip)
	mov	%r14, dynarec_local+DL_SLAVE_IP(%rip)
	mov	dynarec_local+DL_SH2CYCLES(%rip), %edi
	call	DynarecFRTExec@PLT
	.size	cc_interrupt, .-cc_interrupt
/* Next part of the line (a tenth), then back to the master */
	.global	cc_interrupt_master
	.type	cc_interrupt_master, @function
cc_interrupt_master:
	/* SCU DMA ends due in the tenth of a line that just ran (scu.c) */
	mov	dynarec_local+DL_DECILINECYCLES(%rip), %edi
	call	ScuDecilineTick@PLT
	/* the 68K runs after every deciline, as in the interpreter's loop (yabause.c): decilines
	   0-8 are owed (m68k_owed_decilines++, scsp.c runs them when due), the line's last one
	   runs at nextline */
	mov	dynarec_local+DL_DECILINECOUNT(%rip), %eax
	cmp	$8, %eax
	ja	.A0
	incl	m68k_owed_decilines(%rip)
.A0:
	mov	dynarec_local+DL_DECILINECYCLES(%rip), %ebx
	cmp	$8, %eax
	lea	1(%rax), %eax
	ja	.A3
	mov	%eax, dynarec_local+DL_DECILINECOUNT(%rip)
	je	.A2
	mov	%ebx, dynarec_local+DL_SH2CYCLES(%rip)
.A1:
	run_master
.A2:
	call	Vdp2HBlankIN@PLT
	jmp	.A1
.A3:
	mov	dynarec_local+DL_SCUCYCLES(%rip), %edi
	add	%edi, %edi /* ScuExec takes SH2 cycles (it halves them itself) */
	call	ScuExec@PLT
	call	Vdp2HBlankOUT@PLT
	call	ScspExec@PLT
	mov	linecount_p(%rip), %r12 /* pointer to linecount */
	mov	vblanklinecount_p(%rip), %rax
	mov	maxlinecount_p(%rip), %rcx
	mov	(%r12), %r14d /* linecount */
	mov	(%rax), %eax /* vblanklinecount */
	mov	(%rcx), %r13d /* maxlinecount */
	inc	%r14d
	movl	$0, dynarec_local+DL_DECILINECOUNT(%rip)
	cmp	%r14d, %eax /* linecount==vblanklinecount ? */
	je	vblankin
	cmp	%r14d, %r13d /* linecount==maxlinecount ? */
	je	1f
	mov	%r14d, (%r12) /* linecount++ */
	jmp	nextline
1:
	call	Vdp2VBlankOUT@PLT
nextline:
	/* finishline */
	/*const u32 usecinc = yabsys.DecilineUsec * 10;*/
	mov	decilineusec_p(%rip), %rax
	mov	UsecFrac_p(%rip), %rbp /* pointer to usecfrac */
	mov	(%rax), %eax /* decilineusec */
	mov	yabsys_timing_bits(%rip), %ecx
	lea	(%rax,%rax,4), %eax
	mov	(%rbp), %edi /* usecfrac */
	lea	(%rdi,%rax,2), %edi /* UsecFrac += yabsys.DecilineUsec * 10 */
	mov	%edi, (%rbp)
	shr	%cl, %edi
	call	SmpcExec@PLT
	/* SmpcExec may modify UsecFrac; must reload it */
	mov	(%rbp), %ebx /* usecfrac */
	mov	yabsys_timing_bits(%rip), %ecx
	mov	%ebx, %edi
	shr	%cl, %edi
	and	yabsys_timing_mask(%rip), %ebx
	call	Cs2Exec@PLT
	mov	%ebx, (%rbp) /* usecfrac */
	call	M68KExecLastDeciline@PLT /* the owed decilines, then the line's last */
	cmp	%r14d, %r13d /* linecount==maxlinecount ? */
	jne	newline
nextframe:
	movl	$0, (%r12) /* linecount=0 */
	mov	dynarec_local+DL_RCCOUNT(%rip), %eax
	lea	dynarec_local+DL_RESTORE_CANDIDATE(%rip), %rcx
	inc	%eax
	and	$0x3f, %eax
	mov	%eax, dynarec_local+DL_RCCOUNT(%rip)
	mov	(%rcx,%rax,4), %ebx
	movl	$0, invalidate_count(%rip) /* invalidate_count=0 */
	test	%ebx, %ebx
	jnz	.A5
.A4:
	add	$8, %rsp
	pop	%r15
	pop	%r14
	pop	%r13
	pop	%r12
	pop	%rbx
	pop	%rbp
	ret
.A5:
	/* Move 'dirty' blocks to the 'clean' list */
	mov	%eax, %ebp
	shl	$5, %ebp
	movl	$0, (%rcx,%rax,4)
.A6:
	test	$1, %ebx
	jz	3f
	mov	%ebp, %edi
	call	clean_blocks@PLT
3:
	shr	$1, %ebx
	inc	%ebp
	test	$31, %ebp
	jnz	.A6
	jmp	.A4
vblankin:
	mov	%r14d, (%r12) /* linecount++ */
	call	SmpcINTBACKEnd@PLT
	call	Vdp2VBlankIN@PLT
	call	CheatDoPatches@PLT
	jmp	nextline
	.size	cc_interrupt_master, .-cc_interrupt_master

/* First time through an external branch: eax = virtual target address,
   rsi = the branch instruction to link */
	.global	dyna_linker
	.type	dyna_linker, @function
dyna_linker:
	mov	%eax, %edi
	call	DynarecLink@PLT
	jmp	*%rax
	.size	dyna_linker, .-dyna_linker

/* Jump to the virtual address in a register (jump_vaddr_reg in
   assem_x64.c): eax = address (+1 for the slave), looked up in hash_table
   (four 8-byte words per bin: vaddr, address, vaddr, address) */
.macro jump_vaddr_reg n, r
	.global	jump_vaddr_r\n\()_master
	.type	jump_vaddr_r\n\()_master, @function
jump_vaddr_r\n\()_master:
	mov	\r, %eax
	jmp	jump_vaddr
	.size	jump_vaddr_r\n\()_master, .-jump_vaddr_r\n\()_master
	.global	jump_vaddr_r\n\()_slave
	.type	jump_vaddr_r\n\()_slave, @function
jump_vaddr_r\n\()_slave:
	mov	\r, %eax
	jmp	jump_vaddr_slave
	.size	jump_vaddr_r\n\()_slave, .-jump_vaddr_r\n\()_slave
.endm
	jump_vaddr_reg 0, %eax
	jump_vaddr_reg 1, %esi
	jump_vaddr_reg 2, %edx
	jump_vaddr_reg 3, %ecx
	jump_vaddr_reg 4, %ebx
	jump_vaddr_reg 5, %ebp
	jump_vaddr_reg 6, %r12d
	jump_vaddr_reg 7, %r13d
	jump_vaddr_reg 8, %r14d
	jump_vaddr_reg 9, %r8d
	jump_vaddr_reg 12, %r9d

	.global	jump_vaddr_slave
	.type	jump_vaddr_slave, @function
jump_vaddr_slave:
	add	$1, %eax
	.size	jump_vaddr_slave, .-jump_vaddr_slave
	.global	jump_vaddr
	.type	jump_vaddr, @function
jump_vaddr:
	mov	%eax, %edi
	mov	%eax, %edx
	shr	$16, %edx
	xor	%eax, %edx
	movzwl	%dx, %edx
	shl	$5, %edx
	lea	hash_table(%rip), %rcx
	add	%rdx, %rcx
	cmp	%rdi, (%rcx)
	jne	1f
	jmp	*8(%rcx)
1:
	cmp	%rdi, 16(%rcx)
	jne	2f
	jmp	*24(%rcx)
2:
	call	get_addr@PLT
	jmp	*%rax
	.size	jump_vaddr, .-jump_vaddr

/* Called from a dirty entry stub: eax = virtual address, rsi = source,
   rdx = copy, ecx = length. Returns if the code is unchanged, else goes to
   the address's current block. */
	.global	verify_code
	.type	verify_code, @function
verify_code:
	push	%rax
	mov	%rsi, %rdi
	mov	%rdx, %rsi
	mov	%ecx, %edx
	call	memcmp@PLT
	pop	%rdi
	test	%eax, %eax
	jnz	1f
	ret
1:
	add	$8, %rsp /* the return address: not returning */
	call	get_addr@PLT
	jmp	*%rax
	.size	verify_code, .-verify_code

/* Called from a store stub with a store that changes memory in a page
   holding compiled code: edi = the address. Returns with the carry clear when
   the word is work RAM that no block was compiled from, which the stub then
   stores itself; set for a word of code (cached_code_words, indexed as
   invalidate_addr does) and for the BIOS ROM. Uses rdi and r11. */
	.hidden	cached_code_words
	.global	store_code_test
	.type	store_code_test, @function
store_code_test:
	test	$0x0FF00000, %edi
	jz	1f /* the BIOS ROM */
	mov	%edi, %r11d
	shr	$2, %edi
	and	$0x1FFFFF, %edi
	shr	$6, %r11d
	and	$0x100000, %r11d /* high work RAM: 0x400000 up */
	or	%r11d, %edi
	lea	cached_code_words(%rip), %r11
	bt	%edi, (%r11)
	ret
1:
	stc
	ret
	.size	store_code_test, .-store_code_test

/* DIV1: eax = Rn, esi = Rm, edx = SR; returns Rn in eax and SR in edx, keeps
   esi and the allocator's other registers */
	.global	div1
	.type	div1, @function
div1:
	push	%rsi
	push	%r8
	push	%r9
	mov	%eax, %edi
	call	DynarecDiv1@PLT
	pop	%r9
	pop	%r8
	pop	%rsi
	mov	%rax, %rdx
	shr	$32, %rdx
	mov	%eax, %eax
	ret
	.size	div1, .-div1

/* MAC.L/MAC.W: eax = MACL, esi = MACH, ebx = SR, ebp = @Rm, r12d = @Rn;
   returns MACL in eax and MACH in esi, ebp and r12d incremented */
.macro mac name, func
	.global	\name
	.type	\name, @function
\name:
	sub	$24, %rsp
	mov	%ebp, (%rsp) /* addr[0]=Rm, addr[1]=Rn (u32) */
	mov	%r12d, 4(%rsp)
	mov	%r8, 8(%rsp)
	mov	%r9, 16(%rsp)
	mov	%eax, %edi
	mov	%ebx, %edx
	mov	%rsp, %rcx
	call	\func@PLT
	mov	(%rsp), %ebp
	mov	4(%rsp), %r12d
	mov	8(%rsp), %r8
	mov	16(%rsp), %r9
	add	$24, %rsp
	mov	%rax, %rsi
	shr	$32, %rsi
	mov	%eax, %eax
	ret
	.size	\name, .-\name
.endm
	mac	macl, DynarecMacL
	mac	macw, DynarecMacW

/* YAB_DRC_TINY (sh2_dynarec.c): compiled code comes here instead of to
   slave_entry and cc_interrupt, and from every cycle check that is not a
   call or return, whether the cycle count has reached zero or not. While
   both CPUs have cycles left in this tenth of a line they take turns, one
   check each; a CPU whose count reaches zero has its timers run and waits
   for the other. With both done the frame loop goes on as usual. tiny_state:
   bit 0 the slave has been given this tenth's cycles, bit 1 the master is
   done, bit 2 the slave is done. */
	.local	tiny_state
	.comm	tiny_state, 4, 4
	.global	slave_entry_tiny
	.type	slave_entry_tiny, @function
slave_entry_tiny:
	mov	tiny_state(%rip), %eax
	mov	dynarec_local+DL_SLAVE_IP(%rip), %r12
	test	%r15d, %r15d
	jns	tiny_master_done
	test	$4, %eax
	jnz	1f /* the slave is done: the master goes on */
	test	%r12, %r12
	jz	1f /* no slave */
	mov	%r15d, dynarec_local+DL_MASTER_CC(%rip)
	mov	%r11, dynarec_local+DL_MASTER_IP(%rip)
	test	$1, %eax
	jnz	tiny_run_slave
	/* the slave's cycles for this tenth of a line */
	or	$1, %eax
	mov	%eax, tiny_state(%rip)
	mov	dynarec_local+DL_SH2CYCLES(%rip), %ecx
	sub	%ecx, dynarec_local+DL_SLAVE_CC(%rip)
	jmp	tiny_run_slave
1:
	jmp	*%r11
tiny_master_done:
	test	$1, %eax
	jnz	2f
	/* the slave has not run in this tenth: slave_entry gives it its cycles */
	test	%r12, %r12
	jz	slave_entry
	movl	$2, tiny_state(%rip)
	jmp	slave_entry
2:
	or	$2, %eax
	mov	%eax, %ebx
	mov	%eax, tiny_state(%rip)
	mov	%r15d, dynarec_local+DL_MASTER_CC(%rip)
	mov	%r11, dynarec_local+DL_MASTER_IP(%rip)
	mov	dynarec_local+DL_SH2CYCLES(%rip), %edi
	call	DynarecFRTExec@PLT
	mov	dynarec_local+DL_SLAVE_IP(%rip), %r12
	test	$4, %ebx
	jnz	3f
	test	%r12, %r12
	jnz	tiny_run_slave
3:
	movl	$0, tiny_state(%rip)
	jmp	cc_interrupt_master
tiny_run_slave:
	mov	SSH2(%rip), %rdi
	mov	NumberOfInterruptsOffset(%rip), %rcx
	mov	%rdi, CurrentSH2(%rip)
	map_dataarray 1
	cmpl	$0, (%rdi,%rcx)
	je	4f
	call	DynarecSlaveHandleInterrupts@PLT
4:
	mov	dynarec_local+DL_SLAVE_CC(%rip), %r15d
	jmp	*dynarec_local+DL_SLAVE_IP(%rip)
	.size	slave_entry_tiny, .-slave_entry_tiny

	.global	cc_interrupt_tiny
	.type	cc_interrupt_tiny, @function
cc_interrupt_tiny:
	mov	tiny_state(%rip), %eax
	test	%r15d, %r15d
	js	1f
	/* the slave's cycles are used up */
	test	$2, %eax
	jz	2f
	movl	$0, tiny_state(%rip)
	jmp	cc_interrupt /* the master's too: the usual end of both slices */
1:
	test	$2, %eax
	jz	3f
	jmp	*%r14 /* the master is done: the slave goes on */
2:
	or	$4, %eax
	mov	%eax, tiny_state(%rip)
	mov	%r15d, dynarec_local+DL_SLAVE_CC(%rip)
	mov	%r14, dynarec_local+DL_SLAVE_IP(%rip)
	mov	dynarec_local+DL_SH2CYCLES(%rip), %edi
	call	DynarecFRTExec@PLT
	jmp	4f
3:
	mov	%r15d, dynarec_local+DL_SLAVE_CC(%rip)
	mov	%r14, dynarec_local+DL_SLAVE_IP(%rip)
4:
	mov	MSH2(%rip), %rdi
	mov	NumberOfInterruptsOffset(%rip), %rcx
	mov	%rdi, CurrentSH2(%rip)
	map_dataarray 0
	cmpl	$0, (%rdi,%rcx)
	je	5f
	call	DynarecMasterHandleInterrupts@PLT
5:
	mov	dynarec_local+DL_MASTER_CC(%rip), %r15d
	jmp	*dynarec_local+DL_MASTER_IP(%rip)
	.size	cc_interrupt_tiny, .-cc_interrupt_tiny

/* BIOS functions (emulated BIOS): eax = PC */
	.global	master_handle_bios
	.type	master_handle_bios, @function
master_handle_bios:
	popq	dynarec_local+DL_MASTER_IP(%rip)
	mov	%eax, dynarec_local+DL_MASTER_PC(%rip)
	mov	%r15d, dynarec_local+DL_MASTER_CC(%rip)
	mov	MSH2(%rip), %rdi
	call	BiosHandleFunc@PLT
	mov	dynarec_local+DL_MASTER_CC(%rip), %r15d
	jmp	*dynarec_local+DL_MASTER_IP(%rip)
	.size	master_handle_bios, .-master_handle_bios

	.global	slave_handle_bios
	.type	slave_handle_bios, @function
slave_handle_bios:
	popq	dynarec_local+DL_SLAVE_IP(%rip)
	mov	%eax, dynarec_local+DL_SLAVE_PC(%rip)
	mov	%r15d, dynarec_local+DL_SLAVE_CC(%rip)
	mov	SSH2(%rip), %rdi
	call	BiosHandleFunc@PLT
	mov	dynarec_local+DL_SLAVE_CC(%rip), %r15d
	jmp	*dynarec_local+DL_SLAVE_IP(%rip)
	.size	slave_handle_bios, .-slave_handle_bios

	.section	.note.GNU-stack,"",@progbits
