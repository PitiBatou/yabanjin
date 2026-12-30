/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Yabause - assem_x64.c                                                 *
 *   x86-64 code generator for the SH2 recompiler, after assem_arm64.c     *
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

/* This backend is assem_arm64.c with x86-64 instructions: the register
   numbers, the register allocator, the stubs and the helpers in C are that
   file's, so the shared code compiles the same blocks on both hosts. The
   core is a shared object loaded anywhere: the code buffer and every
   variable the generated code names are in the core's own .bss
   (linkage_x64.s), addressed from rip, and guest memory through the 64-bit
   entries of memory_map.

   Layout of dynarec_local (linkage_x64.s), as on AArch64:
     0    scratch: the caller-save registers around calls (numbers 0-3), 32
          and 40 temporaries of the stubs, 48 and 52 marks of the stress modes
     64   master_reg[22], master_cc, master_pc, master_ip (8 bytes)
     168  slave_reg[22], slave_cc, slave_pc, slave_ip
     272  timing words of the frame loop
     304  mini_ht_master[32][2], mini_ht_slave[32][2] (pointers)
     1328 restore_candidate[512]
     1840 memory_map[1048576] (64-bit entries) */
#define DL_STUBTEMP1 32
#define DL_STUBTEMP2 40
#define DL_STUBPASS 48 // two words, master and slave (YAB_DRC_STUBS, do_ccstub)

extern u8 dynarec_local[];
extern u64 memory_map[1048576];
ALIGNED(16) extern pointer mini_ht_master[32][2];
ALIGNED(16) extern pointer mini_ht_slave[32][2];
ALIGNED(4) extern u8 restore_candidate[512];

#define DL ((pointer)dynarec_local)

void WriteInvalidateLong(u32 addr, u32 val);
void WriteInvalidateWord(u32 addr, u32 val);
void WriteInvalidateByte(u32 addr, u32 val);
void WriteInvalidateByteSwapped(u32 addr, u32 val);

void jump_vaddr_r0_master();
void jump_vaddr_r1_master();
void jump_vaddr_r2_master();
void jump_vaddr_r3_master();
void jump_vaddr_r4_master();
void jump_vaddr_r5_master();
void jump_vaddr_r6_master();
void jump_vaddr_r7_master();
void jump_vaddr_r8_master();
void jump_vaddr_r9_master();
void jump_vaddr_r12_master();
void jump_vaddr_r0_slave();
void jump_vaddr_r1_slave();
void jump_vaddr_r2_slave();
void jump_vaddr_r3_slave();
void jump_vaddr_r4_slave();
void jump_vaddr_r5_slave();
void jump_vaddr_r6_slave();
void jump_vaddr_r7_slave();
void jump_vaddr_r8_slave();
void jump_vaddr_r9_slave();
void jump_vaddr_r12_slave();

const pointer jump_vaddr_reg[2][16] = {
  {
    (pointer)jump_vaddr_r0_master,
    (pointer)jump_vaddr_r1_master,
    (pointer)jump_vaddr_r2_master,
    (pointer)jump_vaddr_r3_master,
    (pointer)jump_vaddr_r4_master,
    (pointer)jump_vaddr_r5_master,
    (pointer)jump_vaddr_r6_master,
    (pointer)jump_vaddr_r7_master,
    (pointer)jump_vaddr_r8_master,
    (pointer)jump_vaddr_r9_master,
    0,
    0,
    (pointer)jump_vaddr_r12_master,
    0,
    0,
    0
  },{
    (pointer)jump_vaddr_r0_slave,
    (pointer)jump_vaddr_r1_slave,
    (pointer)jump_vaddr_r2_slave,
    (pointer)jump_vaddr_r3_slave,
    (pointer)jump_vaddr_r4_slave,
    (pointer)jump_vaddr_r5_slave,
    (pointer)jump_vaddr_r6_slave,
    (pointer)jump_vaddr_r7_slave,
    (pointer)jump_vaddr_r8_slave,
    (pointer)jump_vaddr_r9_slave,
    0,
    0,
    (pointer)jump_vaddr_r12_slave,
    0,
    0,
    0
  }
};

/* Host registers */

enum { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10, R11, R12, R13, R14, R15 };

// Allocator number -> x86-64 register (see assem_x64.h); 15 is r11, a
// scratch register for the stubs
static const u8 x64reg[16]={RAX,RSI,RDX,RCX,RBX,RBP,R12,R13,R14,R8,R15,0xFF,R9,0xFF,R10,R11};
static int HR(int r)
{
  assert(r>=0&&r<16&&x64reg[r]!=0xFF);
  return x64reg[r];
}
// Scratch registers of the code generator, used within one emit_* function
#define X_T1 RDI
#define X_T2 R11

// The registers a call into C leaves undefined: numbers 0-3. 9 and 12 (r8,
// r9) are saved by emit_call.
static int is_callersave(int hr)
{
  return hr<4;
}

/* Condition codes */
#define X_O  0
#define X_NO 1
#define X_C  2
#define X_NC 3
#define X_E  4
#define X_NE 5
#define X_BE 6
#define X_A  7
#define X_S  8
#define X_NS 9
#define X_L  12
#define X_GE 13
#define X_LE 14
#define X_G  15

/* Linker */

/* An instruction's fields sit at any byte: they are read and written by memcpy */
static inline u32 code_r32(const u8 *p) { u32 v; memcpy(&v,p,4); return v; }
static inline u64 code_r64(const u8 *p) { u64 v; memcpy(&v,p,8); return v; }
static inline void code_w32(u8 *p,u32 v) { memcpy(p,&v,4); }
static inline void code_w64(u8 *p,u64 v) { memcpy(p,&v,8); }

// The 32-bit displacement of a jmp, call, jcc or "lea target(%rip),reg" (the
// last in do_miniht_insert)
static u8 *branch_rel32(pointer addr)
{
  u8 *ptr=(u8 *)addr;
  if(ptr[0]==0x0F) {
    assert((ptr[1]&0xF0)==0x80); // jcc
    return ptr+2;
  }
  if(ptr[0]==0xE8||ptr[0]==0xE9) return ptr+1; // call, jmp
  assert((ptr[0]&0xFB)==0x48&&ptr[1]==0x8D&&(ptr[2]&0xC7)==0x05); // lea
  return ptr+3;
}

void set_jump_target(pointer addr,pointer target)
{
  u8 *rel=branch_rel32(addr);
  s64 offset=(s64)target-(s64)((pointer)rel+4);
  assert(offset>=-2147483648LL&&offset<2147483648LL);
  code_w32(rel,(u32)offset);
}

// Target of a jmp, call or jcc
static pointer branch_target(pointer addr)
{
  u8 *rel=branch_rel32(addr);
  return (pointer)rel+4+(s32)code_r32(rel);
}

void set_jump_target_fillslot(pointer addr,pointer target,int copy)
{
  set_jump_target(addr,target);
}

/* Literal pool (not used: constants are immediates) */
void literal_pool(int n) {}
void literal_pool_jumpover(int n) {}

/* External jump stub (emit_extjump):
     0  mov  $target,%eax         B8 imm32
     5  lea  <branch>(%rip),%rsi  48 8D 35 rel32
     12 jmp  dyna_linker
   The lea gives the branch that is linked to the target. */
static pointer extjump_branch(void *stub)
{
  u8 *ptr=(u8 *)stub;
  assert(ptr[0]==0xB8&&ptr[5]==0x48&&ptr[6]==0x8D&&ptr[7]==0x35);
  return (pointer)ptr+12+(s32)code_r32(ptr+8);
}

void *kill_pointer(void *stub)
{
  pointer branch=extjump_branch(stub);
  set_jump_target(branch,(pointer)stub);
  return (void *)branch;
}

pointer get_pointer(void *stub)
{
  return branch_target(extjump_branch(stub));
}

/* Dirty entry stub (do_dirty_stub):
     0  movabs $source,%rsi   48 BE imm64
     10 movabs $copy,%rdx     48 BA imm64
     20 mov    $len,%ecx      B9 imm32
     25 mov    $vaddr,%eax    B8 imm32
     30 call   verify_code    E8 rel32
   clean (35): */
#define DIRTY_STUB_SIZE 35

// This doesn't necessarily find all clean entry points, just
// guarantees that it's not dirty
int isclean(pointer addr)
{
  u8 *ptr=(u8 *)addr;
  if(ptr[0]!=0x48||ptr[1]!=0xBE) return 1;
  if(ptr[10]!=0x48||ptr[11]!=0xBA) return 1;
  if(ptr[20]!=0xB9||ptr[25]!=0xB8||ptr[30]!=0xE8) return 1;
  if(branch_target(addr+30)==(pointer)verify_code) return 0;
  return 1;
}

// Find the "clean" entry point from a "dirty" entry point
// by skipping past the call to verify_code
pointer get_clean_addr(pointer addr)
{
  u8 *ptr=(u8 *)addr;
  assert(ptr[30]==0xE8); // call verify_code
  if(ptr[DIRTY_STUB_SIZE]==0xE9) return branch_target(addr+DIRTY_STUB_SIZE); // follow jump
  return addr+DIRTY_STUB_SIZE;
}

int verify_dirty(pointer addr)
{
  u8 *ptr=(u8 *)addr;
  assert(ptr[30]==0xE8); // call verify_code
  return !memcmp((void *)code_r64(ptr+2),(void *)code_r64(ptr+12),code_r32(ptr+21));
}

void get_bounds(pointer addr,pointer *start,pointer *end)
{
  u8 *ptr=(u8 *)addr;
  assert(ptr[30]==0xE8); // call verify_code
  *start=code_r64(ptr+2);
  *end=*start+code_r32(ptr+21);
}

/* Register allocation */

