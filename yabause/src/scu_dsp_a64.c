/*  This file is part of Yabause.

    Yabause is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    Yabause is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with Yabause; if not, write to the Free Software
    Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
*/

/* The SCU DSP recompiler (scu_dsp_a64.h). The generated code follows ScuExec's interpreter step
   for step: one step of the slice's budget per instruction, the same delayed jumps, the same
   counters, flags and register widths (the interpreter's C expressions on scudspregs_struct's
   bit-fields: AND's result sign-extended, the other ALU results zero-extended, each with bits
   32-47 set from AC's sign). What it doesn't compile it leaves to the interpreter, at the
   instruction boundary before it. */

#include "scu_dsp_a64.h"

u32 scu_dsp_prog_gen = 1;

#ifdef SCU_DSP_A64

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define OFF(f) ((u32)offsetof(scudspregs_struct, f))

/* Host registers. x19-x28 are callee-saved, so they live across calls into C. */
enum { R_DSP = 19, R_TIME = 20, R_AC = 21, R_P = 22, R_ALU = 23, R_RX = 24, R_RY = 25,
       R_FL = 26, R_TAB = 27, R_TGT = 28, RZ = 31 };

/* ProgControlPort.all's bits (checked against the bit-fields in ScuDspJitInit) */
#define F_P 0
#define F_EX 16
#define F_E 18
#define F_C 20
#define F_Z 21
#define F_S 22
#define F_T0 23

#define SLOTS 8
#define SLOT_WORDS (128 * 1024 / 4)
#define MAX_FIXUPS 8192

/* ARM64 condition codes */
enum { EQ = 0, NE = 1, CS = 2, CC = 3, MI = 4, PL = 5, AL = 14 };

/* --- Encodings --------------------------------------------------------------------------- */

static u32 MOVZ(int sf, int rd, u32 imm, int hw) { return (sf ? 0xD2800000u : 0x52800000u) | (hw << 21) | ((imm & 0xffff) << 5) | rd; }
static u32 MOVK(int sf, int rd, u32 imm, int hw) { return (sf ? 0xF2800000u : 0x72800000u) | (hw << 21) | ((imm & 0xffff) << 5) | rd; }
static u32 MOVN(int sf, int rd, u32 imm, int hw) { return (sf ? 0x92800000u : 0x12800000u) | (hw << 21) | ((imm & 0xffff) << 5) | rd; }
static u32 ADDI(int sf, int rd, int rn, u32 imm) { return (sf ? 0x91000000u : 0x11000000u) | (imm << 10) | (rn << 5) | rd; }
static u32 SUBI(int sf, int rd, int rn, u32 imm) { return (sf ? 0xD1000000u : 0x51000000u) | (imm << 10) | (rn << 5) | rd; }
static u32 SUBSI(int sf, int rd, int rn, u32 imm) { return (sf ? 0xF1000000u : 0x71000000u) | (imm << 10) | (rn << 5) | rd; }
static u32 CMPI(int sf, int rn, u32 imm) { return SUBSI(sf, RZ, rn, imm); }
static u32 ADDR(int sf, int rd, int rn, int rm) { return (sf ? 0x8B000000u : 0x0B000000u) | (rm << 16) | (rn << 5) | rd; }
static u32 ADDSR(int sf, int rd, int rn, int rm) { return (sf ? 0xAB000000u : 0x2B000000u) | (rm << 16) | (rn << 5) | rd; }
static u32 SUBSR(int sf, int rd, int rn, int rm) { return (sf ? 0xEB000000u : 0x6B000000u) | (rm << 16) | (rn << 5) | rd; }
static u32 CMPR(int sf, int rn, int rm) { return SUBSR(sf, RZ, rn, rm); }
/* add xd, xn, wm, uxtw #amt */
static u32 ADDUXTW(int rd, int rn, int rm, int amt) { return 0x8B204000u | (rm << 16) | (amt << 10) | (rn << 5) | rd; }
/* Logical, shifted register (LSL by amt) */
static u32 LOG(u32 op32, int sf, int rd, int rn, int rm, int amt) { return op32 | (sf ? 0x80000000u : 0) | (rm << 16) | (amt << 10) | (rn << 5) | rd; }
#define AND_ 0x0A000000u
#define ORR_ 0x2A000000u
#define EOR_ 0x4A000000u
static u32 MOVR(int sf, int rd, int rm) { return LOG(ORR_, sf, rd, RZ, rm, 0); }
static u32 SBFM(int sf, int rd, int rn, int immr, int imms) { return (sf ? 0x93400000u : 0x13000000u) | (immr << 16) | (imms << 10) | (rn << 5) | rd; }
static u32 BFM(int sf, int rd, int rn, int immr, int imms) { return (sf ? 0xB3400000u : 0x33000000u) | (immr << 16) | (imms << 10) | (rn << 5) | rd; }
static u32 UBFM(int sf, int rd, int rn, int immr, int imms) { return (sf ? 0xD3400000u : 0x53000000u) | (immr << 16) | (imms << 10) | (rn << 5) | rd; }
static u32 SXTW(int rd, int rn) { return SBFM(1, rd, rn, 0, 31); }
static u32 UBFX(int sf, int rd, int rn, int lsb, int width) { return UBFM(sf, rd, rn, lsb, lsb + width - 1); }
static u32 SBFX(int sf, int rd, int rn, int lsb, int width) { return SBFM(sf, rd, rn, lsb, lsb + width - 1); }
static u32 BFI(int sf, int rd, int rn, int lsb, int width) { int size = sf ? 64 : 32; return BFM(sf, rd, rn, (size - lsb) % size, width - 1); }
static u32 UBFIZ(int sf, int rd, int rn, int lsb, int width) { int size = sf ? 64 : 32; return UBFM(sf, rd, rn, (size - lsb) % size, width - 1); }
static u32 LSLI(int sf, int rd, int rn, int sh) { int size = sf ? 64 : 32; return UBFM(sf, rd, rn, (size - sh) % size, size - 1 - sh); }
static u32 LSRI(int sf, int rd, int rn, int sh) { return UBFM(sf, rd, rn, sh, sf ? 63 : 31); }
static u32 ASRI(int sf, int rd, int rn, int sh) { return SBFM(sf, rd, rn, sh, sf ? 63 : 31); }
static u32 RORI(int sf, int rd, int rn, int sh) { return (sf ? 0x93C00000u : 0x13800000u) | (rn << 16) | (sh << 10) | (rn << 5) | rd; }
static u32 CSET(int sf, int rd, int cond) { return (sf ? 0x9A800400u : 0x1A800400u) | (RZ << 16) | ((cond ^ 1) << 12) | (RZ << 5) | rd; }
static u32 SMULL(int rd, int rn, int rm) { return 0x9B207C00u | (rm << 16) | (rn << 5) | rd; }
static u32 LDRB(int rt, int rn, u32 off) { return 0x39400000u | (off << 10) | (rn << 5) | rt; }
static u32 STRB(int rt, int rn, u32 off) { return 0x39000000u | (off << 10) | (rn << 5) | rt; }
static u32 LDRH(int rt, int rn, u32 off) { return 0x79400000u | ((off / 2) << 10) | (rn << 5) | rt; }
static u32 STRH(int rt, int rn, u32 off) { return 0x79000000u | ((off / 2) << 10) | (rn << 5) | rt; }
static u32 LDRW(int rt, int rn, u32 off) { return 0xB9400000u | ((off / 4) << 10) | (rn << 5) | rt; }
static u32 STRW(int rt, int rn, u32 off) { return 0xB9000000u | ((off / 4) << 10) | (rn << 5) | rt; }
static u32 LDRX(int rt, int rn, u32 off) { return 0xF9400000u | ((off / 8) << 10) | (rn << 5) | rt; }
static u32 STRX(int rt, int rn, u32 off) { return 0xF9000000u | ((off / 8) << 10) | (rn << 5) | rt; }
/* ldr xt, [xn, xm, lsl #3] */
static u32 LDRXIDX(int rt, int rn, int rm) { return 0xF8607800u | (rm << 16) | (rn << 5) | rt; }
static u32 STPPRE(int rt, int rt2, int rn, int off) { return 0xA9800000u | (((off / 8) & 0x7f) << 15) | (rt2 << 10) | (rn << 5) | rt; }
static u32 STP(int rt, int rt2, int rn, int off) { return 0xA9000000u | (((off / 8) & 0x7f) << 15) | (rt2 << 10) | (rn << 5) | rt; }
static u32 LDP(int rt, int rt2, int rn, int off) { return 0xA9400000u | (((off / 8) & 0x7f) << 15) | (rt2 << 10) | (rn << 5) | rt; }
static u32 LDPPOST(int rt, int rt2, int rn, int off) { return 0xA8C00000u | (((off / 8) & 0x7f) << 15) | (rt2 << 10) | (rn << 5) | rt; }
static u32 BR(int rn) { return 0xD61F0000u | (rn << 5); }
static u32 BLR(int rn) { return 0xD63F0000u | (rn << 5); }
#define RET 0xD65F03C0u
/* Branches with a zero offset, patched later */
#define B_ 0x14000000u
static u32 BCOND(int cond) { return 0x54000000u | cond; }
static u32 CBZW(int rt) { return 0x34000000u | rt; }
static u32 CBNZW(int rt) { return 0x35000000u | rt; }
static u32 TBZ(int rt, int bit) { return 0x36000000u | (bit << 19) | rt; }
static u32 TBNZ(int rt, int bit) { return 0x37000000u | (bit << 19) | rt; }

