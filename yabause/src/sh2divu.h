/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  Copyright 2026 Yabadabadoo contributors

    This file is part of Yabause.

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
    Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301  USA
*/

/* SH-2 divide unit, 64-bit / 32-bit signed divide without a 64-bit division.
 *
 * On 32-bit ARM a 64-bit division is a libgcc call (__aeabi_ldivmod, ~200 cycles). Here: magnitudes,
 * then a 64/32 unsigned divide from two 32-bit divides (one hardware udiv each on the Cortex-A7;
 * Hacker's Delight, "divlu"), with the overflow rules of the SH7604 as Mednafen models them.
 */

#ifndef SH2DIVU_H
#define SH2DIVU_H

#include "core.h"

/* (u1:u0) / v with u1 < v (the quotient fits in 32 bits); v != 0. Returns the quotient, *r = remainder. */
static INLINE u32 SH2DivU64by32(u32 u1, u32 u0, u32 v, u32 *r)
{
   const u32 b = 0x10000;
   int s = __builtin_clz(v);
   u32 vn1, vn0, un32, un21, un10, un1, un0, q1, q0, rhat;

   /* normalise: top bit of v set; (u0 >> 1) >> (31 - s) is u0 >> (32 - s) without a shift by 32 */
   v <<= s;
   vn1 = v >> 16;
   vn0 = v & 0xFFFF;
   un32 = (u1 << s) | ((u0 >> 1) >> (31 - s));
   un10 = u0 << s;
   un1 = un10 >> 16;
   un0 = un10 & 0xFFFF;

   q1 = un32 / vn1;
   rhat = un32 - q1 * vn1;
   while (q1 >= b || q1 * vn0 > b * rhat + un1)
   {
      q1--;
      rhat += vn1;
      if (rhat >= b)
         break;
   }

   un21 = un32 * b + un1 - q1 * v;
   q0 = un21 / vn1;
   rhat = un21 - q0 * vn1;
   while (q0 >= b || q0 * vn0 > b * rhat + un0)
   {
      q0--;
      rhat += vn1;
      if (rhat >= b)
         break;
   }

   *r = (un21 * b + un0 - q0 * v) >> s;
   return q1 * b + q0;
}

/* The divider's state after an overflowing 64/32 divide: three steps of its
 * non-restoring algorithm (Mednafen's DIVU64_Partial). DVDNTH is the high
 * word; DVDNTL the low word when the overflow interrupt is enabled. */
static INLINE u64 SH2DivPartial64(u64 dividend, u32 divisor)
{
   int m = divisor >> 31, q = dividend >> 63, x;

   for (x = 0; x < 3; x++)
   {
      if (!(q ^ m))
         dividend -= (u64)divisor << 32;
      else
         dividend += (u64)divisor << 32;
      q = dividend >> 63;
      dividend = (dividend << 1) | (u64)(q ^ 1 ^ m);
   }
   return dividend;
}

/* DVDNTH:DVDNTL / DVSR (signed), dvsr != 0, as the SH7604 divides. Returns 1
 * on overflow, else 0; *l / *h get the new DVDNTL / DVDNTH. A quotient
 * outside -2^31+1 .. 2^31-1 overflows, except a magnitude of exactly 2^31
 * from an exact division of a negative dividend: by a negative divisor
 * (+2^31, which leaves 0x80000000) or by a positive one (-2^31). The second
 * is Ymir's rule and what MiSTer's divider does; Mednafen overflows there.
 * On overflow DVDNTH holds the divider's partial result (Mednafen's
 * DIVU64_Partial) and DVDNTL 0x7FFFFFFF or 0x80000000 by the sign of
 * DVDNTH ^ DVSR, or the partial result's low word when ovfie is set. */
static INLINE int SH2DivS64by32(u32 dvsr, u32 h, u32 l, u32 *nl, u32 *nh, int ovfie)
{
   int nneg = (s32) h < 0;
   int qneg = nneg != ((s32) dvsr < 0);
   u32 v = (s32) dvsr < 0 ? 0 - dvsr : dvsr;
   u32 u1 = h, u0 = l, q, r;

   if (nneg)
   {
      u0 = 0 - l;
      u1 = ~h + (l == 0);
   }

   if (u1 < v)
   {
      q = SH2DivU64by32(u1, u0, v, &r);
      if (q == 0x80000000 && nneg && r == 0)
      {
         *nl = q;
         *nh = 0;
         return 0;
      }
      if (q <= 0x7FFFFFFF)
      {
         *nl = qneg ? 0 - q : q;
         *nh = nneg ? 0 - r : r;
         return 0;
      }
   }

   {
      u64 t = SH2DivPartial64(((u64) h << 32) | l, dvsr);
      *nh = (u32) (t >> 32);
      *nl = ovfie ? (u32) t : 0x7FFFFFFF + ((s32) (h ^ dvsr) < 0);
   }
   return 1;
}

#endif