// Note: registers are allocated clean (unmodified state)
// if you intend to modify the register, you must call dirty_reg().
void alloc_reg(struct regstat *cur,int i,signed char reg)
{
  int r,hr;
  int preferred_reg = (reg&7);
  if(reg==CCREG) preferred_reg=HOST_CCREG;
  if(reg==PTEMP) preferred_reg=12;

  // No register (-1, an operand an instruction lacks): nothing to allocate
  if(reg<0) return;

  // Don't allocate unused registers
  if((cur->u>>reg)&1) return;

  // see if it's already allocated
  for(hr=0;hr<HOST_REGS;hr++)
  {
    if(cur->regmap[hr]==reg) return;
  }

  // Keep the same mapping if the register was already allocated in a loop
  preferred_reg = loop_reg(i,reg,preferred_reg);

  // Try to allocate the preferred register
  if(cur->regmap[preferred_reg]==-1) {
    cur->regmap[preferred_reg]=reg;
    cur->dirty&=~(1<<preferred_reg);
    cur->isdoingcp&=~(1<<preferred_reg);
    return;
  }
  r=cur->regmap[preferred_reg];
  if(r<64&&((cur->u>>r)&1)) {
    cur->regmap[preferred_reg]=reg;
    cur->dirty&=~(1<<preferred_reg);
    cur->isdoingcp&=~(1<<preferred_reg);
    return;
  }

  // Clear any unneeded registers
  // We try to keep the mapping consistent, if possible, because it
  // makes branches easier (especially loops).  So we try to allocate
  // first (see above) before removing old mappings.  If this is not
  // possible then go ahead and clear out the registers that are no
  // longer needed.
  for(hr=0;hr<HOST_REGS;hr++)
  {
    r=cur->regmap[hr];
    if(r>=0) {
      if((cur->u>>r)&1)
        if(i==0||(unneeded_reg[i-1]>>r)&1) {cur->regmap[hr]=-1;break;}
    }
  }
  // Try to allocate any available register, but prefer
  // registers that have not been used recently.
  if(i>0) {
    for(hr=0;hr<HOST_REGS;hr++) {
      if(hr!=EXCLUDE_REG&&cur->regmap[hr]==-1) {
        if(regs[i-1].regmap[hr]!=rs1[i-1]&&regs[i-1].regmap[hr]!=rs2[i-1]&&regs[i-1].regmap[hr]!=rt1[i-1]&&regs[i-1].regmap[hr]!=rt2[i-1]) {
          cur->regmap[hr]=reg;
          cur->dirty&=~(1<<hr);
          cur->isdoingcp&=~(1<<hr);
          return;
        }
      }
    }
  }
  // Try to allocate any available register
  for(hr=0;hr<HOST_REGS;hr++) {
    if(hr!=EXCLUDE_REG&&cur->regmap[hr]==-1) {
      cur->regmap[hr]=reg;
      cur->dirty&=~(1<<hr);
      cur->isdoingcp&=~(1<<hr);
      return;
    }
  }

  // Ok, now we have to evict someone
  // Pick a register we hopefully won't need soon
  // lsn() indexes it with any register number an instruction names, AGEN1
  // and up included, and the lookups below with regmap&63: 64 entries.
  unsigned char hsn[64];
  memset(hsn,10,sizeof(hsn));
  int j;
  lsn(hsn,i,&preferred_reg);
  if(i>0) {
    // Don't evict the cycle count at entry points, otherwise the entry
    // stub will have to write it.
    if(bt[i]&&hsn[CCREG]>2) hsn[CCREG]=2;
    if(i>1&&hsn[CCREG]>2&&(itype[i-2]==RJUMP||itype[i-2]==UJUMP||itype[i-2]==CJUMP||itype[i-2]==SJUMP)) hsn[CCREG]=2;
    for(j=10;j>=3;j--)
    {
      // Alloc preferred register if available
      if(hsn[r=cur->regmap[preferred_reg]&63]==j) {
        for(hr=0;hr<HOST_REGS;hr++) {
          // Evict both parts of a 64-bit register
          if((cur->regmap[hr]&63)==r) {
            cur->regmap[hr]=-1;
            cur->dirty&=~(1<<hr);
            cur->isdoingcp&=~(1<<hr);
          }
        }
        cur->regmap[preferred_reg]=reg;
        return;
      }
      for(r=0;r<=MAXREG;r++)
      {
        if(hsn[r]==j&&r!=rs1[i-1]&&r!=rs2[i-1]&&r!=rt1[i-1]&&r!=rt2[i-1]) {
          for(hr=0;hr<HOST_REGS;hr++) {
            if(hr!=HOST_CCREG||j<hsn[CCREG]) {
              if(cur->regmap[hr]==r+64) {
                cur->regmap[hr]=reg;
                cur->dirty&=~(1<<hr);
                cur->isdoingcp&=~(1<<hr);
                return;
              }
            }
          }
          for(hr=0;hr<HOST_REGS;hr++) {
            if(hr!=HOST_CCREG||j<hsn[CCREG]) {
              if(cur->regmap[hr]==r) {
                cur->regmap[hr]=reg;
                cur->dirty&=~(1<<hr);
                cur->isdoingcp&=~(1<<hr);
                return;
              }
            }
          }
        }
      }
    }
  }
  for(j=10;j>=0;j--)
  {
    for(r=0;r<=MAXREG;r++)
    {
      if(hsn[r]==j) {
        for(hr=0;hr<HOST_REGS;hr++) {
          if(cur->regmap[hr]==r+64) {
            cur->regmap[hr]=reg;
            cur->dirty&=~(1<<hr);
            cur->isdoingcp&=~(1<<hr);
            return;
          }
        }
        for(hr=0;hr<HOST_REGS;hr++) {
          if(cur->regmap[hr]==r) {
            cur->regmap[hr]=reg;
            cur->dirty&=~(1<<hr);
            cur->isdoingcp&=~(1<<hr);
            return;
          }
        }
      }
    }
  }
  drc_fatal("no host register free (alloc_reg)");
}

// Allocate a temporary register.  This is done without regard to
// dirty status or whether the register we request is on the unneeded list
// Note: This will only allocate one register, even if called multiple times
void alloc_reg_temp(struct regstat *cur,int i,signed char reg)
{
  int r,hr;
  int preferred_reg = -1;

  // see if it's already allocated
  for(hr=0;hr<HOST_REGS;hr++)
  {
    if(hr!=EXCLUDE_REG&&cur->regmap[hr]==reg) return;
  }

  // Try to allocate any available register
  for(hr=HOST_REGS-1;hr>=0;hr--) {
    if(hr!=EXCLUDE_REG&&cur->regmap[hr]==-1) {
      cur->regmap[hr]=reg;
      cur->dirty&=~(1<<hr);
      cur->isdoingcp&=~(1<<hr);
      return;
    }
  }

  // Find an unneeded register
  for(hr=HOST_REGS-1;hr>=0;hr--)
  {
    r=cur->regmap[hr];
    if(r>=0) {
      if((cur->u>>r)&1) {
        if(i==0||((unneeded_reg[i-1]>>r)&1)) {
          cur->regmap[hr]=reg;
          cur->dirty&=~(1<<hr);
          cur->isdoingcp&=~(1<<hr);
          return;
        }
      }
    }
  }

  // Ok, now we have to evict someone
  // Pick a register we hopefully won't need soon
  // lsn() indexes it with any register number an instruction names, AGEN1
  // and up included, and the lookups below with regmap&63: 64 entries.
  unsigned char hsn[64];
  memset(hsn,10,sizeof(hsn));
  int j;
  lsn(hsn,i,&preferred_reg);
  if(i>0) {
    // Don't evict the cycle count at entry points, otherwise the entry
    // stub will have to write it.
    if(bt[i]&&hsn[CCREG]>2) hsn[CCREG]=2;
    if(i>1&&hsn[CCREG]>2&&(itype[i-2]==RJUMP||itype[i-2]==UJUMP||itype[i-2]==CJUMP||itype[i-2]==SJUMP)) hsn[CCREG]=2;
    for(j=10;j>=3;j--)
    {
      for(r=0;r<=MAXREG;r++)
      {
        if(hsn[r]==j&&r!=rs1[i-1]&&r!=rs2[i-1]&&r!=rt1[i-1]&&r!=rt2[i-1]) {
          for(hr=0;hr<HOST_REGS;hr++) {
            if(hr!=HOST_CCREG||j<hsn[CCREG]) {
              if(cur->regmap[hr]==r+64) {
                cur->regmap[hr]=reg;
                cur->dirty&=~(1<<hr);
                cur->isdoingcp&=~(1<<hr);
                return;
              }
            }
          }
          for(hr=0;hr<HOST_REGS;hr++) {
            if(hr!=HOST_CCREG||j<hsn[CCREG]) {
              if(cur->regmap[hr]==r) {
                cur->regmap[hr]=reg;
                cur->dirty&=~(1<<hr);
                cur->isdoingcp&=~(1<<hr);
                return;
              }
            }
          }
        }
      }
    }
  }
  for(j=10;j>=0;j--)
  {
    for(r=0;r<=MAXREG;r++)
    {
      if(hsn[r]==j) {
        for(hr=0;hr<HOST_REGS;hr++) {
          if(cur->regmap[hr]==r+64) {
            cur->regmap[hr]=reg;
            cur->dirty&=~(1<<hr);
            cur->isdoingcp&=~(1<<hr);
            return;
          }
        }
        for(hr=0;hr<HOST_REGS;hr++) {
          if(cur->regmap[hr]==r) {
            cur->regmap[hr]=reg;
            cur->dirty&=~(1<<hr);
            cur->isdoingcp&=~(1<<hr);
            return;
          }
        }
      }
    }
  }
  drc_fatal("no host register free");
}
// Allocate a specific host register (the numbering of assem_arm.c and
// assem_arm64.c).
void alloc_arm_reg(struct regstat *cur,int i,signed char reg,int hr)
{
  int n;
  u32 dirty=0;

  // see if it's already allocated (and dealloc it)
  for(n=0;n<HOST_REGS;n++)
  {
    if(n!=EXCLUDE_REG&&cur->regmap[n]==reg) {
      dirty=(cur->dirty>>n)&1;
      cur->regmap[n]=-1;
    }
  }

  cur->regmap[hr]=reg;
  cur->dirty&=~(1<<hr);
  cur->dirty|=dirty<<hr;
  cur->isdoingcp&=~(1<<hr);
}

// Alloc cycle count into dedicated register
void alloc_cc(struct regstat *cur,int i)
{
  alloc_arm_reg(cur,i,CCREG,HOST_CCREG);
}

/* Assembler */

char regname[16][4] = {
 "eax",
 "esi",
 "edx",
 "ecx",
 "ebx",
 "ebp",
 "r12",
 "r13",
 "r14",
 "r8",
 "r15",
 "?",
 "r9",
 "?",
 "r10",
 "r11"};

static void output_byte(u8 byte)
{
  *(out++)=byte;
}
void output_w32(u32 word)
{
  code_w32(out,word);
  out+=4;
}
static void output_w64(u64 word)
{
  code_w64(out,word);
  out+=8;
}

/* The shared code tests the flags only straight after emit_cmpimm,
   emit_test, emit_testimm or emit_addimm_and_set_flags, as the AArch64
   backend allows more (most of its instructions leave the flags alone, most
   of x86's change them). x_flags says whether the flags are still those of
   such an instruction; with X64_FLAGCHECK defined, a conditional jump
   emitted when they are not is reported. */
static int x_flags;
static void x_flags_used(void)
{
#ifdef X64_FLAGCHECK
  static int reported;
  if(!x_flags&&reported<50) {
    reported++;
    printf("x64: flags tested at %p are not a compare's (block %x)\n",out,start);
  }
#endif
}