/* Logical immediates (TST): found by decoding every encoding, as the ARM ARM's DecodeBitMasks */
static int LogImm32(u32 value, u32 *bits)
{
   int immr, imms;
   for (imms = 0; imms < 64; imms++)
      for (immr = 0; immr < 32; immr++) {
         int len, esize, s, r, i;
         u32 elem, out = 0;
         int combined = (~imms) & 0x3f;
         for (len = 5; len >= 0 && !(combined & (1 << len)); len--);
         if (len < 1)
            continue;
         esize = 1 << len;
         s = imms & (esize - 1);
         r = immr & (esize - 1);
         if (s == esize - 1 || immr >= esize)
            continue;
         elem = (s + 1 >= 32) ? 0xffffffffu : ((1u << (s + 1)) - 1);
         if (r)
            elem = ((elem >> r) | (elem << (esize - r))) & (esize == 32 ? 0xffffffffu : ((1u << esize) - 1));
         for (i = 0; i < 32; i += esize)
            out |= elem << i;
         if (out == value) {
            *bits = (immr << 16) | (imms << 10);
            return 1;
         }
      }
   return 0;
}

/* --- The emitter ------------------------------------------------------------------------- */

typedef struct
{
   int pc;          /* the PC stored on the exit; -1: the target in w28 */
   int pending;     /* a jump still pending: jmpaddr below, delayed already 1 */
   s32 jmpaddr;
   int jmp_reg;     /* jmpaddr from w28 */
} Exit;

typedef struct
{
   u32 *start, *p, *end;
   int full;
   /* Branches to entry points (patched once the body is out) and to exit stubs */
   struct { u32 *at; int pc; } entry_fix[MAX_FIXUPS];
   int nentry_fix;
   struct { u32 *at; Exit exit; } exit_fix[MAX_FIXUPS];
   int nexit_fix;
   u32 *entry[256];
   u32 *common_exit;
   int check;       /* the lockstep check: DMA and END left to the interpreter */
   u32 gen;
} Emit;

static void emit(Emit *e, u32 insn)
{
   if (e->p < e->end)
      *e->p++ = insn;
   else
      e->full = 1;
}

static void Patch(u32 *at, u32 *dest)
{
   s64 off = (s64)(dest - at);
   u32 insn = *at;
   if ((insn & 0xFC000000u) == 0x14000000u)
      *at = (insn & 0xFC000000u) | ((u32)off & 0x3ffffff);
   else if ((insn & 0xFF000010u) == 0x54000000u || (insn & 0x7E000000u) == 0x34000000u)
      *at = (insn & ~(0x7ffffu << 5)) | (((u32)off & 0x7ffff) << 5);
   else if ((insn & 0x7E000000u) == 0x36000000u)
      *at = (insn & ~(0x3fffu << 5)) | (((u32)off & 0x3fff) << 5);
}

