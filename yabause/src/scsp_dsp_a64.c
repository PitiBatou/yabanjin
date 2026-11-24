/* Changed for Yabanjin in 2026; the git history records each change and its date. */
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

/* The SCSP DSP recompiler (scsp_dsp_a64.h). Each step is dsp_fast_exec's, expression for
   expression, in the same order. What dsp_fast_exec keeps in locals lives in x19-x28 for the
   whole sample, and TEMP's address in x17; B, X, Y and MUL_OUT are only stored by the last step,
   as every step sets them. The memory hand-over (the access a step started, done in the next) is
   known from the step before, except in the first step, which reads the flags the last sample
   left.
   The sign extensions take one SBFX each, on the registers' widths, which every write keeps and a
   state load restores (scsp.c): COEF and FRC 13 bits, TEMP and MEMS 24, INPUTS a 24-bit value
   sign-extended or not (MEMS, MIXS, EXTS). Y's 13 bits are a 13-bit field of COEF, FRC or YREG;
   X's 24 a 24-bit TEMP or INPUTS; B's bits above the 26-bit accumulator don't reach it (the last
   step, whose B is stored, extends it as dsp_fast_exec). */

#include "scsp_dsp_a64.h"

int scsp_dsp_jit_on = 1;

#ifdef SCSP_DSP_A64

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define OFF(f) ((u32)offsetof(struct ScspDsp, f))

/* x19-x28 are callee-saved; w0-w17 are the steps' temporaries */
enum { R_DSP = 19, R_RAM = 20, R_IN = 21, R_ACC = 22, R_YREG = 23, R_FRC = 24, R_ADRS = 25,
       R_MRD = 26, R_IO = 27, R_MDEC = 28, RZ = 31 };
/* The stack slots of the ring buffer's mask and base */
#define SP_RBLMASK 96
#define SP_RBASE 100
#define FRAME 112

#include "a64_emit.h"

enum { HI = 8, LS = 9, LT = 11, GT = 12 };

static INLINE u32 CSEL(int rd, int rn, int rm, int cond) { return 0x1A800000u | (rm << 16) | (cond << 12) | (rn << 5) | rd; }
static INLINE u32 LSLV(int rd, int rn, int rm) { return 0x1AC02000u | (rm << 16) | (rn << 5) | rd; }
static INLINE u32 ASRV(int rd, int rn, int rm) { return 0x1AC02800u | (rm << 16) | (rn << 5) | rd; }
static INLINE u32 NEG(int rd, int rm) { return 0x4B000000u | (rm << 16) | (A64_ZR << 5) | rd; }
static INLINE u32 MVN(int rd, int rm) { return 0x2A200000u | (rm << 16) | (A64_ZR << 5) | rd; }
static INLINE u32 SXTH(int rd, int rn) { return SBFM(0, rd, rn, 0, 15); }
static INLINE u32 CLZW(int rd, int rn) { return 0x5AC01000u | (rn << 5) | rd; }
/* Register-offset halfword and word accesses: [xn, wm, uxtw #size] */
static INLINE u32 LDRHX(int rt, int rn, int rm) { return 0x78605800u | (rm << 16) | (rn << 5) | rt; }
static INLINE u32 STRHX(int rt, int rn, int rm) { return 0x78205800u | (rm << 16) | (rn << 5) | rt; }
static INLINE u32 LDRWX(int rt, int rn, int rm) { return 0xB8605800u | (rm << 16) | (rn << 5) | rt; }
static INLINE u32 STRWX(int rt, int rn, int rm) { return 0xB8205800u | (rm << 16) | (rn << 5) | rt; }
static INLINE u32 LDRSH(int rt, int rn, u32 off) { return 0x79C00000u | ((off / 2) << 10) | (rn << 5) | rt; }

#define CODE_WORDS (128 * 1024 / 4)

typedef struct
{
   u32 *start, *p, *end;
   int full;
} Emit;

static void emit(Emit *e, u32 insn)
{
   if (e->p < e->end)
      *e->p++ = insn;
   else
      e->full = 1;
}