/* Instruction encodings, on x86-64 register numbers. An instruction is its
   opcode byte with these flags: */
#define X_W   0x0100 // 64-bit operands (REX.W)
#define X_66  0x0200 // 16-bit operands
#define X_0F  0x0400 // two-byte opcode (0F xx)
#define X_BR  0x0800 // the reg operand is a byte register
#define X_BM  0x1000 // the r/m operand is a byte register

// Prefixes and opcode; reg, index and base are the registers the ModRM and
// SIB bytes will name (-1: none)
static void x_op(int fl,int reg,int index,int base)
{
  int rex=((fl&X_W)?8:0)|((reg>>3)<<2)|(index>=8?2:0)|(base>=8?1:0);
  if(fl&X_66) output_byte(0x66);
  // sil, dil, bpl and spl need a REX prefix
  if(rex||((fl&X_BR)&&reg>=4)||((fl&X_BM)&&base>=4)) output_byte(0x40|rex);
  if(fl&X_0F) output_byte(0x0F);
  output_byte(fl&0xFF);
}
// op reg,rm (two registers; reg is an opcode extension for some)
static void x_rr(int fl,int reg,int rm)
{
  x_op(fl,reg,-1,rm);
  output_byte(0xC0|((reg&7)<<3)|(rm&7));
}
// op reg,[base+index*2^scale+disp] (index -1: none)
static void x_rm(int fl,int reg,int base,int index,int scale,s64 disp)
{
  int mod;
  assert(index!=RSP);
  assert(disp>=-2147483648LL&&disp<2147483648LL);
  x_op(fl&~X_BM,reg,index,base);
  mod=(disp==0&&(base&7)!=RBP)?0:(disp>=-128&&disp<128)?1:2;
  if(index<0&&(base&7)!=RSP) output_byte((mod<<6)|((reg&7)<<3)|(base&7));
  else {
    output_byte((mod<<6)|((reg&7)<<3)|4);
    output_byte((scale<<6)|(((index<0?RSP:index)&7)<<3)|(base&7));
  }
  if(mod==1) output_byte(disp);
  if(mod==2) output_w32(disp);
}
// op reg,[addr], addressed from rip; tail is the size of the immediate that
// follows the displacement
static void x_abs(int fl,int reg,pointer addr,int tail)
{
  s64 disp;
  x_op(fl&~X_BM,reg,-1,-1);
  output_byte(((reg&7)<<3)|5);
  disp=(s64)addr-(s64)((pointer)out+4+tail);
  assert(disp>=-2147483648LL&&disp<2147483648LL);
  output_w32(disp);
}

static void x_mov32(int rs,int rt)
{
  x_rr(0x89,rs,rt);
}
static void x_mov64(int rs,int rt)
{
  x_rr(X_W|0x89,rs,rt);
}
static void x_movimm32(int rt,u32 imm)
{
  if(rt>=8) output_byte(0x41);
  output_byte(0xB8|(rt&7));
  output_w32(imm);
}
static void x_movimm64(int rt,u64 imm)
{
  output_byte(0x48|(rt>>3));
  output_byte(0xB8|(rt&7));
  output_w64(imm);
}
// add, or, adc, sbb, and, sub, xor, cmp (op 0-7): rt = rt op rs
#define X_ADD 0
#define X_OR  1
#define X_ADC 2
#define X_SBB 3
#define X_AND 4
#define X_SUB 5
#define X_XOR 6
#define X_CMP 7
static void x_alu(int w,int op,int rs,int rt)
{
  x_rr(w|(op<<3)|1,rs,rt);
}
static void x_alu_imm(int w,int op,int rt,s32 imm)
{
  if(imm>=-128&&imm<128) {
    x_rr(w|0x83,op,rt);
    output_byte(imm);
  }
  else {
    x_rr(w|0x81,op,rt);
    output_w32(imm);
  }
}
// rol, ror, rcl, rcr, shl, shr, sar by a constant
#define X_ROL 0
#define X_ROR 1
#define X_RCL 2
#define X_RCR 3
#define X_SHL 4
#define X_SHR 5
#define X_SAR 7
static void x_shift(int w,int op,int rt,int imm)
{
  if(imm==1) x_rr(w|0xD1,op,rt);
  else {
    x_rr(w|0xC1,op,rt);
    output_byte(imm);
  }
}
// T bit of SR from a condition
static void x_set_t(int sr,int cc)
{
  x_rr(X_0F|X_BM|(0x90+cc),0,X_T1);  // setcc %dil
  x_alu_imm(0,X_AND,sr,~1);
  x_rr(X_BR|X_BM|0x08,X_T1,sr);      // or %dil,sr's low byte
  x_flags=0;
}
// T bit of SR to the carry flag, SR shifted right by one, for an
// instruction that takes the carry in and x_carry_to_t after it
static void x_t_to_carry(int sr)
{
  x_shift(0,X_SHR,sr,1);
}
// The carry flag shifted into SR as its T bit
static void x_carry_to_t(int sr)
{
  x_alu(0,X_ADC,sr,sr);
  x_flags=0;
}

/* Branches */

// The displacement of a jump or call to addr (0-3: to be set with
// set_jump_target)
static void x_rel32(pointer addr)
{
  s64 offset=(s64)addr-(s64)((pointer)out+4);
  if(addr<4) offset=0;
  assert(offset>=-2147483648LL&&offset<2147483648LL);
  output_w32(offset);
}

// The linkage's own routines, called with the generated code's registers as
// they are; anything else is a C function
static int is_linkage(pointer a)
{
  return a==(pointer)div1||a==(pointer)macl||a==(pointer)macw||a==(pointer)verify_code;
}

/* Stress modes (sh2_dynarec.c, drc_junk): junk in registers a return from C,
   a slice's end or a block's entry leaves undefined, so compiled code that
   reads one without loading it computes with junk at once and not by chance.
   The value's halves are all non-zero: 0xFFFFFFFFDEAnFFFF, n the allocator's
   number (0xDEBn the code generator's scratch registers rdi, r11 and r10).
   The flags are junk too: zero, sign and overflow set. */
static void emit_junk(u32 hostregs,int scratch)
{
  int hr;
  for(hr=0;hr<HOST_REGS;hr++)
    if(((hostregs>>hr)&1)&&hr!=HOST_CCREG&&hr!=EXCLUDE_REG)
      x_movimm64(HR(hr),0xFFFFFFFFDEA0FFFFULL|((u64)hr<<16));
  if(scratch) {
    x_movimm64(X_T1,0xFFFFFFFFDEB0FFFFULL);
    x_movimm64(X_T2,0xFFFFFFFFDEB1FFFFULL);
    x_movimm64(HR(HOST_TEMPREG),0xFFFFFFFFDEB2FFFFULL);
    output_byte(0x68);output_w32(0x8C6); // push $0x8C6
    output_byte(0x9D);                   // popf
  }
  x_flags=0;
}
// The host registers a call into C or the linkage's helpers leaves undefined
// (allocator numbers), by callee: the results and what a helper keeps stay.
static u32 junk_after_call(pointer a)
{
  if(a==(pointer)DynarecReadByte||a==(pointer)DynarecReadWord||a==(pointer)DynarecReadLong||
     a==(pointer)DynarecMasterRteInterrupts||a==(pointer)DynarecSlaveRteInterrupts||
     a==(pointer)idle_call_is_empty||a==(pointer)idle_counter_skip) return 0xE; // register 0 is the result
  if(a==(pointer)WriteInvalidateLong||a==(pointer)WriteInvalidateWord||a==(pointer)WriteInvalidateByte||
     a==(pointer)WriteInvalidateByteSwapped) return 0xF;
  if(a==(pointer)div1) return 0x8; // Rn in 0, Rm kept in 1, SR in 2
  if(a==(pointer)macl||a==(pointer)macw) return 0xC; // MACL in 0, MACH in 1
  return 0;
}

// A cycle check's conditional jump, not yet given its target (do_cc and the
// register jumps): 1 for "the cycle count is not negative", 2 for "it is at
// least YAB_CALLCAP", 0 for any other instruction
static int cc_check_kind(pointer branch)
{
  u8 *ptr=(u8 *)branch;
  if(ptr[0]!=0x0F) return 0;
  if(ptr[1]==(0x80|X_NS)) return 1;
  if(ptr[1]==(0x80|X_GE)) return 2;
  return 0;
}
// That jump made unconditional (YAB_DRC_STUBS, do_ccstub): jmp, nop in the
// six bytes of the jcc
static void cc_check_always(pointer branch)
{
  u8 *ptr=(u8 *)branch;
  ptr[0]=0xE9;
  memset(ptr+1,0,4);
  ptr[5]=0x90;
}

/* A call into C: the first argument and the result are in register 0 (rax),
   as on AArch64 where both are x0, so it is copied to rdi; the second to
   fourth arguments are already where the C function reads them (rsi, rdx,
   rcx). r8 and r9 (9 and 12), which C does not keep, are kept here, and the
   result's upper half is cleared, as a guest register's is. The stack
   pointer is a multiple of 16 in generated code.

   The master's slice end (slice_exit_master) is not a call: the frame loop comes
   back by a jump, much later, so the return address goes in r11, as the
   slave's goes in r14 (emit_load_return_address), and the stack holds
   nothing of the generated code's. */
void emit_call(pointer a)
{
  assem_debug("call %lx\n",a);
  if(a==(pointer)slice_exit_master) {
    x_op(X_W|0x8D,X_T2,-1,-1); // lea 5(%rip),%r11
    output_byte(((X_T2&7)<<3)|5);
    output_w32(5);
    output_byte(0xE9);
    x_rel32(a);
  }
  else if(is_linkage(a)) {
    output_byte(0xE8);
    x_rel32(a);
  }
  else {
    output_byte(0x41);output_byte(0x50); // push %r8
    output_byte(0x41);output_byte(0x51); // push %r9
    x_mov64(RAX,RDI);
    output_byte(0xE8);
    x_rel32(a);
    output_byte(0x41);output_byte(0x59); // pop %r9
    output_byte(0x41);output_byte(0x58); // pop %r8
    // A 32-bit result's upper half is whatever the function left there
    x_mov32(RAX,RAX);
  }
  x_flags=0;
  if(drc_junk&1) {
    u32 regs=junk_after_call(a);
    if(regs) emit_junk(regs,1);
  }
}
void emit_jmp(pointer a)
{
  assem_debug("jmp %lx\n",a);
  output_byte(0xE9);
  x_rel32(a);
}
static void emit_jcc(int cond,pointer a)
{
  output_byte(0x0F);
  output_byte(0x80|cond);
  x_rel32(a);
}
void emit_jne(pointer a) { assem_debug("jne %lx\n",a); x_flags_used(); emit_jcc(X_NE,a); }
void emit_jeq(pointer a) { assem_debug("je %lx\n",a); x_flags_used(); emit_jcc(X_E,a); }
void emit_js(pointer a)  { assem_debug("js %lx\n",a); x_flags_used(); emit_jcc(X_S,a); }
void emit_jns(pointer a) { assem_debug("jns %lx\n",a); x_flags_used(); emit_jcc(X_NS,a); }
void emit_jl(pointer a)  { assem_debug("jl %lx\n",a); x_flags_used(); emit_jcc(X_L,a); }
void emit_jge(pointer a) { assem_debug("jge %lx\n",a); x_flags_used(); emit_jcc(X_GE,a); }