static void MovImm(Emit *e, int sf, int rd, u64 v)
{
   int hw, n = sf ? 4 : 2, first = 1;
   if (!sf)
      v &= 0xffffffffu;
   if (!sf && (v >> 16) == 0xffff) {
      emit(e, MOVN(0, rd, (u32)(~v) & 0xffff, 0));
      return;
   }
   for (hw = 0; hw < n; hw++) {
      u32 part = (u32)(v >> (16 * hw)) & 0xffff;
      if (!part && !(first && hw == n - 1))
         continue;
      emit(e, first ? MOVZ(sf, rd, part, hw) : MOVK(sf, rd, part, hw));
      first = 0;
   }
   if (first)
      emit(e, MOVZ(sf, rd, 0, 0));
}

static void ToEntry(Emit *e, u32 insn, int pc)
{
   if (e->nentry_fix >= MAX_FIXUPS) { e->full = 1; return; }
   e->entry_fix[e->nentry_fix].at = e->p;
   e->entry_fix[e->nentry_fix].pc = pc & 0xff;
   e->nentry_fix++;
   emit(e, insn);
}

static void ToExit(Emit *e, u32 insn, Exit x)
{
   if (e->nexit_fix >= MAX_FIXUPS) { e->full = 1; return; }
   e->exit_fix[e->nexit_fix].at = e->p;
   e->exit_fix[e->nexit_fix].exit = x;
   e->nexit_fix++;
   emit(e, insn);
}

static Exit ExitAt(int pc) { Exit x = { pc & 0xff, 0, 0, 0 }; return x; }

static void StoreState(Emit *e)
{
   emit(e, STRX(R_AC, R_DSP, OFF(AC)));
   emit(e, STRX(R_P, R_DSP, OFF(P)));
   emit(e, STRX(R_ALU, R_DSP, OFF(ALU)));
   emit(e, STRW(R_RX, R_DSP, OFF(RX)));
   emit(e, STRW(R_RY, R_DSP, OFF(RY)));
   emit(e, STRW(R_FL, R_DSP, OFF(ProgControlPort)));
}

static void LoadState(Emit *e)
{
   emit(e, LDRX(R_AC, R_DSP, OFF(AC)));
   emit(e, LDRX(R_P, R_DSP, OFF(P)));
   emit(e, LDRX(R_ALU, R_DSP, OFF(ALU)));
   emit(e, LDRW(R_RX, R_DSP, OFF(RX)));
   emit(e, LDRW(R_RY, R_DSP, OFF(RY)));
   emit(e, LDRW(R_FL, R_DSP, OFF(ProgControlPort)));
}

/* The budget: one step per instruction, and the exit when it is spent */
static void Step(Emit *e, Exit after)
{
   emit(e, SUBSI(0, R_TIME, R_TIME, 1));
   ToExit(e, BCOND(EQ), after);
}

/* rt = MD[n][CT[n]] (x9 and x10 are scratch) */
static void ReadMD(Emit *e, int rt, int n)
{
   emit(e, LDRB(9, R_DSP, OFF(CT) + n));
   emit(e, ADDUXTW(10, R_DSP, 9, 2));
   emit(e, LDRW(rt, 10, OFF(MD) + n * 256));
}

/* MD[n][CT[n]] = rs, CT[n] = (CT[n] + 1) & 0x3f */
static void WriteMD(Emit *e, int rs, int n)
{
   emit(e, LDRB(9, R_DSP, OFF(CT) + n));
   emit(e, ADDUXTW(10, R_DSP, 9, 2));
   emit(e, STRW(rs, 10, OFF(MD) + n * 256));
   emit(e, ADDI(0, 9, 9, 1));
   emit(e, UBFX(0, 9, 9, 0, 6));
   emit(e, STRB(9, R_DSP, OFF(CT) + n));
}

static void StepCounters(Emit *e, int mask)
{
   int n;
   for (n = 0; n < 4; n++)
      if (mask & (1 << n)) {
         emit(e, LDRB(9, R_DSP, OFF(CT) + n));
         emit(e, ADDI(0, 9, 9, 1));
         emit(e, UBFX(0, 9, 9, 0, 6));
         emit(e, STRB(9, R_DSP, OFF(CT) + n));
      }
}

/* A counter written whole may leave 0-63: bank 3 past 63 reads the registers stored after MD, so
   the interpreter takes over */
static void CheckCounters(Emit *e, Exit after)
{
   u32 bits;
   emit(e, ADDI(1, 9, R_DSP, OFF(CT)));
   emit(e, LDRW(9, 9, 0));
   if (LogImm32(0xC0C0C0C0u, &bits))
      emit(e, 0x72000000u | bits | (9 << 5) | RZ);
   else
      e->full = 1;
   ToExit(e, BCOND(NE), after);
}

/* The flags C, Z, S from w-registers c, z, s (0 or 1) into w26 */
static void SetFlags(Emit *e, int c, int z, int s)
{
   emit(e, LOG(ORR_, 0, 17, c, z, 1));
   emit(e, LOG(ORR_, 0, 17, 17, s, 2));
   emit(e, BFI(0, R_FL, 17, F_C, 3));
}