static void PatchHere(Emit *e, u32 *at)
{
   s64 off = (s64)(e->p - at);
   u32 insn = *at;
   if (e->full)
      return;
   if ((insn & 0x7E000000u) == 0x34000000u)          /* CBZ, CBNZ */
      *at = (insn & ~(0x7ffffu << 5)) | (((u32)off & 0x7ffff) << 5);
   else if ((insn & 0x7E000000u) == 0x36000000u)     /* TBZ, TBNZ */
      *at = (insn & ~(0x3fffu << 5)) | (((u32)off & 0x3fff) << 5);
   else if ((insn & 0xFC000000u) == 0x14000000u)     /* B */
      *at = (insn & 0xFC000000u) | ((u32)off & 0x3ffffff);
}

static void MovImm(Emit *e, int rd, u32 v)
{
   if ((v >> 16) == 0xffff)
      emit(e, MOVN(0, rd, ~v & 0xffff, 0));
   else {
      emit(e, MOVZ(0, rd, v & 0xffff, 0));
      if (v >> 16)
         emit(e, MOVK(0, rd, v >> 16, 1));
   }
}

/* and/orr/eor/tst with a 32-bit logical immediate */
static void LogicI(Emit *e, u32 op, int rd, int rn, u32 imm)
{
   u32 bits;
   if (!LogImm32(imm, &bits)) {
      e->full = 1;
      return;
   }
   emit(e, op | bits | (rn << 5) | rd);
}
#define ANDI 0x12000000u
#define ORRI 0x32000000u
#define EORI 0x52000000u
#define ANDSI 0x72000000u
static void TSTI(Emit *e, int rn, u32 imm) { LogicI(e, ANDSI, A64_ZR, rn, imm); }

/* w26 = float_to_int(w10) & 0xffffff */
static void FloatToInt(Emit *e)
{
   emit(e, LSRI(0, 0, 10, 15));                 /* sign */
   emit(e, UBFX(0, 1, 10, 11, 4));              /* exponent */
   LogicI(e, EORI, 2, 0, 1);                    /* !sign */
   emit(e, CMPI(0, 1, 11));
   emit(e, CSEL(3, 0, 2, HI));                  /* bit 30: sign past exponent 11, else !sign */
   emit(e, MOVZ(0, 4, 11, 0));
   emit(e, CSEL(1, 4, 1, HI));
   emit(e, LSLI(0, 5, 0, 31));
   emit(e, LOG(ORR_, 0, 5, 5, 3, 30));
   LogicI(e, ANDI, 6, 10, 0x7ff);
   emit(e, LOG(ORR_, 0, 5, 5, 6, 19));
   emit(e, ADDI(0, 1, 1, 8));
   emit(e, ASRV(5, 5, 1));
   LogicI(e, ANDI, R_MRD, 5, 0xffffff);
}

/* w1 = int_to_float(w13): the 23-bit magnitude (~value when negative) normalised by its leading
   zeros, at most 11 shifts and an exponent of at most 12 (int_to_float's chain of tests), the sign
   flipping the mantissa and setting bit 15 */
static void IntToFloat(Emit *e)
{
   emit(e, SBFX(0, 2, 13, 0, 24));              /* the 24-bit value */
   emit(e, ASRI(0, 3, 2, 31));                  /* 0, or -1 when negative */
   emit(e, LOG(EOR_, 0, 4, 2, 3, 0));           /* the magnitude, 23 bits */
   emit(e, CLZW(5, 4));
   emit(e, SUBI(0, 5, 5, 9));                   /* leading zeros in 23 bits */
   emit(e, MOVZ(0, 6, 11, 0));
   emit(e, CMPI(0, 5, 11));
   emit(e, CSEL(6, 6, 5, HI));                  /* the shift */
   emit(e, MOVZ(0, 7, 12, 0));
   emit(e, CMPI(0, 5, 12));
   emit(e, CSEL(7, 7, 5, HI));                  /* the exponent */
   emit(e, LSLV(8, 4, 6));
   emit(e, UBFX(0, 8, 8, 11, 11));
   emit(e, LOG(ORR_, 0, 1, 8, 7, 11));
   emit(e, MOVZ(0, 5, 0x87ff, 0));
   emit(e, LOG(AND_, 0, 3, 3, 5, 0));
   emit(e, LOG(EOR_, 0, 1, 1, 3, 0));
}