void emit_jmpreg(unsigned int r)
{
  assem_debug("jmp *%s\n",regname[r]);
  x_rr(0xFF,4,HR(r));
}

/* Register-register operations (32-bit: the guest registers) */

void emit_mov(int rs,int rt)
{
  assem_debug("mov %s,%s\n",regname[rs],regname[rt]);
  // 64-bit: a register can hold a host address (constant load addresses)
  x_mov64(HR(rs),HR(rt));
}

// lea: the flags stay
void emit_add(int rs1,int rs2,int rt)
{
  assem_debug("lea (%s,%s),%s\n",regname[rs1],regname[rs2],regname[rt]);
  x_rm(0x8D,HR(rt),HR(rs1),HR(rs2),0,0);
}

void emit_neg(int rs, int rt)
{
  assem_debug("neg %s,%s\n",regname[rs],regname[rt]);
  if(rs!=rt) x_mov32(HR(rs),HR(rt));
  x_rr(0xF7,3,HR(rt));
  x_flags=0;
}

// rt = rs1 - rs2
void emit_sub(int rs1,int rs2,int rt)
{
  assem_debug("sub %s,%s,%s\n",regname[rs1],regname[rs2],regname[rt]);
  if(rs1==rt) x_alu(0,X_SUB,HR(rs2),HR(rt));
  else if(rs2==rt) {
    x_rr(0xF7,3,HR(rt)); // neg
    x_alu(0,X_ADD,HR(rs1),HR(rt));
  }
  else {
    x_mov32(HR(rs1),HR(rt));
    x_alu(0,X_SUB,HR(rs2),HR(rt));
  }
  x_flags=0;
}

// mov, not xor: the flags stay
void emit_zeroreg(int rt)
{
  assem_debug("mov $0,%s\n",regname[rt]);
  x_movimm32(HR(rt),0);
}

void emit_movimm(u32 imm,unsigned int rt)
{
  assem_debug("mov $%x,%s\n",imm,regname[rt]);
  x_movimm32(HR(rt),imm);
}
// A host address (64-bit)
void emit_movimm_ptr(pointer imm,unsigned int rt)
{
  assem_debug("mov $%lx,%s\n",imm,regname[rt]);
  if(imm<=0xFFFFFFFF) x_movimm32(HR(rt),imm);
  else x_movimm64(HR(rt),imm);
}

// The guest register r in memory (master_reg/slave_reg), or the cycle count
static pointer reg_addr(int r)
{
  if(r==CCREG) return slave?(pointer)&slave_cc:(pointer)&master_cc;
  return (slave?(pointer)slave_reg:(pointer)master_reg)+(r<<2);
}

// MMREG holds the address of memory_map (do_map_r, do_map_w)
void emit_loadreg(int r, int hr)
{
  if(r==MMREG) {
    assem_debug("lea memory_map,%s\n",regname[hr]);
    x_abs(X_W|0x8D,HR(hr),(pointer)memory_map,0);
  }
  else {
    assem_debug("mov reg%d,%s\n",r,regname[hr]);
    x_abs(0x8B,HR(hr),reg_addr(r),0);
  }
}
void emit_storereg(int r, int hr)
{
  assem_debug("mov %s,reg%d\n",regname[hr],r);
  x_abs(0x89,HR(hr),reg_addr(r),0);
}

void emit_test(int rs, int rt)
{
  assem_debug("test %s,%s\n",regname[rs],regname[rt]);
  x_rr(0x85,HR(rs),HR(rt));
  x_flags=1;
}

// The zero flag of rs&imm (the sign flag too, as a 32-bit test's)
static void x_testimm(int rs,u32 imm)
{
  if(imm<128) {
    x_rr(X_BM|0xF6,0,rs);
    output_byte(imm);
  }
  else {
    x_rr(0xF7,0,rs);
    output_w32(imm);
  }
}
void emit_testimm(int rs,int imm)
{
  assem_debug("test $%x,%s\n",imm,regname[rs]);
  x_testimm(HR(rs),imm);
  x_flags=1;
}

void emit_not(int rs,int rt)
{
  assem_debug("not %s,%s\n",regname[rs],regname[rt]);
  if(rs!=rt) x_mov32(HR(rs),HR(rt));
  x_rr(0xF7,2,HR(rt));
}

// rt = rs1 op rs2, for and, or and xor
static void x_alu3(int op,int rs1,int rs2,int rt)
{
  if(rt==rs1) x_alu(0,op,rs2,rt);
  else if(rt==rs2) x_alu(0,op,rs1,rt);
  else {
    x_mov32(rs1,rt);
    x_alu(0,op,rs2,rt);
  }
  x_flags=0;
}
void emit_and(unsigned int rs1,unsigned int rs2,unsigned int rt)
{
  assem_debug("and %s,%s,%s\n",regname[rs1],regname[rs2],regname[rt]);
  x_alu3(X_AND,HR(rs1),HR(rs2),HR(rt));
}
void emit_or(unsigned int rs1,unsigned int rs2,unsigned int rt)
{
  assem_debug("or %s,%s,%s\n",regname[rs1],regname[rs2],regname[rt]);
  x_alu3(X_OR,HR(rs1),HR(rs2),HR(rt));
}
void emit_xor(unsigned int rs1,unsigned int rs2,unsigned int rt)
{
  assem_debug("xor %s,%s,%s\n",regname[rs1],regname[rs2],regname[rt]);
  x_alu3(X_XOR,HR(rs1),HR(rs2),HR(rt));
}

// lea: the flags stay
void emit_addimm(unsigned int rs,int imm,unsigned int rt)
{
  assem_debug("lea %d(%s),%s\n",imm,regname[rs],regname[rt]);
  if(imm!=0) x_rm(0x8D,HR(rt),HR(rs),-1,0,imm);
  else if(rs!=rt) emit_mov(rs,rt);
}

void emit_addimm_and_set_flags(int imm,int rt)
{
  assem_debug("add $%d,%s\n",imm,regname[rt]);
  x_alu_imm(0,X_ADD,HR(rt),imm);
  x_flags=1;
}
void emit_addimm_no_flags(u32 imm,unsigned int rt)
{
  emit_addimm(rt,imm,rt);
}

void emit_addnop(unsigned int r)
{
  assem_debug("nop\n");
  output_byte(0x90);
}

void emit_andimm(int rs,int imm,int rt)
{
  assem_debug("and $%x,%s,%s\n",imm,regname[rs],regname[rt]);
  if(imm==0) emit_zeroreg(rt);
  else {
    if(rs!=rt) x_mov32(HR(rs),HR(rt));
    if((u32)imm!=0xFFFFFFFF) {
      x_alu_imm(0,X_AND,HR(rt),imm);
      x_flags=0;
    }
  }
}

void emit_orimm(int rs,int imm,int rt)
{
  assem_debug("or $%x,%s,%s\n",imm,regname[rs],regname[rt]);
  if(rs!=rt) x_mov32(HR(rs),HR(rt));
  if(imm!=0) {
    x_alu_imm(0,X_OR,HR(rt),imm);
    x_flags=0;
  }
}

void emit_xorimm(int rs,int imm,int rt)
{
  assem_debug("xor $%x,%s,%s\n",imm,regname[rs],regname[rt]);
  if(rs!=rt) x_mov32(HR(rs),HR(rt));
  if(imm!=0) {
    x_alu_imm(0,X_XOR,HR(rt),imm);
    x_flags=0;
  }
}

// rt = rs shifted or rotated by a constant
static void x_shiftimm(int op,int rs,unsigned int imm,int rt)
{
  assert(imm>0);
  assert(imm<32);
  if(rs!=rt) x_mov32(rs,rt);
  x_shift(0,op,rt,imm);
  x_flags=0;
}
void emit_shlimm(int rs,unsigned int imm,int rt)
{
  assem_debug("shl $%d,%s,%s\n",imm,regname[rs],regname[rt]);
  x_shiftimm(X_SHL,HR(rs),imm,HR(rt));
}
void emit_shrimm(int rs,unsigned int imm,int rt)
{
  assem_debug("shr $%d,%s,%s\n",imm,regname[rs],regname[rt]);
  x_shiftimm(X_SHR,HR(rs),imm,HR(rt));
}
void emit_sarimm(int rs,unsigned int imm,int rt)
{
  assem_debug("sar $%d,%s,%s\n",imm,regname[rs],regname[rt]);
  x_shiftimm(X_SAR,HR(rs),imm,HR(rt));
}
void emit_rorimm(int rs,unsigned int imm,int rt)
{
  assem_debug("ror $%d,%s,%s\n",imm,regname[rs],regname[rt]);
  x_shiftimm(X_ROR,HR(rs),imm,HR(rt));
}

// The two low bytes swapped, the high half kept
void emit_swapb(int rs,int rt)
{
  assem_debug("swapb %s,%s\n",regname[rs],regname[rt]);
  if(rs!=rt) x_mov32(HR(rs),HR(rt));
  x_shift(X_66,X_ROR,HR(rt),8);
  x_flags=0;
}

// rt = (rs >> imm) | (rs2 << (32-imm))
void emit_shrdimm(int rs,int rs2,unsigned int imm,int rt)
{
  int high=HR(rs2);
  assem_debug("shrd $%d,%s,%s,%s\n",imm,regname[rs2],regname[rs],regname[rt]);
  assert(imm>0);
  assert(imm<32);
  if(rs==rs2) {
    emit_rorimm(rs,imm,rt);
    return;
  }
  if(rs2==rt) { // rt is written first
    x_mov32(high,X_T1);
    high=X_T1;
  }
  if(rs!=rt) x_mov32(HR(rs),HR(rt));
  x_rr(X_0F|0xAC,high,HR(rt));
  output_byte(imm);
  x_flags=0;
}

void emit_cmpimm(int rs,int imm)
{
  assem_debug("cmp $%d,%s\n",imm,regname[rs]);
  x_alu_imm(0,X_CMP,HR(rs),imm);
  x_flags=1;
}