static void EmitALU(Emit *e, u32 inst)
{
   int op = (inst >> 26) & 0xF;
   int c = 16;
   switch (op) {
      case 0x0: /* NOP: ALU = AC's low word, sign-extended */
         emit(e, SXTW(R_ALU, R_AC));
         return;
      case 0x6: /* AD2 */
         emit(e, ADDR(1, R_ALU, R_AC, R_P));
         emit(e, CMPI(1, R_ALU, 0));
         emit(e, CSET(0, 15, EQ));
         emit(e, UBFX(1, 14, R_ALU, 47, 1));
         emit(e, UBFX(1, 10, R_AC, 0, 48));
         emit(e, UBFX(1, 16, R_P, 0, 48));
         emit(e, ADDR(1, 10, 10, 16));
         emit(e, UBFX(1, 16, 10, 48, 1));
         SetFlags(e, 16, 15, 14);
         return;
      case 0x1: emit(e, LOG(AND_, 0, 10, R_AC, R_P, 0)); c = RZ; break;
      case 0x2: emit(e, LOG(ORR_, 0, 10, R_AC, R_P, 0)); c = RZ; break;
      case 0x3: emit(e, LOG(EOR_, 0, 10, R_AC, R_P, 0)); c = RZ; break;
      case 0x4: emit(e, ADDSR(0, 10, R_AC, R_P)); emit(e, CSET(0, 16, CS)); break;
      case 0x5: emit(e, SUBSR(0, 10, R_AC, R_P)); emit(e, CSET(0, 16, CC)); break;
      case 0x8: emit(e, ASRI(0, 10, R_AC, 1)); emit(e, UBFX(0, 16, R_AC, 0, 1)); break;
      case 0x9: emit(e, RORI(0, 10, R_AC, 1)); emit(e, UBFX(0, 16, R_AC, 0, 1)); break;
      case 0xA: emit(e, LSLI(0, 10, R_AC, 1)); emit(e, LSRI(0, 16, R_AC, 31)); break;
      case 0xB: emit(e, RORI(0, 10, R_AC, 31)); emit(e, LSRI(0, 16, R_AC, 31)); break;
      case 0xF: emit(e, RORI(0, 10, R_AC, 24)); emit(e, UBFX(0, 16, R_AC, 24, 1)); break;
      default: /* 7, C, D, E: no ALU operation, the ALU and the flags stay */
         return;
   }
   /* Bits 32-47 from AC's sign (the interpreter's AC.part.L & 0xffff00000000) */
   emit(e, SBFX(1, 15, R_AC, 31, 1));
   emit(e, UBFIZ(1, 15, 15, 32, 16));
   if (op == 0x1)
      emit(e, SXTW(R_ALU, 10));
   else
      emit(e, MOVR(0, R_ALU, 10));
   emit(e, LOG(ORR_, 1, R_ALU, R_ALU, 15, 0));
   emit(e, CMPI(0, 10, 0));
   emit(e, CSET(0, 15, EQ));
   emit(e, LSRI(0, 14, 10, 31));
   SetFlags(e, c, 15, 14);
}

/* writed1busdest(num, w14); returns 1 when a counter was written whole */
static int WriteD1(Emit *e, int num, int rs)
{
   switch (num) {
      case 0x0: case 0x1: case 0x2: case 0x3: WriteMD(e, rs, num); return 0;
      case 0x4: emit(e, MOVR(0, R_RX, rs)); return 0;
      case 0x5: emit(e, SXTW(R_P, rs)); return 0;
      case 0x6: emit(e, STRW(rs, R_DSP, OFF(RA0))); return 0;
      case 0x7: emit(e, STRW(rs, R_DSP, OFF(WA0))); return 0;
      case 0xA: emit(e, STRH(rs, R_DSP, OFF(LOP))); return 0;
      case 0xB: emit(e, STRB(rs, R_DSP, OFF(TOP))); return 0;
      case 0xC: case 0xD: case 0xE: case 0xF:
         emit(e, STRB(rs, R_DSP, OFF(CT) + (num - 0xC)));
         return 1;
      default: return 0;
   }
}

/* An operation command: ALU, then the X, Y and D1 bus moves. Returns 1 when a counter was
   written whole, for CheckCounters once the step is counted. */
static int EmitOperation(Emit *e, u32 inst)
{
   const int xop = (inst >> 23) & 3, xbit = (inst >> 25) & 1, xs = (inst >> 20) & 7;
   const int yop = (inst >> 17) & 3, ybit = (inst >> 19) & 1, ys = (inst >> 14) & 7;
   const int d1 = (inst >> 12) & 3, dd = (inst >> 8) & 0xF, d1s = inst & 0xF;
   int inc = 0, ctw = 0;

   EmitALU(e, inst);

   /* MOV MUL,P: RX * RY from before this instruction's moves */
   if (xop == 2)
      emit(e, SMULL(13, R_RX, R_RY));
   if (xbit || xop == 3) {
      ReadMD(e, 11, xs & 3);
      if (xs & 4) inc |= 1 << (xs & 3);
   }
   if (ybit || yop == 3) {
      ReadMD(e, 12, ys & 3);
      if (ys & 4) inc |= 1 << (ys & 3);
   }
   if (xbit)
      emit(e, MOVR(0, R_RX, 11));
   if (xop == 2)
      emit(e, MOVR(1, R_P, 13));
   else if (xop == 3)
      emit(e, SXTW(R_P, 11));
   if (ybit)
      emit(e, MOVR(0, R_RY, 12));
   if (yop == 1)
      emit(e, MOVZ(1, R_AC, 0, 0));
   else if (yop == 2)
      emit(e, MOVR(1, R_AC, R_ALU));
   else if (yop == 3)
      emit(e, SXTW(R_AC, 12));
   StepCounters(e, inc);

   if (d1 == 1) {
      const u32 imm = (u32)(s32)(s8)(inst & 0xFF);
      MovImm(e, 0, 14, imm);
      if (WriteD1(e, dd, 14) && (imm & 0xff) > 63)
         ctw = 1;
   } else if (d1 == 3) {
      int inc2 = 0;
      if (d1s <= 7) {
         ReadMD(e, 14, d1s & 3);
         if (d1s & 4) inc2 = 1 << (d1s & 3);
      } else if (d1s == 0x9)
         emit(e, MOVR(0, 14, R_ALU));
      else if (d1s == 0xA)
         emit(e, UBFX(1, 14, R_ALU, 16, 32));
      else
         emit(e, MOVZ(0, 14, 0, 0));
      ctw = WriteD1(e, dd, 14);
      StepCounters(e, inc2);
   }
   return ctw;
}

