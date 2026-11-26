/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/* The x86-64 backend follows the AArch64 one (assem_arm64.h): the same
   register numbers (0-12, the temporary is 14), so the register allocator
   and the shared code's paths are the same on both, and the blocks compiled
   are the same instruction for instruction. assem_x64.c maps the numbers to
   x86-64 registers:

     0     rax      first argument and result of calls, caller-save
     1-3   rsi, rdx, rcx   second to fourth argument, caller-save
     4-8   rbx, rbp, r12, r13, r14   callee-save
     9     r8       kept across calls by emit_call
     10    r15      cycle count (HOST_CCREG)
     11    -        never allocated (AArch64's &dynarec_local; here every
                    variable is addressed from rip)
     12    r9       kept across calls by emit_call
     14    r10      temporary (HOST_TEMPREG)

   rdi and r11 are scratch registers of the code generator, never allocated.
   Guest registers are kept in the low 32 bits: every operation on them is a
   32-bit one, which zeroes the upper half, so a register used as a guest
   address can be added to a 64-bit offset directly. */

// The shared code's paths for the 64-bit backends (assem_arm64.c, assem_x64.c)
#define DRC_64 1

#define HOST_REGS 13
#define HOST_CCREG 10
#define EXCLUDE_REG 11
#define SLAVERA_REG 8

#define HOST_IMM8 1
#define HAVE_CMOV_IMM 1
#define USE_MINI_HT 1
#define POINTERS_64BIT 1

#define ARG1_REG 0
#define ARG2_REG 1
#define ARG3_REG 2
#define ARG4_REG 3

#define HOST_TEMPREG 14

extern u8 sh2_dynarec_target[16777216];
extern u64 memory_map[1048576]; // 64-bit

// The code buffer is in our own .bss (linkage_x64.s), within the reach of a
// 32-bit displacement of the C code it calls and the variables it reads
#define BASE_ADDR ((pointer)&sh2_dynarec_target) // Code generator target address
#define TARGET_SIZE_2 24 // 2^24 = 16 megabytes
#define JUMP_TABLE_SIZE 0