/* The read started the step before: w26 from sound RAM at w27 (0 past 0x3ffff words) */
static void HandOverRead(Emit *e, int nofl)
{
   LogicI(e, ANDI, 9, R_IO, 0x3ffff);
   emit(e, LDRHX(10, R_RAM, 9));
   TSTI(e, R_IO, 0x40000);
   emit(e, CSEL(10, A64_ZR, 10, NE));
   if (nofl)
      emit(e, LSLI(0, R_MRD, 10, 8));
   else
      FloatToInt(e);
}

/* The write started the step before: write_data to sound RAM at w27, if within it */
static void HandOverWrite(Emit *e)
{
   u32 *skip;
   emit(e, LDRH(0, R_DSP, OFF(write_data)));
   skip = e->p;
   emit(e, TBNZ(R_IO, 18));
   LogicI(e, ANDI, 9, R_IO, 0x3ffff);
   emit(e, STRHX(0, R_RAM, 9));
   PatchHere(e, skip);
}

/* w13 = saturate_24(w): w when it fits in 24 bits, else 0x7fffff or -0x800000 by its sign */
static void Saturate(Emit *e, int w)
{
   emit(e, SBFX(0, 1, w, 0, 24));
   emit(e, CMPR(0, 1, w));
   emit(e, ASRI(0, 0, w, 31));
   LogicI(e, EORI, 0, 0, 0x7fffff);
   emit(e, CSEL(13, 1, 0, EQ));
}

/* need_read, need_nofl and need_write as the steps leave them: unknown before the first step's
   hand-over (it reads them from the state), known after it; dirty once a step sets them, which
   the end stores (otherwise the state keeps what the first step left) */
typedef struct
{
   int rd, nofl, wr;
   int rd_dirty, wr_dirty;
} Track;