/* MVI's condition: a branch to `skip` when it fails. 0 when the condition is never met. */
static u32 *CondSkip(Emit *e, int cond)
{
   u32 *at = e->p;
   switch (cond) {
      case 0x01: emit(e, TBNZ(R_FL, F_Z)); break;
      case 0x02: emit(e, TBNZ(R_FL, F_S)); break;
      case 0x04: emit(e, TBNZ(R_FL, F_C)); break;
      case 0x08: emit(e, TBNZ(R_FL, F_T0)); break;
      case 0x21: emit(e, TBZ(R_FL, F_Z)); break;
      case 0x22: emit(e, TBZ(R_FL, F_S)); break;
      case 0x24: emit(e, TBZ(R_FL, F_C)); break;
      case 0x28: emit(e, TBZ(R_FL, F_T0)); break;
      case 0x03: /* !Z || !S: skipped when both are set */
         emit(e, UBFX(0, 9, R_FL, F_Z, 2));
         emit(e, CMPI(0, 9, 3));
         at = e->p;
         emit(e, BCOND(EQ));
         break;
      case 0x23: /* Z || S: skipped when neither is */
         emit(e, UBFX(0, 9, R_FL, F_Z, 2));
         at = e->p;
         emit(e, CBZW(9));
         break;
      default:
         return NULL;
   }
   return at;
}

static int CondKnown(int cond)
{
   switch (cond) {
      case 0x01: case 0x02: case 0x03: case 0x04: case 0x08:
      case 0x21: case 0x22: case 0x23: case 0x24: case 0x28: return 1;
      default: return 0;
   }
}

static s32 MviValue(u32 inst)
{
   if ((inst >> 25) & 1)
      return (s32)((inst & 0x7FFFF) | ((inst & 0x40000) ? 0xFFF80000u : 0));
   return (s32)((inst & 0x1FFFFFF) | ((inst & 0x1000000) ? 0xFE000000u : 0));
}

/* MVI to anything but PC (writeloadimdest) */
static void EmitMvi(Emit *e, u32 inst, int pc)
{
   const int dest = (inst >> 26) & 0xF;
   const int conditional = (inst >> 25) & 1;
   const int cond = (inst >> 19) & 0x3F;
   const u32 val = (u32)MviValue(inst);
   u32 *skip = NULL;

   if (conditional) {
      if (!CondKnown(cond))
         return;
      skip = CondSkip(e, cond);
   }
   switch (dest) {
      case 0x0: case 0x1: case 0x2: case 0x3:
         MovImm(e, 0, 14, val);
         WriteMD(e, 14, dest);
         break;
      case 0x4: MovImm(e, 0, R_RX, val); break;
      case 0x5: MovImm(e, 0, R_P, val); break;   /* (s64)(u32): zero-extended */
      case 0x6: MovImm(e, 0, 14, val & 0x1FFFFFF); emit(e, STRW(14, R_DSP, OFF(RA0))); break;
      case 0x7: MovImm(e, 0, 14, val & 0x1FFFFFF); emit(e, STRW(14, R_DSP, OFF(WA0))); break;
      case 0xA: MovImm(e, 0, 14, val & 0xffff); emit(e, STRH(14, R_DSP, OFF(LOP))); break;
      case 0xC: /* PC with the value 0xFFFFFFFF: jmpaddr reads as no jump; TOP and delayed change */
         MovImm(e, 0, 14, (pc + 1) & 0xff);
         emit(e, STRB(14, R_DSP, OFF(TOP)));
         emit(e, STRW(RZ, R_DSP, OFF(delayed)));
         break;
      default: break;
   }
   if (skip)
      Patch(skip, e->p);
}

enum { J_NONE, J_JMP, J_MVI, J_LPS, J_BTM, J_END, J_DMA };

/* What an instruction does to the flow: a jump (with its condition, 0 always), END, a DMA */
static int Classify(u32 inst, int *cond)
{
   *cond = 0;
   switch (inst >> 30) {
      case 2:
         if (((inst >> 26) & 0xF) == 0xC) {
            if ((inst >> 25) & 1) {
               *cond = (inst >> 19) & 0x3F;
               if (!CondKnown(*cond))
                  return J_NONE;
            }
            if (MviValue(inst) == -1)
               return J_NONE;
            return J_MVI;
         }
         return J_NONE;
      case 3:
         switch ((inst >> 28) & 0xF) {
            case 0xC: return J_DMA;
            case 0xD: {
               int c = (inst >> 19) & 0x7F;
               if (c == 0)
                  return J_JMP;
               if ((c & 0x40) && CondKnown(c & 0x3F)) {
                  *cond = c & 0x3F;
                  return J_JMP;
               }
               return J_NONE;
            }
            case 0xE: return (inst & 0x8000000) ? J_LPS : J_BTM;
            case 0xF: return J_END;
         }
   }
   return J_NONE;
}

/* An instruction the compiled code runs in a delay slot: anything but a jump, MVI to PC, END
   and DMA (they go to the interpreter, from the jump before them) */
static int DelaySafe(u32 inst)
{
   int cond;
   int k = Classify(inst, &cond);
   if (k != J_NONE)
      return 0;
   if ((inst >> 30) == 2 && ((inst >> 26) & 0xF) == 0xC)
      return 0;
   return 1;
}

/* An instruction with no effect on the flow, its step, and the exit to `after` when the budget
   is spent or a counter left 0-63 */
static void EmitPlain(Emit *e, u32 inst, int pc, Exit after)
{
   int ctw = 0;
   switch (inst >> 30) {
      case 0: ctw = EmitOperation(e, inst); break;
      case 2: EmitMvi(e, inst, pc); break;
      default: break;   /* invalid opcodes, unknown JMP conditions */
   }
   Step(e, after);
   if (ctw)
      CheckCounters(e, after);
}

