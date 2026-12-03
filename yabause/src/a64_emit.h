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

/* AArch64 instruction encodings shared by the DSP recompilers (scu_dsp_a64.c, scsp_dsp_a64.c).
   Register 31 is the zero register where an encoding reads it so (A64_ZR). */

#ifndef A64_EMIT_H
#define A64_EMIT_H

#include "core.h"

#define A64_ZR 31

/* ARM64 condition codes */
enum { EQ = 0, NE = 1, CS = 2, CC = 3, MI = 4, PL = 5, AL = 14 };

/* --- Encodings --------------------------------------------------------------------------- */

static INLINE u32 MOVZ(int sf, int rd, u32 imm, int hw) { return (sf ? 0xD2800000u : 0x52800000u) | (hw << 21) | ((imm & 0xffff) << 5) | rd; }
static INLINE u32 MOVK(int sf, int rd, u32 imm, int hw) { return (sf ? 0xF2800000u : 0x72800000u) | (hw << 21) | ((imm & 0xffff) << 5) | rd; }
static INLINE u32 MOVN(int sf, int rd, u32 imm, int hw) { return (sf ? 0x92800000u : 0x12800000u) | (hw << 21) | ((imm & 0xffff) << 5) | rd; }
static INLINE u32 ADDI(int sf, int rd, int rn, u32 imm) { return (sf ? 0x91000000u : 0x11000000u) | (imm << 10) | (rn << 5) | rd; }
static INLINE u32 SUBI(int sf, int rd, int rn, u32 imm) { return (sf ? 0xD1000000u : 0x51000000u) | (imm << 10) | (rn << 5) | rd; }
static INLINE u32 SUBSI(int sf, int rd, int rn, u32 imm) { return (sf ? 0xF1000000u : 0x71000000u) | (imm << 10) | (rn << 5) | rd; }
static INLINE u32 CMPI(int sf, int rn, u32 imm) { return SUBSI(sf, A64_ZR, rn, imm); }
static INLINE u32 ADDR(int sf, int rd, int rn, int rm) { return (sf ? 0x8B000000u : 0x0B000000u) | (rm << 16) | (rn << 5) | rd; }
static INLINE u32 ADDSR(int sf, int rd, int rn, int rm) { return (sf ? 0xAB000000u : 0x2B000000u) | (rm << 16) | (rn << 5) | rd; }
static INLINE u32 SUBSR(int sf, int rd, int rn, int rm) { return (sf ? 0xEB000000u : 0x6B000000u) | (rm << 16) | (rn << 5) | rd; }
static INLINE u32 CMPR(int sf, int rn, int rm) { return SUBSR(sf, A64_ZR, rn, rm); }
/* add xd, xn, wm, uxtw #amt */
static INLINE u32 ADDUXTW(int rd, int rn, int rm, int amt) { return 0x8B204000u | (rm << 16) | (amt << 10) | (rn << 5) | rd; }
/* Logical, shifted register (LSL by amt) */
static INLINE u32 LOG(u32 op32, int sf, int rd, int rn, int rm, int amt) { return op32 | (sf ? 0x80000000u : 0) | (rm << 16) | (amt << 10) | (rn << 5) | rd; }
#define AND_ 0x0A000000u
#define ORR_ 0x2A000000u
#define EOR_ 0x4A000000u
static INLINE u32 MOVR(int sf, int rd, int rm) { return LOG(ORR_, sf, rd, A64_ZR, rm, 0); }
static INLINE u32 SBFM(int sf, int rd, int rn, int immr, int imms) { return (sf ? 0x93400000u : 0x13000000u) | (immr << 16) | (imms << 10) | (rn << 5) | rd; }
static INLINE u32 BFM(int sf, int rd, int rn, int immr, int imms) { return (sf ? 0xB3400000u : 0x33000000u) | (immr << 16) | (imms << 10) | (rn << 5) | rd; }
static INLINE u32 UBFM(int sf, int rd, int rn, int immr, int imms) { return (sf ? 0xD3400000u : 0x53000000u) | (immr << 16) | (imms << 10) | (rn << 5) | rd; }
static INLINE u32 SXTW(int rd, int rn) { return SBFM(1, rd, rn, 0, 31); }
static INLINE u32 UBFX(int sf, int rd, int rn, int lsb, int width) { return UBFM(sf, rd, rn, lsb, lsb + width - 1); }
static INLINE u32 SBFX(int sf, int rd, int rn, int lsb, int width) { return SBFM(sf, rd, rn, lsb, lsb + width - 1); }
static INLINE u32 BFI(int sf, int rd, int rn, int lsb, int width) { int size = sf ? 64 : 32; return BFM(sf, rd, rn, (size - lsb) % size, width - 1); }
static INLINE u32 UBFIZ(int sf, int rd, int rn, int lsb, int width) { int size = sf ? 64 : 32; return UBFM(sf, rd, rn, (size - lsb) % size, width - 1); }
static INLINE u32 LSLI(int sf, int rd, int rn, int sh) { int size = sf ? 64 : 32; return UBFM(sf, rd, rn, (size - sh) % size, size - 1 - sh); }
static INLINE u32 LSRI(int sf, int rd, int rn, int sh) { return UBFM(sf, rd, rn, sh, sf ? 63 : 31); }
static INLINE u32 ASRI(int sf, int rd, int rn, int sh) { return SBFM(sf, rd, rn, sh, sf ? 63 : 31); }
static INLINE u32 RORI(int sf, int rd, int rn, int sh) { return (sf ? 0x93C00000u : 0x13800000u) | (rn << 16) | (sh << 10) | (rn << 5) | rd; }
static INLINE u32 CSET(int sf, int rd, int cond) { return (sf ? 0x9A800400u : 0x1A800400u) | (A64_ZR << 16) | ((cond ^ 1) << 12) | (A64_ZR << 5) | rd; }
static INLINE u32 SMULL(int rd, int rn, int rm) { return 0x9B207C00u | (rm << 16) | (rn << 5) | rd; }
static INLINE u32 LDRB(int rt, int rn, u32 off) { return 0x39400000u | (off << 10) | (rn << 5) | rt; }
static INLINE u32 STRB(int rt, int rn, u32 off) { return 0x39000000u | (off << 10) | (rn << 5) | rt; }
static INLINE u32 LDRH(int rt, int rn, u32 off) { return 0x79400000u | ((off / 2) << 10) | (rn << 5) | rt; }
static INLINE u32 STRH(int rt, int rn, u32 off) { return 0x79000000u | ((off / 2) << 10) | (rn << 5) | rt; }
static INLINE u32 LDRW(int rt, int rn, u32 off) { return 0xB9400000u | ((off / 4) << 10) | (rn << 5) | rt; }
static INLINE u32 STRW(int rt, int rn, u32 off) { return 0xB9000000u | ((off / 4) << 10) | (rn << 5) | rt; }
static INLINE u32 LDRX(int rt, int rn, u32 off) { return 0xF9400000u | ((off / 8) << 10) | (rn << 5) | rt; }
static INLINE u32 STRX(int rt, int rn, u32 off) { return 0xF9000000u | ((off / 8) << 10) | (rn << 5) | rt; }
/* ldr wt, [xn, wm, uxtw #2] and str */
static INLINE u32 LDRWUXTW(int rt, int rn, int rm) { return 0xB8605800u | (rm << 16) | (rn << 5) | rt; }
static INLINE u32 STRWUXTW(int rt, int rn, int rm) { return 0xB8205800u | (rm << 16) | (rn << 5) | rt; }
/* ldr xt, [xn, xm, lsl #3] */
static INLINE u32 LDRXIDX(int rt, int rn, int rm) { return 0xF8607800u | (rm << 16) | (rn << 5) | rt; }
static INLINE u32 STPPRE(int rt, int rt2, int rn, int off) { return 0xA9800000u | (((off / 8) & 0x7f) << 15) | (rt2 << 10) | (rn << 5) | rt; }
static INLINE u32 STP(int rt, int rt2, int rn, int off) { return 0xA9000000u | (((off / 8) & 0x7f) << 15) | (rt2 << 10) | (rn << 5) | rt; }
static INLINE u32 LDP(int rt, int rt2, int rn, int off) { return 0xA9400000u | (((off / 8) & 0x7f) << 15) | (rt2 << 10) | (rn << 5) | rt; }
static INLINE u32 LDPPOST(int rt, int rt2, int rn, int off) { return 0xA8C00000u | (((off / 8) & 0x7f) << 15) | (rt2 << 10) | (rn << 5) | rt; }
static INLINE u32 BR(int rn) { return 0xD61F0000u | (rn << 5); }
static INLINE u32 BLR(int rn) { return 0xD63F0000u | (rn << 5); }
#define RET 0xD65F03C0u
/* Branches with a zero offset, patched later */
#define B_ 0x14000000u
static INLINE u32 BCOND(int cond) { return 0x54000000u | cond; }
static INLINE u32 CBZW(int rt) { return 0x34000000u | rt; }
static INLINE u32 CBNZW(int rt) { return 0x35000000u | rt; }
static INLINE u32 CBZX(int rt) { return 0xB4000000u | rt; }
static INLINE u32 CBNZX(int rt) { return 0xB5000000u | rt; }
static INLINE u32 TBZ(int rt, int bit) { return 0x36000000u | (bit << 19) | rt; }
static INLINE u32 TBNZ(int rt, int bit) { return 0x37000000u | (bit << 19) | rt; }

/* Logical immediates (TST): found by decoding every encoding, as the ARM ARM's DecodeBitMasks */
static INLINE int LogImm32(u32 value, u32 *bits)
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

#endif