static void EmitStep(Emit *e, const struct DspStep *st, Track *tr, int first, int last)
{
   const u32 f = st->flags;
   const int need_t = !(f & DSP_BSEL) || !(f & DSP_XSEL);

   /* INPUTS */
   switch (st->ira_kind) {
   case 0: emit(e, LDRW(R_IN, R_DSP, OFF(mems) + st->ira_idx * 4)); break;
   case 1:
      emit(e, LDRW(R_IN, R_DSP, OFF(mixs) + st->ira_idx * 4));
      emit(e, SBFX(0, R_IN, R_IN, 0, 20));   /* MIXS wraps at 20 bits */
      emit(e, LSLI(0, R_IN, R_IN, 4));
      break;
   case 2:
      /* the CD's 16-bit samples into the 24-bit inputs: EXTS << 8, as Mednafen */
      emit(e, LDRSH(R_IN, R_DSP, OFF(exts) + st->ira_idx * 2));
      emit(e, LSLI(0, R_IN, R_IN, 8));
      break;
   default: break;
   }
   if (f & DSP_IWT)
      emit(e, STRW(R_MRD, R_DSP, OFF(mems) + st->iwa * 4));

   /* w11 = TEMP[(TRA + MDEC_CT) & 0x7f] */
   if (need_t) {
      emit(e, ADDI(0, 9, R_MDEC, st->tra));
      LogicI(e, ANDI, 9, 9, 0x7f);
      emit(e, LDRWX(11, 17, 9));
   }

   /* w12 = B */
   if (f & DSP_ZERO)
      emit(e, MOVZ(0, 12, 0, 0));
   else {
      if (f & DSP_BSEL)
         emit(e, MOVR(0, 12, R_ACC));
      else if (last) {
         LogicI(e, ORRI, 0, 11, 0x3000000);
         TSTI(e, 11, 0x800000);
         emit(e, CSEL(12, 0, 11, NE));
      }
      else
         emit(e, SBFX(0, 12, 11, 0, 24));
      if (f & DSP_NEGB)
         emit(e, NEG(12, 12));
   }

   /* w9 = X extended from 24 bits (w14 = X, stored by the last step) */
   emit(e, SBFX(0, 9, (f & DSP_XSEL) ? R_IN : 11, 0, 24));
   if (last)
      emit(e, MOVR(0, 14, (f & DSP_XSEL) ? R_IN : 11));

   /* w16 = Y extended from 13 bits (w15 = Y, stored by the last step) */
   switch (st->ysel) {
   case 0:
      emit(e, SBFX(0, 16, R_FRC, 0, 13));
      if (last)
         emit(e, MOVR(0, 15, R_FRC));
      break;
   case 1:
      emit(e, LDRH(15, R_DSP, OFF(coef) + st->coef * 2));
      emit(e, SBFX(0, 16, 15, 0, 13));
      break;
   case 2:
      emit(e, SBFX(0, 16, R_YREG, 11, 13));
      if (last)
         emit(e, UBFX(0, 15, R_YREG, 11, 13));
      break;
   default:
      emit(e, UBFX(0, 16, R_YREG, 4, 12));   /* 12 bits: the 13th is 0 */
      if (last)
         emit(e, MOVR(0, 15, 16));
      break;
   }

   if (f & DSP_YRL)
      emit(e, MOVR(0, R_YREG, R_IN));

   /* w13 = SHIFTED, for a step that writes it somewhere (TEMP, EFREG, FRC, memory, ADRS) */
   if ((f & (DSP_TWT | DSP_EWT | DSP_FRCL | DSP_MWT)) || ((f & DSP_ADRL) && st->shift == 3)) {
      switch (st->shift) {
      case 0: Saturate(e, R_ACC); break;
      case 1:
         emit(e, LSLI(0, 13, R_ACC, 1));
         Saturate(e, 13);
         break;
      case 2:
         emit(e, LSLI(0, 13, R_ACC, 1));
         LogicI(e, ANDI, 13, 13, 0xffffff);
         break;
      default: LogicI(e, ANDI, 13, R_ACC, 0xffffff); break;
      }
   }

   if (f & DSP_EWT) {
      emit(e, ASRI(0, 0, 13, 8));
      emit(e, STRH(0, R_DSP, OFF(efreg) + st->ewa * 2));
   }

   /* the product, MUL_OUT (w10) and ACC */
   emit(e, SMULL(10, 9, 16));
   emit(e, LSRI(1, 10, 10, 12));
   emit(e, ADDR(0, R_ACC, 10, 12));
   emit(e, SBFX(0, R_ACC, R_ACC, 0, 26));   /* the 26-bit accumulator */
   if (last) {
      emit(e, STRW(12, R_DSP, OFF(b)));
      emit(e, STRW(14, R_DSP, OFF(x)));
      emit(e, STRH(15, R_DSP, OFF(y)));
      emit(e, STRW(10, R_DSP, OFF(mul_out)));
   }

   if (f & DSP_TWT) {
      emit(e, ADDI(0, 9, R_MDEC, st->twa));
      LogicI(e, ANDI, 9, 9, 0x7f);
      LogicI(e, ANDI, 0, 13, 0xffffff);
      emit(e, STRWX(0, 17, 9));
   }

   if (f & DSP_FRCL) {
      if (st->shift == 3)
         LogicI(e, ANDI, R_FRC, 13, 0xfff);
      else
         emit(e, UBFX(0, R_FRC, 13, 11, 13));
   }

   /* the hand-over */
   if (first) {
      u32 *no_read, *to_float, *done;
      emit(e, LDRW(0, R_DSP, OFF(need_read)));
      no_read = e->p;
      emit(e, CBZW(0));
      emit(e, LDRW(1, R_DSP, OFF(need_nofl)));
      emit(e, STRW(A64_ZR, R_DSP, OFF(need_read)));
      emit(e, STRW(A64_ZR, R_DSP, OFF(need_nofl)));
      to_float = e->p;
      emit(e, CBZW(1));
      HandOverRead(e, 1);
      done = e->p;
      emit(e, B_);
      PatchHere(e, to_float);
      HandOverRead(e, 0);
      PatchHere(e, done);
      PatchHere(e, no_read);

      emit(e, LDRW(0, R_DSP, OFF(need_write)));
      no_read = e->p;
      emit(e, CBZW(0));
      emit(e, STRW(A64_ZR, R_DSP, OFF(need_write)));
      HandOverWrite(e);
      PatchHere(e, no_read);
      tr->rd = tr->wr = 0;   /* whatever they were, the hand-over leaves them clear */
   } else {
      if (tr->rd) {
         HandOverRead(e, tr->nofl);
         tr->rd = tr->nofl = 0;
      }
      if (tr->wr) {
         HandOverWrite(e);
         tr->wr = 0;
      }
   }

   if (f & (DSP_MRD | DSP_MWT)) {
      emit(e, LDRH(0, R_DSP, OFF(madrs) + st->masa * 2));
      if (!(f & DSP_TABLE))
         emit(e, ADDR(0, 0, 0, R_MDEC));
      if (f & DSP_ADREB) {
         emit(e, SBFX(0, 1, R_ADRS, 0, 12));   /* a signed 12-bit offset */
         emit(e, ADDR(0, 0, 0, 1));
      }
      if (f & DSP_NXADR)
         emit(e, ADDI(0, 0, 0, 1));
      if (f & DSP_TABLE)
         LogicI(e, ANDI, 0, 0, 0xffff);
      else {
         emit(e, LDRW(1, 31, SP_RBLMASK));
         emit(e, LOG(AND_, 0, 0, 0, 1, 0));
      }
      emit(e, LDRW(1, 31, SP_RBASE));
      emit(e, ADDR(0, 0, 0, 1));
      LogicI(e, ANDI, R_IO, 0, 0x7ffff);
      if (f & DSP_MRD) {
         tr->rd = 1;
         tr->nofl = (f & DSP_NOFL) != 0;
         tr->rd_dirty = 1;
      }
      if (f & DSP_MWT) {
         if (f & DSP_NOFL)
            emit(e, ASRI(0, 1, 13, 8));
         else
            IntToFloat(e);
         emit(e, STRH(1, R_DSP, OFF(write_data)));
         tr->wr = 1;
         tr->wr_dirty = 1;
      }
   }

   if (f & DSP_ADRL) {
      if (st->shift == 3)
         emit(e, UBFX(0, R_ADRS, 13, 12, 12));
      else {
         emit(e, SBFX(0, R_ADRS, R_IN, 16, 8));   /* INPUTS sign-extended from 24 bits */
         LogicI(e, ANDI, R_ADRS, R_ADRS, 0xfff);
      }
   }

}