static int DmaIndex(u32 inst)
{
   if (((inst >> 10) & 0x1F) == 0x00) return 0;
   if (((inst >> 10) & 0x1F) == 0x04) return 1;
   if (((inst >> 11) & 0x0F) == 0x04) return 2;
   if (((inst >> 10) & 0x1F) == 0x0C) return 3;
   if (((inst >> 11) & 0x0F) == 0x08) return 4;
   if (((inst >> 10) & 0x1F) == 0x14) return 5;
   if (((inst >> 11) & 0x0F) == 0x0C) return 6;
   if (((inst >> 10) & 0x1F) == 0x1C) return 7;
   return -1;
}

static ScuDspJitHooks hooks;

/* A call into C with the state stored (PC at the instruction) and reloaded after; a DMA command
   takes the registers and the instruction */
static void CallC(Emit *e, void *fn, int pc, int dma, u32 inst)
{
   StoreState(e);
   MovImm(e, 0, 9, pc & 0xff);
   emit(e, STRB(9, R_DSP, OFF(PC)));
   if (dma) {
      emit(e, MOVR(1, 0, R_DSP));
      MovImm(e, 0, 1, inst);
   }
   MovImm(e, 1, 9, (u64)(uintptr_t)fn);
   emit(e, BLR(9));
   LoadState(e);
}

static int IsIdle(const u32 *ram, int k)
{
   return ram[k] == 0 && ram[(k + 1) & 0xff] == (0xD0000000u | (u32)k) && ram[(k + 2) & 0xff] == 0;
}

static void EmitInstruction(Emit *e, const u32 *ram, int k)
{
   const u32 inst = ram[k];
   const int next = (k + 1) & 0xff;
   int cond, kind;

   e->entry[k] = e->p;

   /* SGL's idle loop: ALU = AC as its NOP does, PC stays, the slice ends */
   if (IsIdle(ram, k)) {
      emit(e, SXTW(R_ALU, R_AC));
      emit(e, MOVZ(0, R_TIME, 0, 0));
      ToExit(e, B_, ExitAt(k));
      return;
   }

   kind = Classify(inst, &cond);
   switch (kind) {
      case J_NONE:
         EmitPlain(e, inst, k, ExitAt(next));
         return;

      case J_END:
         if (e->check) {
            ToExit(e, B_, ExitAt(k));
            return;
         }
         emit(e, BFI(0, R_FL, RZ, F_EX, 1));
         if (inst & 0x8000000) {
            MovImm(e, 0, 9, 1);
            emit(e, BFI(0, R_FL, 9, F_E, 1));
            CallC(e, (void *)hooks.send_end, k, 0, 0);
         }
         MovImm(e, 0, 9, next);
         emit(e, BFI(0, R_FL, 9, F_P, 8));
         emit(e, MOVZ(0, R_TIME, 0, 0));
         ToExit(e, B_, ExitAt(next));
         return;

      case J_DMA: {
         int i = DmaIndex(inst);
         if (e->check) {
            ToExit(e, B_, ExitAt(k));
            return;
         }
         if (i >= 0) {
            CallC(e, (void *)hooks.dma[i], k, 1, inst);
            Step(e, ExitAt(next));
            /* DMA left running, a program loaded, a counter out of range: the interpreter */
            MovImm(e, 1, 9, (u64)(uintptr_t)hooks.dma0_status);
            emit(e, LDRW(9, 9, 0));
            emit(e, CMPI(0, 9, hooks.dma_active));
            ToExit(e, BCOND(EQ), ExitAt(next));
            MovImm(e, 1, 9, (u64)(uintptr_t)&scu_dsp_prog_gen);
            emit(e, LDRW(9, 9, 0));
            MovImm(e, 0, 10, e->gen);
            emit(e, CMPR(0, 9, 10));
            ToExit(e, BCOND(NE), ExitAt(next));
            CheckCounters(e, ExitAt(next));
         } else
            Step(e, ExitAt(next));
         return;
      }

      default: {
         /* A jump: its condition and effects now, the delay slot, then the target */
         const u32 slot = ram[next];
         u32 *nottaken = NULL;
         Exit pending = { next, 1, 0, 0 }, done;
         int target = -1;

         if (!DelaySafe(slot)) {
            ToExit(e, B_, ExitAt(k));
            return;
         }
         switch (kind) {
            case J_JMP:
               if (cond)
                  nottaken = CondSkip(e, cond);
               target = inst & 0xFF;
               pending.jmpaddr = (s32)(inst & 0xFF);
               break;
            case J_MVI:
               if (cond)
                  nottaken = CondSkip(e, cond);
               MovImm(e, 0, 9, next);
               emit(e, STRB(9, R_DSP, OFF(TOP)));
               target = (u8)MviValue(inst);
               pending.jmpaddr = MviValue(inst);
               break;
            case J_LPS:
            case J_BTM:
               emit(e, LDRH(9, R_DSP, OFF(LOP)));
               nottaken = e->p;
               emit(e, CBZW(9));
               emit(e, SUBI(0, 9, 9, 1));
               emit(e, STRH(9, R_DSP, OFF(LOP)));
               if (kind == J_LPS) {
                  target = k;
                  pending.jmpaddr = k;
               } else {
                  emit(e, LDRB(R_TGT, R_DSP, OFF(TOP)));
                  pending.jmp_reg = 1;
               }
               break;
         }
         /* The interpreter's delayed: 0 at the jump, 1 once its step ends */
         MovImm(e, 0, 9, 1);
         emit(e, STRW(9, R_DSP, OFF(delayed)));
         Step(e, pending);
         done = ExitAt(target);
         if (target < 0)
            done.pc = -1;
         EmitPlain(e, slot, next, done);
         if (target >= 0)
            ToEntry(e, B_, target);
         else {
            emit(e, LDRXIDX(9, R_TAB, R_TGT));
            emit(e, BR(9));
         }
         if (nottaken)
            Patch(nottaken, e->p);
         Step(e, ExitAt(next));
         return;
      }
   }
}

/* --- Programs ---------------------------------------------------------------------------- */

typedef u32 (*RunFn)(scudspregs_struct *, u32, u64);

typedef struct
{
   u32 ram[256];
   u64 entry[256];
   RunFn run;
   u32 *code;
   u32 lastuse;
   int state;          /* 0 empty, 1 compiled, -1 too big */
} Prog;