// The flags of rs - rt
void emit_cmp(int rs,int rt)
{
  assem_debug("cmp %s,%s\n",regname[rt],regname[rs]);
  x_alu(0,X_CMP,HR(rt),HR(rs));
  x_flags=1;
}

void emit_movzbl_reg(int rs, int rt)
{
  assem_debug("movzbl %s,%s\n",regname[rs],regname[rt]);
  x_rr(X_0F|X_BM|0xB6,HR(rt),HR(rs));
}
void emit_movzwl_reg(int rs, int rt)
{
  assem_debug("movzwl %s,%s\n",regname[rs],regname[rt]);
  x_rr(X_0F|0xB7,HR(rt),HR(rs));
}
void emit_movsbl_reg(int rs, int rt)
{
  assem_debug("movsbl %s,%s\n",regname[rs],regname[rt]);
  x_rr(X_0F|X_BM|0xBE,HR(rt),HR(rs));
}
void emit_movswl_reg(int rs, int rt)
{
  assem_debug("movswl %s,%s\n",regname[rs],regname[rt]);
  x_rr(X_0F|0xBF,HR(rt),HR(rs));
}

/* SH2 instructions setting the T bit (bit 0 of SR) */

void emit_sh2tst(int s1, int s2, int sr, int temp)
{
  assem_debug("sh2tst %s,%s\n",regname[s1],regname[s2]);
  x_rr(0x85,HR(s1),HR(s2));
  x_set_t(HR(sr),X_E);
}
void emit_sh2tstimm(int s, int imm, int sr, int temp)
{
  assem_debug("sh2tst $%x,%s\n",imm,regname[s]);
  x_testimm(HR(s),imm);
  x_set_t(HR(sr),X_E);
}
void emit_cmpeq(int s1, int s2, int sr, int temp)
{
  assem_debug("cmpeq %s,%s\n",regname[s1],regname[s2]);
  x_alu(0,X_CMP,HR(s2),HR(s1));
  x_set_t(HR(sr),X_E);
}
void emit_cmpeqimm(int s, int imm, int sr, int temp)
{
  assem_debug("cmpeq $%d,%s\n",imm,regname[s]);
  x_alu_imm(0,X_CMP,HR(s),imm);
  x_set_t(HR(sr),X_E);
}
// The flags of s2 - s1, then the condition
void emit_cmpge(int s1, int s2, int sr, int temp)
{
  assem_debug("cmpge %s,%s\n",regname[s1],regname[s2]);
  x_alu(0,X_CMP,HR(s1),HR(s2));
  x_set_t(HR(sr),X_GE);
}
void emit_cmpgt(int s1, int s2, int sr, int temp)
{
  assem_debug("cmpgt %s,%s\n",regname[s1],regname[s2]);
  x_alu(0,X_CMP,HR(s1),HR(s2));
  x_set_t(HR(sr),X_G);
}
void emit_cmphi(int s1, int s2, int sr, int temp)
{
  assem_debug("cmphi %s,%s\n",regname[s1],regname[s2]);
  x_alu(0,X_CMP,HR(s1),HR(s2));
  x_set_t(HR(sr),X_A);
}
void emit_cmphs(int s1, int s2, int sr, int temp)
{
  assem_debug("cmphs %s,%s\n",regname[s1],regname[s2]);
  x_alu(0,X_CMP,HR(s1),HR(s2));
  x_set_t(HR(sr),X_NC);
}
void emit_dt(int t, int sr)
{
  assem_debug("dt %s\n",regname[t]);
  x_alu_imm(0,X_ADD,HR(t),-1);
  x_set_t(HR(sr),X_E);
}
void emit_cmppz(int s, int sr)
{
  assem_debug("cmppz %s\n",regname[s]);
  x_alu_imm(0,X_CMP,HR(s),0);
  x_set_t(HR(sr),X_GE);
}
void emit_cmppl(int s, int sr, int temp)
{
  assem_debug("cmppl %s\n",regname[s]);
  x_alu_imm(0,X_CMP,HR(s),0);
  x_set_t(HR(sr),X_G);
}
// t = t + s + T, T = carry
void emit_addc(int s, int t, int sr)
{
  assem_debug("addc %s,%s\n",regname[s],regname[t]);
  x_t_to_carry(HR(sr));
  x_alu(0,X_ADC,HR(s),HR(t));
  x_carry_to_t(HR(sr));
}
// t = t - s - T, T = borrow
void emit_subc(int s, int t, int sr)
{
  assem_debug("subc %s,%s\n",regname[s],regname[t]);
  x_t_to_carry(HR(sr));
  x_alu(0,X_SBB,HR(s),HR(t));
  x_carry_to_t(HR(sr));
}
// ADDV/SUBV: t = t +/- s, T = signed overflow
void emit_addv(int s, int t, int sr)
{
  assem_debug("addv %s,%s\n",regname[s],regname[t]);
  x_alu(0,X_ADD,HR(s),HR(t));
  x_set_t(HR(sr),X_O);
}
void emit_subv(int s, int t, int sr)
{
  assem_debug("subv %s,%s\n",regname[s],regname[t]);
  x_alu(0,X_SUB,HR(s),HR(t));
  x_set_t(HR(sr),X_O);
}
// NEGC Rm,Rn: rt = 0 - rs - T, T = borrow (rt<0: only T)
void emit_negc(int rs, int rt, int sr)
{
  assem_debug("negc %s\n",regname[rs]);
  x_t_to_carry(HR(sr));
  x_movimm32(X_T1,0);
  x_alu(0,X_SBB,HR(rs),X_T1);
  x_carry_to_t(HR(sr));
  if(rt>=0) x_mov32(X_T1,HR(rt));
}
// A shift or rotation by one whose carry out is T (rcl and rcr take T in)
static void x_shift_t(int op,int t,int sr)
{
  x_t_to_carry(sr);
  x_shift(0,op,t,1);
  x_carry_to_t(sr);
}
void emit_shrsr(int t, int sr)
{
  assem_debug("shrsr %s\n",regname[t]);
  x_shift_t(X_SHR,HR(t),HR(sr));
}
void emit_sarsr(int t, int sr)
{
  assem_debug("sarsr %s\n",regname[t]);
  x_shift_t(X_SAR,HR(t),HR(sr));
}
void emit_shlsr(int t, int sr)
{
  assem_debug("shlsr %s\n",regname[t]);
  x_shift_t(X_SHL,HR(t),HR(sr));
}
void emit_rotl(int t)
{
  assem_debug("rol %s\n",regname[t]);
  x_shift(0,X_ROL,HR(t),1);
  x_flags=0;
}
void emit_rotlsr(int t, int sr)
{
  assem_debug("rotlsr %s\n",regname[t]);
  x_shift_t(X_ROL,HR(t),HR(sr));
}
void emit_rotr(int t)
{
  assem_debug("ror %s\n",regname[t]);
  x_shift(0,X_ROR,HR(t),1);
  x_flags=0;
}
void emit_rotrsr(int t, int sr)
{
  assem_debug("rotrsr %s\n",regname[t]);
  x_shift_t(X_ROR,HR(t),HR(sr));
}
void emit_rotclsr(int t, int sr)
{
  assem_debug("rotclsr %s\n",regname[t]);
  x_shift_t(X_RCL,HR(t),HR(sr));
}
void emit_rotcrsr(int t, int sr)
{
  assem_debug("rotcrsr %s\n",regname[t]);
  x_shift_t(X_RCR,HR(t),HR(sr));
}

void emit_cmpstr(int s1, int s2, int sr, int temp)
{
  // T is set if any byte of s1 and s2 is equal: (x-0x01010101)&~x&0x80808080
  // is nonzero exactly when x=s1^s2 has a zero byte
  assem_debug("cmpstr %s,%s\n",regname[s1],regname[s2]);
  x_mov32(HR(s1),X_T1);
  x_alu(0,X_XOR,HR(s2),X_T1);
  x_rm(0x8D,X_T2,X_T1,-1,0,-0x01010101); // lea
  x_rr(0xF7,2,X_T1);                     // not
  x_alu(0,X_AND,X_T1,X_T2);
  x_testimm(X_T2,0x80808080);
  x_set_t(HR(sr),X_NE);
}

// DIV0S: Q = the sign of s2, M = the sign of s1, T = Q^M; SR keeps its
// bits 1-7
void emit_div0s(int s1, int s2, int sr, int temp)
{
  int r=HR(sr);
  assem_debug("div0s %s,%s\n",regname[s1],regname[s2]);
  x_alu_imm(0,X_AND,r,0xfe);
  x_mov32(HR(s2),X_T1);
  x_shift(0,X_SHR,X_T1,31);
  x_shift(0,X_SHL,X_T1,8);
  x_alu(0,X_OR,X_T1,r); // Q
  x_mov32(HR(s1),X_T1);
  x_shift(0,X_SHR,X_T1,31);
  x_shift(0,X_SHL,X_T1,9);
  x_alu(0,X_OR,X_T1,r); // M
  x_mov32(HR(s1),X_T1);
  x_alu(0,X_XOR,HR(s2),X_T1);
  x_shift(0,X_SHR,X_T1,31);
  x_alu(0,X_OR,X_T1,r); // T=Q^M
  x_flags=0;
}

void emit_multiply(unsigned int rs1,unsigned int rs2,unsigned int rt)
{
  assem_debug("imul %s,%s,%s\n",regname[rs1],regname[rs2],regname[rt]);
  if(rt==rs1) x_rr(X_0F|0xAF,HR(rt),HR(rs2));
  else if(rt==rs2) x_rr(X_0F|0xAF,HR(rt),HR(rs1));
  else {
    x_mov32(HR(rs1),HR(rt));
    x_rr(X_0F|0xAF,HR(rt),HR(rs2));
  }
  x_flags=0;
}
// The 64-bit product of the scratch registers, in two halves
static void x_mull(unsigned int hi, unsigned int lo)
{
  x_rr(X_W|X_0F|0xAF,X_T1,X_T2);
  x_mov64(X_T1,HR(hi));
  x_shift(X_W,X_SHR,HR(hi),32);
  x_mov32(X_T1,HR(lo));
  x_flags=0;
}
void emit_umull(unsigned int rs1, unsigned int rs2, unsigned int hi, unsigned int lo)
{
  assem_debug("umull %s,%s,%s,%s\n",regname[rs1],regname[rs2],regname[hi],regname[lo]);
  x_mov32(HR(rs1),X_T1);
  x_mov32(HR(rs2),X_T2);
  x_mull(hi,lo);
}
void emit_smull(unsigned int rs1, unsigned int rs2, unsigned int hi, unsigned int lo)
{
  assem_debug("smull %s,%s,%s,%s\n",regname[rs1],regname[rs2],regname[hi],regname[lo]);
  x_rr(X_W|0x63,X_T1,HR(rs1)); // movslq
  x_rr(X_W|0x63,X_T2,HR(rs2));
  x_mull(hi,lo);
}