static u32 *code;
static struct DspStep compiled[128];
static int compiled_n = -1;
static ScspDspJitFn compiled_fn;

static ScspDspJitFn Compile(const struct DspStep *steps, int n)
{
   Emit em, *e = &em;
   Track tr = { 0, 0, 0, 0, 0 };
   int k;

   e->start = e->p = code;
   e->end = code + CODE_WORDS;
   e->full = 0;

   emit(e, STPPRE(29, 30, 31, -FRAME));
   emit(e, STP(19, 20, 31, 16));
   emit(e, STP(21, 22, 31, 32));
   emit(e, STP(23, 24, 31, 48));
   emit(e, STP(25, 26, 31, 64));
   emit(e, STP(27, 28, 31, 80));
   emit(e, MOVR(1, R_DSP, 0));
   emit(e, MOVR(1, R_RAM, 1));
   emit(e, LDRW(R_IN, R_DSP, OFF(inputs)));
   emit(e, LDRW(R_ACC, R_DSP, OFF(acc)));
   emit(e, LDRW(R_YREG, R_DSP, OFF(y_reg)));
   emit(e, LDRH(R_FRC, R_DSP, OFF(frc_reg)));
   emit(e, LDRH(R_ADRS, R_DSP, OFF(adrs_reg)));
   emit(e, LDRW(R_MRD, R_DSP, OFF(mrd_value)));
   emit(e, LDRW(R_IO, R_DSP, OFF(io_addr)));
   emit(e, LDRW(R_MDEC, R_DSP, OFF(mdec_ct)));
   emit(e, ADDI(1, 17, R_DSP, OFF(temp)));
   /* (0x2000 << (rbl & 3)) - 1 and (rbp << 11) * 2 */
   emit(e, LDRW(0, R_DSP, OFF(rbl)));
   LogicI(e, ANDI, 0, 0, 3);
   emit(e, MOVZ(0, 1, 0x2000, 0));
   emit(e, LSLV(1, 1, 0));
   emit(e, SUBI(0, 1, 1, 1));
   emit(e, STRW(1, 31, SP_RBLMASK));
   emit(e, LDRW(0, R_DSP, OFF(rbp)));
   emit(e, LSLI(0, 0, 0, 12));
   emit(e, STRW(0, 31, SP_RBASE));

   for (k = 0; k < n; k++)
      EmitStep(e, &steps[k], &tr, k == 0, k == n - 1);

   emit(e, STRW(R_IN, R_DSP, OFF(inputs)));
   emit(e, STRW(R_ACC, R_DSP, OFF(acc)));
   emit(e, STRW(R_YREG, R_DSP, OFF(y_reg)));
   emit(e, STRH(R_FRC, R_DSP, OFF(frc_reg)));
   emit(e, STRH(R_ADRS, R_DSP, OFF(adrs_reg)));
   emit(e, STRW(R_MRD, R_DSP, OFF(mrd_value)));
   emit(e, STRW(R_IO, R_DSP, OFF(io_addr)));
   if (n > 0) {
      if (tr.rd_dirty) {
         MovImm(e, 0, tr.rd);
         emit(e, STRW(0, R_DSP, OFF(need_read)));
         MovImm(e, 0, tr.nofl);
         emit(e, STRW(0, R_DSP, OFF(need_nofl)));
      }
      if (tr.wr_dirty) {
         MovImm(e, 0, tr.wr);
         emit(e, STRW(0, R_DSP, OFF(need_write)));
      }
   }
   LogicI(e, ANDI, 0, R_ACC, 0x3ffffff);
   emit(e, STRW(0, R_DSP, OFF(shifted)));
   emit(e, LDP(19, 20, 31, 16));
   emit(e, LDP(21, 22, 31, 32));
   emit(e, LDP(23, 24, 31, 48));
   emit(e, LDP(25, 26, 31, 64));
   emit(e, LDP(27, 28, 31, 80));
   emit(e, LDPPOST(29, 30, 31, FRAME));
   emit(e, RET);

   if (e->full)
      return NULL;
   __builtin___clear_cache((char *)e->start, (char *)e->p);
   return (ScspDspJitFn)(uintptr_t)e->start;
}

ScspDspJitFn ScspDspJitCompile(const struct DspStep *steps, int n)
{
   static int inited;
   if (!inited) {
      const char *env = getenv("YAB_SCSP_DSP_JIT");
      inited = 1;
      if (env && !atoi(env))
         scsp_dsp_jit_on = 0;
      else {
         void *m = mmap(NULL, CODE_WORDS * 4, PROT_READ | PROT_WRITE | PROT_EXEC,
                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
         code = m == MAP_FAILED ? NULL : (u32 *)m;
      }
   }
   if (!code)
      return NULL;
   if (n == compiled_n && !memcmp(steps, compiled, n * sizeof(*steps)))
      return compiled_fn;
   compiled_fn = Compile(steps, n);
   compiled_n = compiled_fn ? n : -1;
   if (compiled_fn)
      memcpy(compiled, steps, n * sizeof(*steps));
   return compiled_fn;
}

#else

ScspDspJitFn ScspDspJitCompile(const struct DspStep *steps, int n)
{
   (void)steps;
   (void)n;
   return NULL;
}

#endif