static Prog progs[SLOTS];
static u32 *code_buffer;
static Prog *current;
static u32 seen_gen;
static u32 use_clock;
static int enabled = -1, check_mode, log_mode;
static int check_reported;
static Emit emitter;

static int Compile(Prog *pr, const u32 *ram)
{
   Emit *e = &emitter;
   int k, i;

   memset(e, 0, offsetof(Emit, entry));
   e->start = e->p = pr->code;
   e->end = pr->code + SLOT_WORDS;
   e->check = check_mode;
   e->gen = scu_dsp_prog_gen;

   /* Prologue: x0 the registers, w1 the budget, x2 the entry point */
   emit(e, STPPRE(29, 30, 31, -96));
   emit(e, ADDI(1, 29, 31, 0));
   emit(e, STP(19, 20, 31, 16));
   emit(e, STP(21, 22, 31, 32));
   emit(e, STP(23, 24, 31, 48));
   emit(e, STP(25, 26, 31, 64));
   emit(e, STP(27, 28, 31, 80));
   emit(e, MOVR(1, R_DSP, 0));
   emit(e, MOVR(0, R_TIME, 1));
   LoadState(e);
   MovImm(e, 1, R_TAB, (u64)(uintptr_t)pr->entry);
   emit(e, BR(2));

   /* The exit: registers back, the steps left in w0 */
   e->common_exit = e->p;
   StoreState(e);
   emit(e, MOVR(0, 0, R_TIME));
   emit(e, LDP(19, 20, 31, 16));
   emit(e, LDP(21, 22, 31, 32));
   emit(e, LDP(23, 24, 31, 48));
   emit(e, LDP(25, 26, 31, 64));
   emit(e, LDP(27, 28, 31, 80));
   emit(e, LDPPOST(29, 30, 31, 96));
   emit(e, RET);

   for (k = 0; k < 256; k++) {
      EmitInstruction(e, ram, k);
      if (k == 255)
         ToEntry(e, B_, 0);
   }

   /* Exit stubs, one per distinct exit */
   for (i = 0; i < e->nexit_fix && !e->full; i++) {
      Exit x = e->exit_fix[i].exit;
      int j;
      u32 *stub = NULL;
      for (j = 0; j < i; j++) {
         Exit y = e->exit_fix[j].exit;
         if (y.pc == x.pc && y.pending == x.pending && y.jmpaddr == x.jmpaddr && y.jmp_reg == x.jmp_reg) {
            stub = (u32 *)(uintptr_t)e->exit_fix[j].at;   /* replaced below by its stub */
            break;
         }
      }
      if (stub) {
         /* the earlier branch already points at its stub: read the stub's address back from it */
         u32 insn = *stub;
         s32 off;
         if ((insn & 0xFC000000u) == 0x14000000u)
            off = ((s32)(insn << 6)) >> 6;
         else if ((insn & 0x7E000000u) == 0x36000000u)
            off = ((s32)(insn << 13)) >> 18;
         else
            off = ((s32)(insn << 8)) >> 13;
         Patch(e->exit_fix[i].at, stub + off);
         continue;
      }
      stub = e->p;
      if (x.pc >= 0) {
         MovImm(e, 0, 9, x.pc);
         emit(e, STRB(9, R_DSP, OFF(PC)));
      } else
         emit(e, STRB(R_TGT, R_DSP, OFF(PC)));
      if (x.pending) {
         if (x.jmp_reg)
            emit(e, STRW(R_TGT, R_DSP, OFF(jmpaddr)));
         else {
            MovImm(e, 0, 9, (u32)x.jmpaddr);
            emit(e, STRW(9, R_DSP, OFF(jmpaddr)));
         }
      }
      {
         u32 *b = e->p;
         emit(e, B_);
         if (!e->full)
            Patch(b, e->common_exit);
      }
      if (!e->full)
         Patch(e->exit_fix[i].at, stub);
   }
   if (e->full)
      return 0;
   for (i = 0; i < e->nentry_fix; i++)
      Patch(e->entry_fix[i].at, e->entry[e->entry_fix[i].pc]);
   for (k = 0; k < 256; k++)
      pr->entry[k] = (u64)(uintptr_t)e->entry[k];
   pr->run = (RunFn)(uintptr_t)pr->code;
   __builtin___clear_cache((char *)pr->code, (char *)e->p);
   return 1;
}

static u32 Hash(const u32 *ram)
{
   u32 h = 2166136261u;
   int i;
   for (i = 0; i < 256; i++)
      h = (h ^ ram[i]) * 16777619u;
   return h;
}

static Prog *Lookup(const u32 *ram)
{
   Prog *lru = &progs[0];
   int i;
   for (i = 0; i < SLOTS; i++) {
      Prog *pr = &progs[i];
      if (pr->state != 0 && !memcmp(pr->ram, ram, sizeof(pr->ram)))
         return pr->state > 0 ? pr : NULL;
      if (pr->state == 0 || (lru->state != 0 && pr->lastuse < lru->lastuse))
         lru = pr;
   }
   memcpy(lru->ram, ram, sizeof(lru->ram));
   lru->lastuse = use_clock;
   lru->state = Compile(lru, ram) ? 1 : -1;
   if (lru->state < 0)
      fprintf(stderr, "scu dsp: program too large to compile, left to the interpreter\n");
   else if (log_mode)
      fprintf(stderr, "scu dsp: program %08x compiled in slot %d, %d words of code\n", Hash(ram),
              (int)(lru - progs), (int)(emitter.p - lru->code));
   return lru->state > 0 ? lru : NULL;
}