/* Memory access. Guest memory is accessed at address + memory_map entry*4:
   the 64-bit entries are (host - guest)>>2 with the write-protect (bit 62)
   and unmapped (bit 63) flags on top, which the scaling drops. */

void emit_readword_indexed(int offset, int rs, int rt)
{
  assem_debug("mov %d(%s),%s\n",offset,regname[rs],regname[rt]);
  x_rm(0x8B,HR(rt),HR(rs),-1,0,offset);
}
void emit_readword_indexed_map(int addr, int rs, int map, int rt)
{
  if(map<0) emit_readword_indexed(addr, rs, rt);
  else {
    assem_debug("mov %d(%s,%s,4),%s\n",addr,regname[rs],regname[map],regname[rt]);
    x_rm(0x8B,HR(rt),HR(rs),HR(map),2,addr);
  }
}
void emit_movsbl_indexed(int offset, int rs, int rt)
{
  assem_debug("movsbl %d(%s),%s\n",offset,regname[rs],regname[rt]);
  x_rm(X_0F|0xBE,HR(rt),HR(rs),-1,0,offset);
}
void emit_movsbl_indexed_map(int addr, int rs, int map, int rt)
{
  if(map<0) emit_movsbl_indexed(addr, rs, rt);
  else {
    assem_debug("movsbl %d(%s,%s,4),%s\n",addr,regname[rs],regname[map],regname[rt]);
    x_rm(X_0F|0xBE,HR(rt),HR(rs),HR(map),2,addr);
  }
}
void emit_movswl_indexed(int offset, int rs, int rt)
{
  assem_debug("movswl %d(%s),%s\n",offset,regname[rs],regname[rt]);
  x_rm(X_0F|0xBF,HR(rt),HR(rs),-1,0,offset);
}
void emit_movswl_indexed_map(int addr, int rs, int map, int rt)
{
  if(map<0) emit_movswl_indexed(addr, rs, rt);
  else {
    assem_debug("movswl %d(%s,%s,4),%s\n",addr,regname[rs],regname[map],regname[rt]);
    x_rm(X_0F|0xBF,HR(rt),HR(rs),HR(map),2,addr);
  }
}
void emit_movzbl_indexed(int offset, int rs, int rt)
{
  assem_debug("movzbl %d(%s),%s\n",offset,regname[rs],regname[rt]);
  x_rm(X_0F|0xB6,HR(rt),HR(rs),-1,0,offset);
}
void emit_movzwl_indexed(int offset, int rs, int rt)
{
  assem_debug("movzwl %d(%s),%s\n",offset,regname[rs],regname[rt]);
  x_rm(X_0F|0xB7,HR(rt),HR(rs),-1,0,offset);
}
void emit_readword(pointer addr, int rt)
{
  assem_debug("mov [%lx],%s\n",addr,regname[rt]);
  x_abs(0x8B,HR(rt),addr,0);
}
void emit_movsbl(pointer addr, int rt)
{
  x_abs(X_0F|0xBE,HR(rt),addr,0);
}
void emit_movswl(pointer addr, int rt)
{
  x_abs(X_0F|0xBF,HR(rt),addr,0);
}
void emit_movzbl(pointer addr, int rt)
{
  x_abs(X_0F|0xB6,HR(rt),addr,0);
}
void emit_movzwl(pointer addr, int rt)
{
  x_abs(X_0F|0xB7,HR(rt),addr,0);
}

void emit_writeword_indexed(int rt, int offset, int rs)
{
  assem_debug("mov %s,%d(%s)\n",regname[rt],offset,regname[rs]);
  x_rm(0x89,HR(rt),HR(rs),-1,0,offset);
}
void emit_writeword_indexed_map(int rt, int addr, int rs, int map, int temp)
{
  if(map<0) emit_writeword_indexed(rt, addr, rs);
  else {
    assem_debug("mov %s,%d(%s,%s,4)\n",regname[rt],addr,regname[rs],regname[map]);
    x_rm(0x89,HR(rt),HR(rs),HR(map),2,addr);
  }
}
void emit_writehword_indexed(int rt, int offset, int rs)
{
  assem_debug("movw %s,%d(%s)\n",regname[rt],offset,regname[rs]);
  x_rm(X_66|0x89,HR(rt),HR(rs),-1,0,offset);
}
void emit_writehword_indexed_map(int rt, int addr, int rs, int map, int temp)
{
  if(map<0) emit_writehword_indexed(rt, addr, rs);
  else {
    assem_debug("movw %s,%d(%s,%s,4)\n",regname[rt],addr,regname[rs],regname[map]);
    x_rm(X_66|0x89,HR(rt),HR(rs),HR(map),2,addr);
  }
}
void emit_writebyte_indexed(int rt, int offset, int rs)
{
  assem_debug("movb %s,%d(%s)\n",regname[rt],offset,regname[rs]);
  x_rm(X_BR|0x88,HR(rt),HR(rs),-1,0,offset);
}
void emit_writebyte_indexed_map(int rt, int addr, int rs, int map, int temp)
{
  if(map<0) emit_writebyte_indexed(rt, addr, rs);
  else {
    assem_debug("movb %s,%d(%s,%s,4)\n",regname[rt],addr,regname[rs],regname[map]);
    x_rm(X_BR|0x88,HR(rt),HR(rs),HR(map),2,addr);
  }
}
void emit_writeword(int rt, pointer addr)
{
  assem_debug("mov %s,[%lx]\n",regname[rt],addr);
  x_abs(0x89,HR(rt),addr,0);
}
void emit_writehword(int rt, pointer addr)
{
  x_abs(X_66|0x89,HR(rt),addr,0);
}
void emit_writebyte(int rt, pointer addr)
{
  x_abs(X_BR|0x88,HR(rt),addr,0);
}

// Byte read-modify-write in place: and, or, xor (or cmp) with a constant
static void x_rmw(int op,int addr,int map,int imm)
{
  assert(map>=0);
  x_rm(0x80,op,HR(addr),HR(map),2,0);
  output_byte(imm);
  x_flags=0;
}
void emit_rmw_andimm(int addr, int map, int imm)
{
  assem_debug("andb $%x,(%s,%s,4)\n",imm,regname[addr],regname[map]);
  x_rmw(X_AND,addr,map,imm);
}
void emit_rmw_xorimm(int addr, int map, int imm)
{
  assem_debug("xorb $%x,(%s,%s,4)\n",imm,regname[addr],regname[map]);
  x_rmw(X_XOR,addr,map,imm);
}
void emit_rmw_orimm(int addr, int map, int imm)
{
  assem_debug("orb $%x,(%s,%s,4)\n",imm,regname[addr],regname[map]);
  x_rmw(X_OR,addr,map,imm);
}
void emit_sh2tas(int addr, int map, int sr)
{
  assem_debug("tas (%s,%s,4)\n",regname[addr],regname[map]);
  x_rmw(X_CMP,addr,map,0);
  x_set_t(HR(sr),X_E);
  x_rmw(X_OR,addr,map,0x80);
}

// Load return address
void emit_load_return_address(unsigned int rt)
{
  // (assumes this instruction will be followed by a 5-byte jmp instruction)
  assem_debug("lea 5(%%rip),%s\n",regname[rt]);
  x_op(X_W|0x8D,HR(rt),-1,-1);
  output_byte(((HR(rt)&7)<<3)|5);
  output_w32(5);
}

void emit_prefetch(void *addr)
{
}

// Save registers before function call: the caller-save registers the
// allocator uses (0-3), in dynarec_local's scratch words
void save_regs(u32 reglist)
{
  int hr;
  reglist&=0xf;
  for(hr=0;hr<4;hr++)
    if((reglist>>hr)&1) x_abs(X_W|0x89,HR(hr),DL+hr*8,0);
}
// Restore registers after function call
void restore_regs(u32 reglist)
{
  int hr;
  reglist&=0xf;
  for(hr=0;hr<4;hr++)
    if((reglist>>hr)&1) x_abs(X_W|0x8B,HR(hr),DL+hr*8,0);
}

/* Stubs/epilogue */

void emit_extjump(pointer addr, int target)
{
  // Careful about the code output here, get_pointer needs to parse it.
  x_movimm32(RAX,target);
  x_abs(X_W|0x8D,RSI,addr,0); // lea addr(%rip),%rsi
  emit_jmp((pointer)dyna_linker);
}

void do_readstub(int n)
{
  assem_debug("do_readstub %x\n",start+(int)stubs[n][3]*2);
  set_jump_target(stubs[n][1],(pointer)out);
  int type=stubs[n][0];
  int i=stubs[n][3];
  int rs=stubs[n][4];
  struct regstat *i_regs=(struct regstat *)stubs[n][5];
  u32 reglist=stubs[n][7];
  signed char *i_regmap=i_regs->regmap;
  int addr=get_reg(i_regmap,AGEN1+(i&1));
  int rt;

  rt=get_reg(i_regmap,rt1[i]==TBIT?-1:rt1[i]);
  assert(rs>=0);
  if(addr<0) addr=rt;
  if(addr<0) addr=get_reg(i_regmap,-1);
  assert(addr>=0);
  save_regs(reglist);
  if(type==LOADB_STUB) emit_xorimm(rs,1,0);
  else {if(rs!=0) emit_mov(rs,0);}
  int cc=get_reg(i_regmap,CCREG);
  if(cc<0) {
    emit_loadreg(CCREG,2);
  }
  if(type==LOADB_STUB)
    emit_call((pointer)DynarecReadByte);
  if(type==LOADW_STUB)
    emit_call((pointer)DynarecReadWord);
  if(type==LOADL_STUB)
    emit_call((pointer)DynarecReadLong);
  if(type==LOADS_STUB)
  {
    // RTE instruction, pop PC and SR from stack
    int pc=get_reg(i_regmap,RTEMP);
    assert(pc>=0);
    if(is_callersave(rs))
      emit_writeword(rs,DL+DL_STUBTEMP1);
    emit_call((pointer)DynarecReadLong);
    if(is_callersave(rs)&&rs!=0)
      emit_readword(DL+DL_STUBTEMP1,rs);
    if(pc==0) {
      emit_writeword(0,DL+DL_STUBTEMP1);
    }
    else
    {
      if(is_callersave(pc))
        emit_writeword(0,DL+DL_STUBTEMP1);
      else
        emit_mov(0,pc);
      if(rs==0) {
        emit_readword(DL+DL_STUBTEMP1,rs);
        emit_addimm(rs,4,rs);
      }else
        emit_addimm(rs,4,0);
    }
    emit_call((pointer)DynarecReadLong);
    assert(rt>=0);
    if(rt!=0) emit_mov(0,rt);
    if(is_callersave(pc))
      emit_readword(DL+DL_STUBTEMP1,pc);
  }
  else if(type==LOADB_STUB)
  {
    if(rt>=0) emit_movsbl_reg(0,rt);
  }
  else if(type==LOADW_STUB)
  {
    if(rt>=0) emit_movswl_reg(0,rt);
  }
  else
  {
    if(rt>0) emit_mov(0,rt);
  }
  restore_regs(reglist);
  if(type==LOADS_STUB) emit_addimm(rs,8,rs);
  emit_jmp(stubs[n][2]); // return address
}