void ScuDspJitInit(const ScuDspJitHooks *h)
{
   const char *env = getenv("YAB_SCU_DSP_JIT");
   scudspregs_struct t;
   int i;

   hooks = *h;
   enabled = !(env && env[0] == '0');
   check_mode = getenv("YAB_DSPJIT_CHECK") && getenv("YAB_DSPJIT_CHECK")[0] == '1';
   log_mode = getenv("YAB_DSPJIT_LOG") && getenv("YAB_DSPJIT_LOG")[0] == '1';

   /* The flag bits as the compiled code uses them */
   memset(&t, 0, sizeof(t));
   t.ProgControlPort.part.C = 1; t.ProgControlPort.part.EX = 1; t.ProgControlPort.part.E = 1;
   t.ProgControlPort.part.Z = 1; t.ProgControlPort.part.S = 1; t.ProgControlPort.part.T0 = 1;
   t.ProgControlPort.part.P = 0xff;
   if (t.ProgControlPort.all != ((1u << F_C) | (1u << F_EX) | (1u << F_E) | (1u << F_Z) |
                                 (1u << F_S) | (1u << F_T0) | 0xffu))
      enabled = 0;

   /* The scaled loads and stores need the fields aligned to their size */
   if (OFF(AC) % 8 || OFF(P) % 8 || OFF(ALU) % 8 || OFF(RX) % 4 || OFF(RY) % 4 || OFF(RA0) % 4 ||
       OFF(WA0) % 4 || OFF(jmpaddr) % 4 || OFF(delayed) % 4 || OFF(ProgControlPort) % 4 ||
       OFF(LOP) % 2 || OFF(MD) % 4 || OFF(ALU) > 4095 * 8)
      enabled = 0;

   if (enabled && !code_buffer) {
      void *m = mmap(NULL, SLOTS * SLOT_WORDS * 4, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
      if (m == MAP_FAILED)
         enabled = 0;
      else
         code_buffer = (u32 *)m;
   }
   for (i = 0; i < SLOTS; i++) {
      memset(&progs[i], 0, sizeof(progs[i]));
      progs[i].code = code_buffer ? code_buffer + i * SLOT_WORDS : NULL;
   }
   current = NULL;
   seen_gen = 0;
}

void ScuDspJitDeInit(void)
{
   int i;
   for (i = 0; i < SLOTS; i++)
      progs[i].state = 0;
   current = NULL;
   seen_gen = 0;
}

int ScuDspJitEnabled(void)
{
   return enabled > 0;
}

void ScuDspJitSetCheck(int on)
{
   check_mode = on;
   ScuDspJitDeInit();
}

u32 scu_dsp_check_failures;
scudspregs_struct scu_dsp_check_before;

/* The fields that differ, as "name compiled/interpreted" */
static void DescribeDiff(const scudspregs_struct *j, const scudspregs_struct *r, char *out, int size)
{
   int n = 0, i, k;
#define D(name, a, b) if ((a) != (b) && n < size - 64) n += snprintf(out + n, size - n, " %s %llx/%llx", name, (unsigned long long)(a), (unsigned long long)(b))
   D("PCP", j->ProgControlPort.all, r->ProgControlPort.all);
   D("PC", j->PC, r->PC);
   D("TOP", j->TOP, r->TOP);
   D("LOP", j->LOP, r->LOP);
   D("jmpaddr", (u32)j->jmpaddr, (u32)r->jmpaddr);
   D("delayed", (u32)j->delayed, (u32)r->delayed);
   for (k = 0; k < 4; k++) {
      char name[8];
      snprintf(name, sizeof(name), "CT%d", k);
      D(name, j->CT[k], r->CT[k]);
   }
   D("RX", (u32)j->RX, (u32)r->RX);
   D("RY", (u32)j->RY, (u32)r->RY);
   D("RA0", j->RA0, r->RA0);
   D("WA0", j->WA0, r->WA0);
   D("AC", (u64)j->AC.all, (u64)r->AC.all);
   D("P", (u64)j->P.all, (u64)r->P.all);
   D("ALU", (u64)j->ALU.all, (u64)r->ALU.all);
   D("MUL", (u64)j->MUL.all, (u64)r->MUL.all);
   for (k = 0; k < 4; k++)
      for (i = 0; i < 64; i++)
         if (j->MD[k][i] != r->MD[k][i]) {
            char name[16];
            snprintf(name, sizeof(name), "MD%d[%d]", k, i);
            D(name, j->MD[k][i], r->MD[k][i]);
         }
#undef D
   if (!n)
      snprintf(out, size, " (padding or program RAM)");
}

static void CheckReport(const scudspregs_struct *jit, const scudspregs_struct *ref,
                        const scudspregs_struct *before, u32 timing, u32 left)
{
   if (!scu_dsp_check_failures++)
      scu_dsp_check_before = *before;
   if (check_reported++ < 20) {
      char diff[1024];
      DescribeDiff(jit, ref, diff, sizeof(diff));
      fprintf(stderr, "scu dsp check: from PC %02X (instruction %08X), %u steps, compiled code "
              "left %u:%s\n", before->PC, before->ProgramRam[before->PC], timing, left, diff);
   }
}

u32 ScuDspJitRun(scudspregs_struct *dsp, u32 timing)
{
   u32 left;

   if (enabled <= 0)
      return timing;
   if (seen_gen != scu_dsp_prog_gen) {
      seen_gen = scu_dsp_prog_gen;
      current = Lookup(dsp->ProgramRam);
   }
   if (!current)
      return timing;
   if ((dsp->CT[0] | dsp->CT[1] | dsp->CT[2] | dsp->CT[3]) & 0xC0)
      return timing;
   current->lastuse = ++use_clock;

   if (check_mode && hooks.interpret) {
      scudspregs_struct before = *dsp, jit;
      left = current->run(dsp, timing, current->entry[dsp->PC]);
      jit = *dsp;
      *dsp = before;
      hooks.interpret(dsp, left ? timing - left : timing);
      if (memcmp(&jit, dsp, sizeof(jit)))
         CheckReport(&jit, dsp, &before, timing, left);
      return left;
   }
   return current->run(dsp, timing, current->entry[dsp->PC]);
}

#else

void ScuDspJitInit(const ScuDspJitHooks *hooks) { (void)hooks; }
void ScuDspJitSetCheck(int on) { (void)on; }
void ScuDspJitDeInit(void) {}
int ScuDspJitEnabled(void) { return 0; }
u32 ScuDspJitRun(scudspregs_struct *dsp, u32 timing) { (void)dsp; return timing; }

#endif