void inline_readstub(int type, int i, u32 addr, signed char regmap[], int target, int adj, u32 reglist)
{
  assem_debug("inline_readstub\n");
  int rt=get_reg(regmap,target);
  if(rt<0) rt=get_reg(regmap,-1);
  assert(rt>=0);
  save_regs(reglist);
  emit_movimm(addr,0);
  if(type==LOADB_STUB)
    emit_call((pointer)DynarecReadByte);
  if(type==LOADW_STUB)
    emit_call((pointer)DynarecReadWord);
  if(type==LOADL_STUB)
    emit_call((pointer)DynarecReadLong);
  assert(type!=LOADS_STUB);
  if(type==LOADB_STUB)
  {
    if(rt>=0) emit_movsbl_reg(0,rt);
  }
  else if(type==LOADW_STUB)
  {
    if(rt>=0) emit_movswl_reg(0,rt);
  }
  else
  {
    if(rt>0) emit_mov(0,rt);
  }

  restore_regs(reglist);
}

/* After a word-write stub's call: if the write woke the other CPU (DynarecWriteWord set
   the CPU's kick), end this slice at the next cycle check, keeping the cycles left (see
   DynarecWriteWord and assem_arm.c). Registers 0-2 are free here (after the call, before
   restore_regs). The count may be out of HOST_CCREG, in its slot: a block can spill it, and
   HOST_CCREG then holds another register's value or nothing. */
#define KICK_CC (CLOCK_DIVIDER*YAB_CALLCAP)
static void emit_kick_yield(signed char regmap[])
{
  pointer jaddr;
  emit_movimm_ptr((pointer)&yab_time[slave],1);
  emit_readword_indexed(DRC_TIME_KICK,1,0);
  emit_test(0,0);
  jaddr=(pointer)out;
  emit_jeq(0);
  emit_zeroreg(0);
  emit_writeword_indexed(0,DRC_TIME_KICK,1);
  emit_readword_indexed(DRC_TIME_LEFT,1,0);
  if(regmap[HOST_CCREG]==CCREG) {
    emit_add(0,HOST_CCREG,0);
    emit_movimm(KICK_CC,2);
    emit_sub(0,2,0);
    emit_writeword_indexed(0,DRC_TIME_LEFT,1);
    emit_movimm(KICK_CC,HOST_CCREG);
  } else {
    emit_loadreg(CCREG,2);
    emit_add(0,2,0);
    emit_movimm(KICK_CC,2);
    emit_sub(0,2,0);
    emit_writeword_indexed(0,DRC_TIME_LEFT,1);
    emit_storereg(CCREG,2);
  }
  set_jump_target(jaddr,(pointer)out);
}

/* A store the inline path sends here: its page holds compiled code.
   - The value already in memory changes nothing: the stub compares and goes
     straight back. Games keep variables beside their code and rewrite them
     unchanged thousands of times a frame.
   - A changed word of work RAM that no block was compiled from
     (store_code_test, linkage_x64.s) is stored here, and the page keeps its
     protection.
   - A word of code, or the BIOS ROM, goes on to the call.
   Not for an unmapped page (bit 63: the address is no host memory), nor for
   a game with a cache fix, whose stores DynarecCacheWrite also watches. The
   map register is the one the inline path tested, in the bt just before the
   branch here (do_map_w_branch: REX.W 0F BA /4 62). */
void store_code_test();
static void do_writestub_same(int type,pointer branch,int rs,int rt,pointer retaddr)
{
  u8 *bt=(u8 *)branch-5;
  pointer unmapped,differs,code,unaligned=0;
  int map;
  if((bt[0]&0xFE)!=0x48||bt[1]!=0x0F||bt[2]!=0xBA||(bt[3]&0xF8)!=0xE0||bt[4]!=62||cachefix_get()) return;
  map=(bt[3]&7)|((bt[0]&1)<<3);
  /* A long not on 4 bytes, or a word on an odd byte, spans two words of the code bitmap, which
     store_code_test reads one of: those go the slow way, which invalidates */
  if(type!=STOREB_STUB) {
    emit_testimm(rs,type==STOREL_STUB?3:1);
    unaligned=(pointer)out;
    emit_jcc(X_NE,0);
  }
  x_rr(X_W|0x85,map,map);                     // test map,map
  unmapped=(pointer)out;
  emit_jcc(X_S,0);
  if(type==STOREL_STUB) {
    x_mov32(HR(rt),X_T1);
    x_shift(0,X_ROR,X_T1,16);                 // the word as stored, halves swapped
    x_rm(0x39,X_T1,HR(rs),map,2,0);           // cmp %edi,(rs,map,4)
  } else if(type==STOREW_STUB) {
    x_rm(X_66|0x39,HR(rt),HR(rs),map,2,0);    // cmp rt's low word,(rs,map,4)
  } else {
    x_rm(X_BR|0x38,HR(rt),HR(rs),map,2,0);    // cmp rt's low byte,(rs,map,4)
  }
  differs=(pointer)out;
  emit_jcc(X_NE,0);
  emit_jmp(retaddr);
  set_jump_target(differs,(pointer)out);
  x_mov32(HR(rs),X_T1);
  output_byte(0xE8);                          // call: carry clear for a data word
  x_rel32((pointer)store_code_test);
  code=(pointer)out;
  emit_jcc(X_C,0);
  if(type==STOREL_STUB) {
    x_mov32(HR(rt),X_T1);
    x_shift(0,X_ROR,X_T1,16);
    x_rm(0x89,X_T1,HR(rs),map,2,0);           // mov %edi,(rs,map,4)
  } else if(type==STOREW_STUB) {
    x_rm(X_66|0x89,HR(rt),HR(rs),map,2,0);
  } else {
    x_rm(X_BR|0x88,HR(rt),HR(rs),map,2,0);
  }
  emit_jmp(retaddr);
  set_jump_target(unmapped,(pointer)out);
  set_jump_target(code,(pointer)out);
  if(unaligned) set_jump_target(unaligned,(pointer)out);
  x_flags=0;
}

void do_writestub(int n)
{
  assem_debug("do_writestub %x\n",start+(int)stubs[n][3]*2);
  set_jump_target(stubs[n][1],(pointer)out);
  int type=stubs[n][0];
  int i=stubs[n][3];
  int rs=stubs[n][4];
  struct regstat *i_regs=(struct regstat *)stubs[n][5];
  u32 reglist=stubs[n][7];
  signed char *i_regmap=i_regs->regmap;
  int addr=get_reg(i_regmap,AGEN1+(i&1));
  int rt=get_reg(i_regmap,rs1[i]);
  assert(rs>=0);
  assert(rt>=0);
  if(addr<0) addr=get_reg(i_regmap,-1);
  assert(addr>=0);
  do_writestub_same(type,stubs[n][1],rs,rt,stubs[n][2]);
  save_regs(reglist);
  // address in register 0, data in register 1
  if(rs!=0) {
    if(rt==0) {
      if(rs==1) {
        emit_mov(0,15);
        emit_mov(1,0);
        emit_mov(15,1);
      } else {
        emit_mov(rt,1);
        emit_mov(rs,0);
      }
    }
    else {
      emit_mov(rs,0);
      if(rt!=1) emit_mov(rt,1);
    }
  }
  else if(rt!=1) emit_mov(rt,1);

  if(type==STOREB_STUB)
    emit_call((pointer)WriteInvalidateByteSwapped);
  if(type==STOREW_STUB)
    emit_call((pointer)WriteInvalidateWord);
  if(type==STOREL_STUB)
    emit_call((pointer)WriteInvalidateLong);
  if(type==STOREW_STUB) emit_kick_yield(i_regmap);

  restore_regs(reglist);
  emit_jmp(stubs[n][2]); // return address
}

void inline_writestub(int type, int i, u32 addr, signed char regmap[], int target, int adj, u32 reglist)
{
  assem_debug("inline_writestub\n");
  int rt=get_reg(regmap,target);
  assert(rt>=0);
  save_regs(reglist);
  // address in register 0, data in register 1
  if(rt!=1) emit_mov(rt,1);
  emit_movimm(addr,0);
  if(type==STOREB_STUB)
    emit_call((pointer)WriteInvalidateByte);
  if(type==STOREW_STUB)
    emit_call((pointer)WriteInvalidateWord);
  if(type==STOREL_STUB)
    emit_call((pointer)WriteInvalidateLong);
  if(type==STOREW_STUB) emit_kick_yield(regmap);
  restore_regs(reglist);
}

void do_rmwstub(int n)
{
  assem_debug("do_rmwstub %x\n",start+(int)stubs[n][3]*2);
  set_jump_target(stubs[n][1],(pointer)out);
  int type=stubs[n][0];
  int i=stubs[n][3];
  int rs=stubs[n][4];
  struct regstat *i_regs=(struct regstat *)stubs[n][5];
  u32 reglist=stubs[n][7];
  signed char *i_regmap=i_regs->regmap;
  int addr=get_reg(i_regmap,AGEN1+(i&1));
  assert(rs>=0);
  if(addr<0) addr=get_reg(i_regmap,-1);
  assert(addr>=0);
  save_regs(reglist);
  // address in register 0, data in register 1
  emit_xorimm(rs,1,rs);
  if(rs!=0) emit_mov(rs,0);
  if(is_callersave(rs))
    emit_writeword(0,DL+DL_STUBTEMP1);

  emit_call((pointer)DynarecReadByte);
  if(type==RMWA_STUB)
    emit_andimm(0,imm[i],1);
  if(type==RMWX_STUB)
    emit_xorimm(0,imm[i],1);
  if(type==RMWO_STUB)
    emit_orimm(0,imm[i],1);
  if(type==RMWT_STUB) { // TAS.B
    emit_writeword(0,DL+DL_STUBTEMP2);
    emit_orimm(0,0x80,1);
  }
  if(is_callersave(rs))
    emit_readword(DL+DL_STUBTEMP1,0);
  else
    emit_mov(rs,0);
  emit_call((pointer)WriteInvalidateByte);

  restore_regs(reglist);

  if(opcode2[i]==11) { // TAS.B
    signed char sr;
    emit_readword(DL+DL_STUBTEMP2,HOST_TEMPREG);
    sr=get_reg(i_regs->regmap,SR);
    assert(sr>=0); // Liveness analysis?
    x_testimm(HR(HOST_TEMPREG),0xff);
    x_set_t(HR(sr),X_E);
  }
  emit_jmp(stubs[n][2]); // return address
}

void do_unalignedwritestub(int n)
{
  set_jump_target(stubs[n][1],(pointer)out);
  output_byte(0xCC); // int3
  emit_jmp(stubs[n][2]); // return address
}

pointer do_dirty_stub(int i)
{
  assem_debug("do_dirty_stub %x\n",start+i*2);
  pointer source_aligned=(pointer)source&~3;
  u32 len=(((pointer)source+slen*2+2)&~3)-source_aligned;
  u32 vaddr=start+i*2+slave;
  pointer entry;
  // Careful about the code output here, verify_dirty needs to parse it.
  x_movimm64(RSI,source_aligned);
  x_movimm64(RDX,(pointer)copy);
  x_movimm32(RCX,len);
  x_movimm32(RAX,vaddr);
  emit_call((pointer)verify_code);
  entry=(pointer)out;
  // Another block's registers mean nothing here
  if(drc_junk&4) emit_junk(0x17FF,1);
  load_regs_entry(i);
  if(entry==(pointer)out) entry=instr_addr[i];
  emit_jmp(instr_addr[i]);
  return entry;
}

/* Memory Map */

// map = memory_map[s>>12]; cache is the register MMREG is in, if any
static void x_map_lookup(int s,int ar,int map,int cache,int x)
{
  int base=X_T1;
  assert(s!=map);
  x_mov32(HR(s),HR(map));
  x_shift(0,X_SHR,HR(map),12);
  if(cache>=0) base=HR(cache);
  else x_abs(X_W|0x8D,X_T1,(pointer)memory_map,0); // lea memory_map(%rip),%rdi
  // Schedule this while we wait on the load
  if(x) emit_xorimm(s,x,ar);
  x_rm(X_W|0x8B,HR(map),base,HR(map),3,0); // mov (base,map,8),map
  x_flags=0;
}

int do_map_r(int s,int ar,int map,int cache,int x,int a,int shift,int c,u32 addr)
{
  if(c) {
    return -1; // No mapping
  }
  else {
    x_map_lookup(s,ar,map,cache,x);
  }
  return map;
}
int do_map_r_branch(int map, int c, u32 addr, pointer *jaddr)
{
  if(!c) {
    x_rr(X_W|0x85,HR(map),HR(map)); // test map,map
    *jaddr=(pointer)out;
    emit_jcc(X_S,0);
    x_flags=0;
  }
  return map;
}

int do_map_w(int s,int ar,int map,int cache,int x,int c,u32 addr)
{
  if(c) {
    if(can_direct_write(addr)) {
      // the page's entry, at its own address
      x_abs(X_W|0x8B,HR(map),(pointer)&memory_map[addr>>12],0);
    }
    else
      return -1; // No mapping
  }
  else {
    x_map_lookup(s,ar,map,cache,x);
  }
  return map;
}
void do_map_w_branch(int map, int c, u32 addr, pointer *jaddr)
{
  if(!c||can_direct_write(addr)) {
    // Careful about the code output here, do_writestub_same parses it.
    x_rr(X_W|X_0F|0xBA,4,HR(map)); // bt $62,map
    output_byte(62);
    *jaddr=(pointer)out;
    emit_jcc(X_C,0);
    x_flags=0;
  }
}

// The entry of a constant address is read where it is used (do_map_w)
void generate_map_const(u32 addr,int reg) {
}

/* Special assem */

void do_preload_rhash(int r) {
  // Not needed: the hash is one instruction (below)
}

void do_preload_rhtbl(int ht) {
  pointer table=slave?(pointer)mini_ht_slave:(pointer)mini_ht_master;
  x_abs(X_W|0x8D,HR(ht),table,0); // lea
}

// Offset of the mini_ht entry, divided by 2 (the entries are 16 bytes)
void do_rhash(int rs,int rh) {
  emit_andimm(rs,0xf8,rh);
}

void do_miniht_load(int ht,int rh) {
  assem_debug("lea (%s,%s,2),%s; mov (%s),%s\n",regname[ht],regname[rh],regname[ht],regname[ht],regname[rh]);
  x_rm(X_W|0x8D,HR(ht),HR(ht),HR(rh),1,0);
  x_rm(0x8B,HR(rh),HR(ht),-1,0,0);
}

void do_miniht_jump(int rs,int rh,int ht) {
  x_alu(0,X_CMP,HR(rs),HR(rh));
  emit_jcc(X_NE,jump_vaddr_reg[slave][rs]);
  x_rm(0xFF,4,HR(ht),-1,0,8); // jmp *8(ht)
  x_flags=0;
}

void do_miniht_insert(u32 return_address,int rt,int temp) {
  pointer table=slave?(pointer)mini_ht_slave:(pointer)mini_ht_master;
  pointer entry=table+((return_address&0xFF)>>3)*16;
  emit_movimm(return_address,rt); // PC into link register
  add_to_linker((pointer)out,return_address,1);
  x_abs(X_W|0x8D,HR(temp),(pointer)out+7,0); // lea <block>(%rip),temp (set by the linker)
  x_abs(X_W|0x89,HR(rt),entry,0);
  x_abs(X_W|0x89,HR(temp),entry+8,0);
}

void wb_valid(signed char pre[],signed char entry[],u32 dirty_pre,u32 dirty,u64 u)
{
  int hr,reg;
  for(hr=0;hr<HOST_REGS;hr++) {
    if(hr!=EXCLUDE_REG) {
      reg=pre[hr];
      if(((~u)>>(reg&63))&1) {
        if(reg>=0) {
          if(((dirty_pre&~dirty)>>hr)&1) {
            if(reg>=0&&reg<TBIT) {
              emit_storereg(reg,hr);
            }
          }
        }
      }
    }
  }
}

/* Helpers called from generated code and from linkage_x64.s, as
   assem_arm64.c's. */

void add_link(u32 vaddr,void *src);

static u32 linker_page(u32 vaddr)
{
  u32 page=(vaddr&0xDFFFFFFF)>>12;
  if(page>1024) page=1024+(page&1023);
  return page;
}

// dyna_linker (linkage_x64.s): an external branch at 'branch' is taken
// for the first time. Link it to the target block if the block is clean,
// and return where to go.
pointer DynarecLink(u32 vaddr,pointer branch)
{
  for(;;) {
    u32 page=linker_page(vaddr);
    struct ll_entry *head;
    pointer *ht_bin=hash_table[((vaddr>>16)^vaddr)&0xFFFF];
    /* A block the hash table holds as dirty (its page lost its protection)
       is not in jump_in: it is entered through its check, unlinked, without
       walking the page's list to its end first (a slave's polling loop in
       Marvel Super Heroes vs. Street Fighter: 20,000 calls a frame, 200
       entries each) */
    if(ht_bin[0]==vaddr&&!isclean(ht_bin[1])) return ht_bin[1];
    if(ht_bin[2]==vaddr&&!isclean(ht_bin[3])) return ht_bin[3];
    for(head=jump_in[page];head;head=head->next) {
      if(head->vaddr==vaddr) {
        pointer target=(pointer)head->addr;
        pointer stub=branch_target(branch);
        if(stub!=target) {
          add_link(vaddr,(void *)stub);
          set_jump_target(branch,target);
        }
        return target;
      }
    }
    if(ht_bin[0]==vaddr) return ht_bin[1];
    if(ht_bin[2]==vaddr) return ht_bin[3];
    for(head=jump_dirty[page];head;head=head->next) {
      if(head->vaddr==vaddr) {
        ht_bin[3]=ht_bin[1];
        ht_bin[2]=ht_bin[0];
        ht_bin[1]=(pointer)head->addr;
        ht_bin[0]=vaddr;
        return (pointer)head->addr;
      }
    }
    if(sh2_recompile_block(vaddr)) {
      printf("DynarecLink: can't compile %x\n",vaddr);
      abort();
    }
  }
}

// The work RAM a store from the generated code overwrites, or NULL outside it
static u8 *wram_base(u32 addr)
{
  u32 a=addr&0xDFFFFFFF;
  if((a&0xFE000000)==0x06000000) return HighWram;
  if((a&0xFFF00000)==0x00200000) return LowWram;
  return NULL;
}

// Stores from the generated code that miss the direct path: compiled code
// in the page is invalidated first (cached_code), as in linkage_arm.s. A
// store of the value already in work RAM changes no code and invalidates
// nothing: games rewrite flags every frame beside their code, or inside the
// range a block decoded, and each such store took the page's protection
// away, leaving its blocks to compare their source on every entry
void WriteInvalidateLong(u32 addr, u32 val)
{
  if(!DynarecCacheWrite(addr)) return;
  if((cached_code[addr>>15]>>((addr>>12)&7))&1) {
    u8 *m=wram_base(addr);
    if(!m||T2ReadLong(m,addr&0xFFFFF)!=val) invalidate_addr(addr);
  }
  DynarecWriteLong(addr,val);
}
void WriteInvalidateWord(u32 addr, u32 val)
{
  if(!DynarecCacheWrite(addr)) return;
  val&=0xFFFF;
  if((cached_code[addr>>15]>>((addr>>12)&7))&1) {
    u8 *m=wram_base(addr);
    if(!m||T2ReadWord(m,addr&0xFFFFF)!=val) invalidate_addr(addr);
  }
  DynarecWriteWord(addr,val);
}
static DRC_NOINLINE void WriteInvalidateByteC(u32 addr, u32 val)
{
  if(!DynarecCacheWrite(addr)) return;
  val&=0xFF;
  if((cached_code[addr>>15]>>((addr>>12)&7))&1) {
    u8 *m=wram_base(addr);
    if(!m||T2ReadByte(m,addr&0xFFFFF)!=val) invalidate_addr(addr);
  }
  DynarecWriteByte(addr,val);
}
void WriteInvalidateByte(u32 addr, u32 val)
{
  if(sound_ram_byte(addr)&&!((cached_code[addr>>15]>>((addr>>12)&7))&1)) {
    Sh2SoundRamWriteByte(CurrentSH2,addr,(u8)val);
    return;
  }
  WriteInvalidateByteC(addr,val);
}
void WriteInvalidateByteSwapped(u32 addr, u32 val)
{
  WriteInvalidateByte(addr^1,val);
}

// CPU-architecture-specific initialization
void arch_init() {
}
