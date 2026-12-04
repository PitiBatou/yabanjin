/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  Copyright 2006 Theo Berkau (vidsoft.c, which this is derived from)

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

/*! \file vidsoftquad.c
    \brief VDP1 quads drawn last line first (vidsoftvdp1.c's drawQuad()), same output.

    The VDP1 draws a quad as stacked lines, and where its sides are longer
    than its height the lines overlap: in Sega Rally most points plotted are
    painted over by a later line of the same quad. When the quad's mode never
    reads the framebuffer (replace, or Gouraud on a textured quad), a pixel
    ends up with what the LAST line that writes it wrote. So drawQuad() can
    draw such a quad's lines last first and skip every point whose pixel a
    later line already wrote (stamp[pos] == gen): the same framebuffer, without
    the texel reads, colour lookups and Gouraud maths of the hidden points.
    Each line still walks all its points in their order (the Gouraud sums are
    counted along the line, as before); the points of one line are distinct
    pixels.

    The loops here are the lean loops of vidsoftvdp1.c (QuadPlotCM1Gouraud(),
    QuadPlotLeanBody(), QuadPlotLeanRGBPlain()) with the
    stamp test before the texel read and the stamp written with the pixel;
    keep them the same as those. In a file of their own, for GCC's per-file
    inlining limit.

    The pen a line leaves behind (QuadPen: last texel, its visibility) is not
    read again: every point sets the texel and its visibility before it plots.
    Gouraud levels come with each point (QuadLine.gt). The visibility left behind is kept as it was; the
    texel is that of the last point read, which now is another one.
*/

#include <stdlib.h>
#include <string.h>
#include "vidsoftquad.h"
#include "memory.h"

#define COLOR(cp,r,g,b)    (((r)&0x1F)|(((g)&0x1F)<<5)|(((b)&0x1F)<<10)|((cp)&0x8000))

/* vidsoftvdp1.c's gouraudAdjust() */
static INLINE int QuadRevGouraud(int color, int tableValue)
{
   color += (tableValue - 0x10);
   if (color < 0) color = 0;
   if (color > 0x1f) color = 0x1f;
   return color;
}

/* The chip's Gouraud shading (Mednafen's GourauderTheTerrible): the three 5-bit levels of a colour,
   packed as in the Gouraud table, each moved from its start to its end over `length` steps by an
   error term of its own, the way a line moves along its minor axis. A step moves every level by
   intinc, and by one more where its error term runs out. */
typedef struct {
   u32 g, intinc;
   s32 ginc[3], err[3], inc[3], adj[3];
} Vdp1Gour;

static void Vdp1GourSetup(Vdp1Gour *s, int length, u16 gstart, u16 gend)
{
   int c;
   s->g = gstart & 0x7FFF;
   s->intinc = 0;
   for (c = 0; c < 3; c++)
   {
      const int dg = ((gend >> (c * 5)) & 0x1F) - ((gstart >> (c * 5)) & 0x1F);
      const int adg = abs(dg), neg = dg < 0;
      s->ginc[c] = (s32)((u32)(dg >= 0 ? 1 : -1) << (c * 5));
      if (length <= adg)
      {
         /* more levels than steps: whole levels a step, and the rest by the error term */
         s->inc[c] = (adg + 1) * 2;
         s->adj[c] = length * 2;
         s->err[c] = adg + 1 - (length * 2 + neg);
         while (s->err[c] >= 0) { s->g += s->ginc[c]; s->err[c] -= s->adj[c]; }
         while (s->inc[c] >= s->adj[c]) { s->intinc += s->ginc[c]; s->inc[c] -= s->adj[c]; }
      }
      else
      {
         s->inc[c] = adg * 2;
         s->adj[c] = (length - 1) * 2;
         s->err[c] = length - (length * 2 - neg);
         if (s->err[c] >= 0) { s->g += s->ginc[c]; s->err[c] -= s->adj[c]; }
         if (s->inc[c] >= s->adj[c]) { s->intinc += s->ginc[c]; s->inc[c] -= s->adj[c]; }
      }
      s->err[c] = ~s->err[c];
   }
}

static INLINE void Vdp1GourStep(Vdp1Gour *s)
{
   int c;
   s->g += s->intinc;
   for (c = 0; c < 3; c++)
   {
      s32 m;
      s->err[c] -= s->inc[c];
      m = s->err[c] >> 31;
      s->g += (u32)(s->ginc[c] & m);
      s->err[c] += s->adj[c] & m;
   }
}

/* An edge's levels at each of its n steps: the edge moves its levels on with itself */
void Vdp1ShadeEdge(u16 *out, int n, u16 g0, u16 g1)
{
   Vdp1Gour s;
   int k;
   Vdp1GourSetup(&s, n, g0, g1);
   for (k = 0; k < n; k++)
   {
      out[k] = (u16)s.g;
      Vdp1GourStep(&s);
   }
}

/* A line's levels at each of the points its walk visits (QuadWalk() for greedy, the line commands'
   walk without the added dots otherwise), |dx| + |dy| + 1 or the major length + 1 of them: one step
   for each step along the major axis. The dot a minor step adds takes the next step's levels, as
   on the chip, where it is drawn with that step. Returns how many. */
int Vdp1ShadeLine(u16 *out, int x1, int y1, int x2, int y2, int greedy, u16 g0, u16 g1)
{
   const int adx = abs(x2 - x1), ady = abs(y2 - y1);
   const int major = adx >= ady ? adx : ady, minor2 = 2 * (adx >= ady ? ady : adx), major2 = 2 * major;
   Vdp1Gour s;
   int j, k = 0, b = -major - 1;

   Vdp1GourSetup(&s, major + 1, g0, g1);
   for (j = 0; j < major; j++)
   {
      out[k++] = (u16)s.g;
      Vdp1GourStep(&s);
      if (greedy)
      {
         b += minor2;
         if (b >= 0)
         {
            b -= major2;
            out[k++] = (u16)s.g;
         }
      }
   }
   out[k++] = (u16)s.g;
   return k;
}

/* Which quads can be drawn last line first: every line of them goes to one of
 * the loops below, and none reads the framebuffer: the lean loops of vidsoftvdp1.c on the
 * 16-bit framebuffer (replace or Gouraud, textured, no end codes, mesh,
 * MSB-on, double interlace or user clipping "outside"). Untextured quads stay
 * as they are: their points cost no more than a stamp. Not the 8-bit
 * framebuffer: Virtua Fighter 2's quads there overlap little, and drawn last
 * line first it ran 1.5 % slower (device, 2026-10-28). */
static int QuadRevMode(int fb8, int colormode, int drawmode, int isTextured, int endcodes, int mesh, int msbon,
                       int dil_skip, int user_clip)
{
   if (fb8 || !isTextured || mesh || msbon || dil_skip >= 0 || user_clip == 2 || endcodes)
      return 0;
   if (colormode == 5)
      return drawmode == 0 || drawmode == 4;
   return (drawmode == 0 && (colormode == 0 || colormode == 1 || colormode == 4)) ||
          (drawmode == 4 && colormode == 1);
}

/* one stamp per framebuffer pixel and VDP1 thread; a quad's stamp is the next value of gen, the buffer is cleared
 * (where quads stamped) when gen wraps */
static u8 quad_rev_stamp[2][0x20000];
static u32 quad_rev_gen[2];
static int quad_rev_lo[2] = { 0x20000, 0x20000 }, quad_rev_hi[2];

static u8 *QuadRevBegin(int tid, int width, int xmax, int miny, int maxy, u32 *gen)
{
   int lo, hi;
   if (++quad_rev_gen[tid] > 0xFF)
   {
      if (quad_rev_hi[tid] > quad_rev_lo[tid])
         memset(quad_rev_stamp[tid] + quad_rev_lo[tid], 0, quad_rev_hi[tid] - quad_rev_lo[tid]);
      quad_rev_lo[tid] = 0x20000;
      quad_rev_hi[tid] = 0;
      quad_rev_gen[tid] = 1;
   }
   /* the positions this quad can stamp: row * width + x for its rows
    * (framebuffer rows, already divided for double interlace) and x within
    * the system clip (which may be wider than the framebuffer) */
   lo = miny < 0 ? 0 : miny * width;
   hi = maxy * width + (xmax > width ? xmax : width) + 1;
   if (hi > 0x20000)
      hi = 0x20000;
   if (lo < quad_rev_lo[tid]) quad_rev_lo[tid] = lo;
   if (hi > quad_rev_hi[tid]) quad_rev_hi[tid] = hi;
   *gen = quad_rev_gen[tid];
   return quad_rev_stamp[tid];
}

/* the line template of each VDP1 thread's current last-line-first quad */
static QuadLine quad_rev_line[2];
static int quad_rev_inbuf[2];   /* 16-bit: every point inside the clip area and rows is below 0x20000 */

/* drawQuad(), for a quad on the fast path: whether to draw it last line
 * first. If so, its stamps are set up and the per-quad part of its lines
 * (QuadLine, as DrawLineQuad() fills it) is kept for QuadRevLine(). The mode
 * as Vdp1QuadSetup() reads it. YAB_QUADREV=0: never (for comparisons). */
int QuadRevStart(int tid, const vdp1cmd_struct *cmd, Vdp1 *regs, u8 *ram, u8 *fb, int fb8, int dil_skip, int cw,
                 int interlace, int width, int row_lo, int row_hi, int miny, int maxy, const u32 *pts,
                 const u16 *tix)
{
   static int on = -1;
   QuadLine *L = &quad_rev_line[tid];
   const int pmod = cmd->CMDPMOD, shape = cmd->CMDCTRL & 0x7;
   const int isTextured = shape < 4;
   const int user_clip = (pmod & 0x0400) ? ((((pmod >> 9) & 0x3) == 0x3) ? 2 : 1) : 0;

   if (on < 0)
   {
      const char *e = getenv("YAB_QUADREV");
      on = !(e && e[0] == '0');
   }
   if (!on || !QuadRevMode(fb8, (pmod >> 3) & 0x7, pmod & 0x7, isTextured, isTextured && !(pmod & 0x80),
                           pmod & 0x0100, pmod & 0x8000, dil_skip, user_clip))
      return 0;
   L->pts = pts; L->tix = tix; L->fb = (u16 *)fb; L->fb8 = fb; L->ram = ram; L->regs = regs; L->cmd = (vdp1cmd_struct *)cmd;
   L->colorbank = cmd->CMDCOLR; L->colorlut = (u32)(cmd->CMDCOLR & 0xFFFC) << 3;
   L->colormode = (pmod >> 3) & 0x7; L->drawmode = pmod & 0x7; L->flip = (cmd->CMDCTRL & 0x30) >> 4;
   L->SPD = (pmod & 0x40) != 0; L->endcodes = isTextured && !(pmod & 0x80); L->isTextured = isTextured;
   L->eclimit = 2;
   L->untexturedColor = 0; L->mesh = 0; L->msbon = 0; L->dil_skip = dil_skip; L->cw = cw;
   L->interlace = interlace; L->width = width; L->user_clip = user_clip;
   L->row_lo = row_lo; L->row_hi = row_hi;
   {
      int ymax = regs->systemclipY2 < row_hi - 1 ? regs->systemclipY2 : row_hi - 1;
      quad_rev_inbuf[tid] = ymax < 0x20000 && regs->systemclipX2 < 0x20000 &&
                            (s64)ymax * width + regs->systemclipX2 < 0x20000;
   }
   L->stamp = QuadRevBegin(tid, width, regs->systemclipX2, miny, maxy, &L->gen);
   return 1;
}

/* drawQuad()'s line walk (iterateOverLine() with greedy set), see QuadWalk().
 * x major: a point per x step and, for every y step, one more at (x + ax, old
 * y) when the line goes the same way on both axes ("same"), else at (x, new
 * y). The error term of the original (doubled, a += 2 dy against 2 dx, from
 * half a step in, with dx negated when ax != ay) always has the sign of the
 * minor step or is 0, so it is kept here as b against the absolute deltas,
 * less 2 adx (2 ady when y is major): the step is where b reaches 0. */
static INLINE __attribute__((always_inline)) void QuadWalkX(const int same, u32 *p, int x, u32 Y, int ax, u32 ystep,
                                                            int adx, int ady)
{
   const int ady2 = 2 * ady, adx2 = 2 * adx;
   int b = -adx - 1, i;
   for (i = adx; i != 0; i--, x += ax)
   {
      *p++ = ((u32)x & 0xFFFF) | Y;
      b += ady2;
      if (b >= 0)
      {
         b -= adx2;
         if (same)
         {
            *p++ = ((u32)(x + ax) & 0xFFFF) | Y;
            Y += ystep;
         }
         else
         {
            Y += ystep;
            *p++ = ((u32)x & 0xFFFF) | Y;
         }
      }
   }
}

/* y major: a point per y step and, for every x step, one more at (new x, y)
 * ("same"), else at (old x, y + ay) */
static INLINE __attribute__((always_inline)) void QuadWalkY(const int same, u32 *p, int x, u32 Y, int ax, u32 ystep,
                                                            int adx, int ady)
{
   const int ady2 = 2 * ady, adx2 = 2 * adx;
   int b = -ady - 1, i;
   for (i = ady; i != 0; i--, Y += ystep)
   {
      *p++ = ((u32)x & 0xFFFF) | Y;
      b += adx2;
      if (b >= 0)
      {
         b -= ady2;
         if (same)
         {
            x += ax;
            *p++ = ((u32)x & 0xFFFF) | Y;
         }
         else
         {
            *p++ = ((u32)x & 0xFFFF) | (Y + ystep);
            x += ax;
         }
      }
   }
}

/* The points of the line from (x1, y1) to (x2, y2) as drawQuad() walks them,
 * into pts as (y << 16) | (u16)x in walking order, |dx| + |dy| + 1 of them
 * (the last is (x2, y2)); returns how many. Endpoints within 999 of each
 * other. In small loops of their own so they keep their values in registers
 * (inside drawQuad() the walk spilled three to the stack). */
int QuadWalk(u32 *pts, int x1, int y1, int x2, int y2)
{
   const int dx = x2 - x1, dy = y2 - y1;
   const int ax = dx >= 0 ? 1 : -1, ay = dy >= 0 ? 1 : -1;
   const int adx = abs(dx), ady = abs(dy), n = adx + ady + 1;
   const u32 ystep = (u32)ay << 16, Y = (u32)y1 << 16;

   pts[n - 1] = ((u32)x2 & 0xFFFF) | ((u32)y2 << 16);
   if (adx >= ady)
   {
      if (ax == ay)
         QuadWalkX(1, pts, x1, Y, ax, ystep, adx, ady);
      else
         QuadWalkX(0, pts, x1, Y, ax, ystep, adx, ady);
   }
   else if (ax == ay)
      QuadWalkY(1, pts, x1, Y, ax, ystep, adx, ady);
   else
      QuadWalkY(0, pts, x1, Y, ax, ystep, adx, ady);
   return n;
}

/* A stretch of QuadWalkX(): `count` steps along x from where the walk stands (*kp points written,
 * at *xp, *Yp, with the error term *bp). tex: each point's count of texels passed as well (t).
 * The chip moves on in the texture once for each step along the major axis, and the dot it adds
 * at a step along the minor axis has the texel of the step it is added in: the next point's.
 * The count is the whole part of a sum that grows by `step` a step (QuadTexStepSet()). */
static INLINE __attribute__((always_inline)) void QuadWalkXPart(const int same, const int tex, u32 *p, u16 *t, int count,
   int *kp, int *xp, u32 *Yp, int *bp, int ax, u32 ystep, int adx, int ady, u64 *accp, u64 step)
{
   const int ady2 = 2 * ady, adx2 = 2 * adx;
   int k = *kp, x = *xp, b = *bp, i;
   u32 Y = *Yp;
   u64 acc = *accp;
   for (i = count; i > 0; i--, x += ax)
   {
      p[k] = ((u32)x & 0xFFFF) | Y;
      if (tex)
      {
         t[k] = (u16)(acc >> 32);
         acc += step;
      }
      k++;
      b += ady2;
      if (b >= 0)
      {
         b -= adx2;
         if (same)
         {
            p[k] = ((u32)(x + ax) & 0xFFFF) | Y;
            Y += ystep;
         }
         else
         {
            Y += ystep;
            p[k] = ((u32)x & 0xFFFF) | Y;
         }
         if (tex)
            t[k] = (u16)(acc >> 32);
         k++;
      }
   }
   *kp = k; *xp = x; *Yp = Y; *bp = b; *accp = acc;
}

/* A stretch of QuadWalkY() the same way */
static INLINE __attribute__((always_inline)) void QuadWalkYPart(const int same, const int tex, u32 *p, u16 *t, int count,
   int *kp, int *xp, u32 *Yp, int *bp, int ax, u32 ystep, int adx, int ady, u64 *accp, u64 step)
{
   const int ady2 = 2 * ady, adx2 = 2 * adx;
   int k = *kp, x = *xp, b = *bp, i;
   u32 Y = *Yp;
   u64 acc = *accp;
   for (i = count; i > 0; i--, Y += ystep)
   {
      p[k] = ((u32)x & 0xFFFF) | Y;
      if (tex)
      {
         t[k] = (u16)(acc >> 32);
         acc += step;
      }
      k++;
      b += adx2;
      if (b >= 0)
      {
         b -= ady2;
         if (same)
         {
            x += ax;
            p[k] = ((u32)x & 0xFFFF) | Y;
         }
         else
         {
            p[k] = ((u32)x & 0xFFFF) | (Y + ystep);
            x += ax;
         }
         if (tex)
            t[k] = (u16)(acc >> 32);
         k++;
      }
   }
   *kp = k; *xp = x; *Yp = Y; *bp = b; *accp = acc;
}

/* 2^32 / n, rounded up past it, for a line's dots n (up to 1,000): filled by the first
 * textured line */
static u64 quad_recip[1001];

/* How a line of `major` steps along its major axis counts its way through a texture row cw
 * texels wide, for QuadWalkTex(). By step j the chip has passed (a j + b) / d texels, whole
 * (Vdp1TexelRule): with more texels than dots, j cw / len + (cw - rev) / (2 len); with fewer,
 * j last / (len - 1) + (len - 2 + rev) / (2 (len - 1)), for len dots and the last texel `last`.
 * Counted as the whole part of a sum in 32.32 that starts at the second term and grows by the
 * first's factor, both worked out with quad_recip and so a little over: by at most cw units of
 * 2^-32 a step, 2^-13 over a whole line (cw up to 504, 1,000 steps), less than the 1 / d (d up
 * to 2,000) that separates a value from the next whole number above it; and never under.
 * flip: the texture is read from the row's far end. eos >= 0: a line drawn by high speed
 * shrink, which reads every other texel, the even ones (eos 0) or the odd ones (1) of the row
 * as stored; the loops read a flipped row as cw - 1 - place, so the odd texels are then the
 * even places. */
void QuadTexStepSet(QuadTexStep *s, int major, int cw, int flip, int eos)
{
   const int len = major + 1;
   int last = cw > 0 ? cw - 1 : 0;
   int rev;

   if (!quad_recip[1])
   {
      int n;
      for (n = 1000; n > 0; n--)
         quad_recip[n] = (((u64)1 << 32) / (u32)n) + 1;
   }
   if (eos >= 0)
      last >>= 1;
   rev = flip && last > 0;
   s->major = major;
   s->bit = eos < 0 ? -1 : flip ? eos ^ 1 : eos;
   if (len <= last)
   {
      const u64 r = quad_recip[len];
      s->step = (u64)(last + 1) * r;
      s->start = ((u64)(last + 1 - rev) * r + 1) >> 1;
   }
   else if (len > 1)
   {
      const u64 r = quad_recip[len - 1];
      s->step = (u64)last * r;
      s->start = ((u64)(len - 2 + rev) * r + 1) >> 1;
   }
   else
      s->step = s->start = 0;
}

/* QuadWalk() for a textured line: tix[k] is point k's place in the texture row as the plot
 * loops count it (s: QuadTexStepSet() for this line's steps).
 * clipx >= 0: the places are wanted only of the points inside 0..clipx, 0..clipy (the system
 * clipping area: a line without end codes reads no texel outside it). They are then counted
 * only over the steps of the major axis that lie inside, with one step more before them, whose
 * added dot can lie inside: a long line that leaves the screen costs what it did untextured. */
int QuadWalkTex(u32 *pts, u16 *tix, int x1, int y1, int x2, int y2, const QuadTexStep *s, int clipx, int clipy)
{
   const int dx = x2 - x1, dy = y2 - y1;
   const int ax = dx >= 0 ? 1 : -1, ay = dy >= 0 ? 1 : -1;
   const int adx = abs(dx), ady = abs(dy), n = adx + ady + 1;
   const int xmajor = adx >= ady, major = xmajor ? adx : ady;
   const u32 ystep = (u32)ay << 16;
   const u64 step = s->step;
   int i0 = 0, i1 = major;   /* the steps (their points' major coordinates) to count for */
   int k = 0, x = x1, w = -major - 1, none = 0, kfirst = 0, klast = -1;
   u32 Y = (u32)y1 << 16;
   u64 acc = s->start;

   pts[n - 1] = ((u32)x2 & 0xFFFF) | ((u32)y2 << 16);
   if (clipx < 0 && s->bit < 0)
   {
      /* every point's place, and no high speed shrink: most lines */
      if (xmajor)
      {
         if (ax == ay)
            QuadWalkXPart(1, 1, pts, tix, major, &k, &x, &Y, &w, ax, ystep, adx, ady, &acc, step);
         else
            QuadWalkXPart(0, 1, pts, tix, major, &k, &x, &Y, &w, ax, ystep, adx, ady, &acc, step);
      }
      else if (ax == ay)
         QuadWalkYPart(1, 1, pts, tix, major, &k, &x, &Y, &w, ax, ystep, adx, ady, &acc, step);
      else
         QuadWalkYPart(0, 1, pts, tix, major, &k, &x, &Y, &w, ax, ystep, adx, ady, &acc, step);
      tix[n - 1] = (u16)(acc >> 32);
      return n;
   }
   if (clipx >= 0)
   {
      /* step i stands at c0 + i or c0 - i on the major axis */
      const int c0 = xmajor ? x1 : y1, up = xmajor ? ax > 0 : ay > 0, clip = xmajor ? clipx : clipy;
      i0 = up ? -c0 : c0 - clip;
      i1 = up ? clip - c0 : c0;
      i0 = i0 > 0 ? i0 - 1 : 0;
      if (i1 > major)
         i1 = major;
      if (i0 > i1)
      {
         /* no step inside */
         i0 = major;
         none = 1;
      }
   }
#define QUAD_WALK_PARTS(PART, SAME) \
   do { \
      if (i0 > 0) \
         PART(SAME, 0, pts, tix, i0, &k, &x, &Y, &w, ax, ystep, adx, ady, &acc, step); \
      if (!none) \
      { \
         const int part = (i1 < major ? i1 + 1 : major) - i0; \
         acc += step * (u32)i0; \
         kfirst = k; \
         PART(SAME, 1, pts, tix, part, &k, &x, &Y, &w, ax, ystep, adx, ady, &acc, step); \
         klast = k - 1; \
         if (i0 + part < major) \
            PART(SAME, 0, pts, tix, major - i0 - part, &k, &x, &Y, &w, ax, ystep, adx, ady, &acc, step); \
         else \
            tix[klast = n - 1] = (u16)(acc >> 32); \
      } \
   } while (0)
   if (xmajor)
   {
      if (ax == ay)
         QUAD_WALK_PARTS(QuadWalkXPart, 1);
      else
         QUAD_WALK_PARTS(QuadWalkXPart, 0);
   }
   else if (ax == ay)
      QUAD_WALK_PARTS(QuadWalkYPart, 1);
   else
      QUAD_WALK_PARTS(QuadWalkYPart, 0);
#undef QUAD_WALK_PARTS
   if (s->bit >= 0)
   {
      /* high speed shrink: the count was of every other texel */
      const int bit = s->bit;
      for (k = kfirst; k <= klast; k++)
         tix[k] = (tix[k] << 1) | bit;
   }
   return n;
}

/* vidsoftvdp1.c's QuadLeanRun() */
static INLINE __attribute__((always_inline)) void QuadRevRun(const QuadLine *Lp, int *k0p, int *k1p)
{
   const u32 *const pts = Lp->pts;
   const int n = Lp->n;
   int k0 = 0, k1 = n - 1;
   int xlo = 0, xhi = Lp->regs->systemclipX2;
   int ylo = Lp->row_lo, yhi = Lp->row_hi - 1;

   if (Lp->regs->systemclipY2 < yhi)
      yhi = Lp->regs->systemclipY2;
   if (ylo < 0)
      ylo = 0;
   if (Lp->user_clip == 1)
   {
      if (Lp->regs->userclipX1 > xlo) xlo = Lp->regs->userclipX1;
      if (Lp->regs->userclipX2 < xhi) xhi = Lp->regs->userclipX2;
      if (Lp->regs->userclipY1 > ylo) ylo = Lp->regs->userclipY1;
      if (Lp->regs->userclipY2 < yhi) yhi = Lp->regs->userclipY2;
   }
#define LEAN_IN(pt) ((s16)(pt) >= xlo && (s16)(pt) <= xhi && ((s32)(pt) >> 16) >= ylo && ((s32)(pt) >> 16) <= yhi)
   while (k0 < n && !LEAN_IN(pts[k0]))
      k0++;
   while (k1 >= k0 && !LEAN_IN(pts[k1]))
      k1--;
#undef LEAN_IN
   if (k0 > k1)
      k1 = k0 - 1;
   *k0p = k0;
   *k1p = k1;
}

/* QuadPlotCM1Gouraud(): CM1 Gouraud, the whole line inside the clip window */
static __attribute__((noinline)) QuadPen QuadRevCM1Gouraud(const QuadLine *Lp, QuadPen pen)
{
   const u32 *const pts = Lp->pts;
   u16 *const fb = Lp->fb;
   u8 *const stamp = Lp->stamp;
   const u32 gen = Lp->gen;
   const u8 *const ram = Lp->ram;
   const u32 rowaddr = Lp->rowaddr, colorlut = Lp->colorlut;
   const int SPD = Lp->SPD, width = Lp->width, row_lo = Lp->row_lo, row_hi = Lp->row_hi;
   const int flip = Lp->flip & 1, cwm1 = Lp->cw - 1;
   const u16 *const tix = Lp->tix;
   const int n = Lp->n;
   const u16 *const gt = Lp->gt;
   int cp = pen.cp, k;

   for (k = 0; k < n; k++)
   {
      const u32 pt = pts[k];
      const int px = (s16)pt, py = (s32)pt >> 16;
      int cs, pos;
      u32 idx, dots;

      cs = tix[k];
      pos = py * width + px;
      if (py < row_lo || py >= row_hi || pos >= 0x20000)
         continue;
      if (stamp[pos] == gen)
         continue;                                     /* a later line wrote it */
      idx = flip ? (u32)(cwm1 - cs) : (u32)cs;
      dots = ram[(rowaddr + (idx >> 1)) & 0x7FFFF];
      cp = (idx & 1) ? (dots & 0xF) : (dots >> 4);
      if (cp == 0 && !SPD)
         continue;                                     /* transparent */
      cp = T1ReadWord((u8 *)ram, (cp * 2 + colorlut) & 0x7FFFF);   /* drawn, 0 too */
      {
         const u32 g = gt[k];
         fb[pos] = COLOR(cp, QuadRevGouraud(cp & 0x001F, (int)(g & 0x1F)),
                      QuadRevGouraud((cp & 0x03e0) >> 5, (int)((g >> 5) & 0x1F)),
                      QuadRevGouraud((cp & 0x7c00) >> 10, (int)((g >> 10) & 0x1F)));
      }
      stamp[pos] = gen;
   }

   pen.cp = cp;
   pen.vis = 0xffff;
   return pen;
}

/* QuadPlotLeanBody(): CM0/CM1/CM4 replace, CM1 Gouraud */
static INLINE __attribute__((always_inline)) QuadPen QuadRevLeanBody(const int CM, const int DM, const QuadLine *Lp, QuadPen pen)
{
   const u32 *const pts = Lp->pts;
   u16 *const fb = Lp->fb;
   u8 *const stamp = Lp->stamp;
   const u32 gen = Lp->gen;
   const u8 *const ram = Lp->ram;
   const u32 rowaddr = Lp->rowaddr, colorlut = Lp->colorlut, colorbank = Lp->colorbank;
   const int SPD = Lp->SPD, width = Lp->width, n = Lp->n;
   const int flip = Lp->flip & 1, cwm1 = Lp->cw - 1;
   const u16 *const tix = Lp->tix, *const gt = Lp->gt;
   int cp = pen.cp, k, k0, k1, read = 0;

   (void)n;
   QuadRevRun(Lp, &k0, &k1);

   for (k = k0; k <= k1; k++)
   {
      u32 pt;
      int px, py;
      int cs, pos;
      u32 idx;

      pt = pts[k];
      px = (s16)pt;
      py = (s32)pt >> 16;
      cs = tix[k];
      pos = py * width + px;
      if (pos >= 0x20000)
         continue;
      read = 1;
      if (stamp[pos] == gen)
         continue;                                     /* a later line wrote it */
      idx = flip ? (u32)(cwm1 - cs) : (u32)cs;
      if (CM == 0 || CM == 1)
      {
         u32 dots = ram[(rowaddr + (idx >> 1)) & 0x7FFFF];
         cp = (idx & 1) ? (dots & 0xF) : (dots >> 4);
         if (cp == 0 && !SPD)
            continue;
         if (CM == 0)
            cp = (colorbank & 0xfff0) | cp;
         else
            cp = T1ReadWord((u8 *)ram, (cp * 2 + colorlut) & 0x7FFFF);   /* drawn, 0 too */
         if (CM == 0 && !(SPD || (cp & 0xf)))
            continue;
      }
      else /* CM == 4 */
      {
         cp = ram[(rowaddr + idx) & 0x7FFFF];
         if (cp == 0 && !SPD)
            continue;
         cp = (colorbank & 0xff00) | cp;
         if (!(SPD || (cp & 0xff)))
            continue;
      }
      if (DM == 0)
         fb[pos] = cp;
      else
      {
         const u32 g = gt[k];
         fb[pos] = COLOR(cp, QuadRevGouraud(cp & 0x001F, (int)(g & 0x1F)),
                      QuadRevGouraud((cp & 0x03e0) >> 5, (int)((g >> 5) & 0x1F)),
                      QuadRevGouraud((cp & 0x7c00) >> 10, (int)((g >> 10) & 0x1F)));
      }
      stamp[pos] = gen;
   }
   pen.cp = cp;
   if (read)
      pen.vis = CM == 0 ? 0xf : CM == 4 ? 0xff : 0xffff;
   return pen;
}

static __attribute__((noinline)) QuadPen QuadRevLeanCM0(const QuadLine *Lp, QuadPen pen) { return QuadRevLeanBody(0, 0, Lp, pen); }
static __attribute__((noinline)) QuadPen QuadRevLeanCM1(const QuadLine *Lp, QuadPen pen) { return QuadRevLeanBody(1, 0, Lp, pen); }
static __attribute__((noinline)) QuadPen QuadRevLeanCM4(const QuadLine *Lp, QuadPen pen) { return QuadRevLeanBody(4, 0, Lp, pen); }
static __attribute__((noinline)) QuadPen QuadRevLeanCM1G(const QuadLine *Lp, QuadPen pen) { return QuadRevLeanBody(1, 4, Lp, pen); }

/* QuadPlotLeanRGBPlain() without end codes: RGB textures, replace or Gouraud */
static INLINE __attribute__((always_inline)) QuadPen QuadRevRGBBody(const int DM, const QuadLine *Lp, QuadPen pen)
{
   const u32 *const pts = Lp->pts;
   u16 *const fb = Lp->fb;
   u8 *const stamp = Lp->stamp;
   const u32 gen = Lp->gen;
   const u8 *const ram = Lp->ram;
   const u32 rowaddr = Lp->rowaddr;
   const int SPD = Lp->SPD, width = Lp->width, n = Lp->n;
   const int flip = Lp->flip & 1, cwm1 = Lp->cw - 1;
   const u16 *const tix = Lp->tix, *const gt = Lp->gt;
   int cp = pen.cp, vis = pen.vis, k, k0, k1;

   (void)n;
   QuadRevRun(Lp, &k0, &k1);

   for (k = k0; k <= k1; k++)
   {
      const u32 pt = pts[k];
      const int px = (s16)pt, py = (s32)pt >> 16;
      int cs, pos;
      u32 idx;

      cs = tix[k];
      pos = py * width + px;
      if (pos >= 0x20000)
         continue;
      vis = 0xffff;
      if (stamp[pos] == gen)
         continue;                                     /* a later line wrote it */
      idx = flip ? (u32)(cwm1 - cs) : (u32)cs;
      cp = T1ReadWord((u8 *)ram, (rowaddr + 2 * idx) & 0x7FFFF);
      if (!(cp & 0x8000) && !SPD)
         cp = 0;
      if (SPD || cp)
      {
         if (DM == 0)
            fb[pos] = cp;
         else
         {
            const u32 g = gt[k];
            fb[pos] = COLOR(cp, QuadRevGouraud(cp & 0x001F, (int)(g & 0x1F)),
                      QuadRevGouraud((cp & 0x03e0) >> 5, (int)((g >> 5) & 0x1F)),
                      QuadRevGouraud((cp & 0x7c00) >> 10, (int)((g >> 10) & 0x1F)));
         }
         stamp[pos] = gen;
      }
   }
   pen.cp = cp;
   pen.vis = vis;
   return pen;
}

static __attribute__((noinline)) QuadPen QuadRevRGB(const QuadLine *Lp, QuadPen pen) { return QuadRevRGBBody(0, Lp, pen); }
static __attribute__((noinline)) QuadPen QuadRevRGBG(const QuadLine *Lp, QuadPen pen) { return QuadRevRGBBody(4, Lp, pen); }

/* QuadRevLeanBody(1, 0, ...) for Sega Rally's lines (16-colour textures
 * through a colour table, replace), with what the general copy keeps in
 * registers cut down so the loop doesn't spill: the flip and SPD are
 * constants of a copy, the texel row and the colour table are pointers (the
 * caller checked that neither wraps at the end of VDP1 RAM, and that the row
 * has a texel: a flipped row 0 texels wide is read at -1), every point of
 * the run is inside the framebuffer (quad_rev_inbuf). The same pixels and
 * stamps as QuadRevLeanBody(1, 0, ...). */
static INLINE __attribute__((always_inline)) QuadPen QuadRevCM1Body(const int FLIP, const int SPD, const QuadLine *Lp,
                                                                    QuadPen pen)
{
   const u32 *const pts = Lp->pts;
   u16 *const fb = Lp->fb;
   u8 *const stamp = Lp->stamp;
   const u32 gen = Lp->gen;
   const u8 *const row = Lp->ram + Lp->rowaddr;
   const u8 *const lut = Lp->ram + Lp->colorlut;
   const int width = Lp->width, cwm1 = Lp->cw - 1;
   const u16 *const tix = Lp->tix;
   const u32 *p, *pend;
   int k0, k1;

   QuadRevRun(Lp, &k0, &k1);
   if (k1 < k0)
      return pen;
   pend = pts + k1 + 1;
   for (p = pts + k0; p < pend; p++)
   {
      const u32 pt = *p;
      const int pos = ((s32)pt >> 16) * width + (s16)pt;
      int cs;
      u32 idx, dots, t, c;

      cs = tix[p - pts];
      if (stamp[pos] == gen)
         continue;                                     /* a later line wrote it */
      idx = FLIP ? (u32)(cwm1 - cs) : (u32)cs;
      dots = row[idx >> 1];
      t = (idx & 1) ? (dots & 0xF) : (dots >> 4);
      if (!SPD && t == 0)
         continue;
      c = __builtin_bswap16(*(const u16 *)(lut + 2 * t));   /* drawn, 0 too */
      fb[pos] = c;
      stamp[pos] = gen;
   }
   pen.vis = 0xffff;   /* the run's points were read (the texel left behind isn't used again) */
   return pen;
}

static __attribute__((noinline)) QuadPen QuadRevCM1F0S0(const QuadLine *Lp, QuadPen pen) { return QuadRevCM1Body(0, 0, Lp, pen); }
static __attribute__((noinline)) QuadPen QuadRevCM1F1S0(const QuadLine *Lp, QuadPen pen) { return QuadRevCM1Body(1, 0, Lp, pen); }
static __attribute__((noinline)) QuadPen QuadRevCM1F0S1(const QuadLine *Lp, QuadPen pen) { return QuadRevCM1Body(0, 1, Lp, pen); }
static __attribute__((noinline)) QuadPen QuadRevCM1F1S1(const QuadLine *Lp, QuadPen pen) { return QuadRevCM1Body(1, 1, Lp, pen); }

/* A line of a quad QuadRevMode() accepted: the loop DrawLineQuad() would
 * take, with the stamps */
static QuadPen QuadRevPlot(const QuadLine *Lp, QuadPen pen, int inbuf)
{
   switch (Lp->colormode * 8 + Lp->drawmode)
   {
   case 0 * 8 + 0: return QuadRevLeanCM0(Lp, pen);
   case 1 * 8 + 0:
      if (inbuf && Lp->cw > 0 &&
          Lp->rowaddr + ((u32)Lp->cw >> 1) <= 0x80000 && Lp->colorlut + 32 <= 0x80000)
      {
         if (Lp->flip & 1)
            return Lp->SPD ? QuadRevCM1F1S1(Lp, pen) : QuadRevCM1F1S0(Lp, pen);
         return Lp->SPD ? QuadRevCM1F0S1(Lp, pen) : QuadRevCM1F0S0(Lp, pen);
      }
      return QuadRevLeanCM1(Lp, pen);
   case 1 * 8 + 4: return Lp->noclip ? QuadRevCM1Gouraud(Lp, pen) : QuadRevLeanCM1G(Lp, pen);
   case 4 * 8 + 0: return QuadRevLeanCM4(Lp, pen);
   case 5 * 8 + 0: return QuadRevRGB(Lp, pen);
   default:        return QuadRevRGBG(Lp, pen);
   }
}

/* DrawLineQuad(), for a line of a quad QuadRevStart() accepted: the line's
 * own values (the points are in DrawLineQuad()'s buffer), the pen
 * (vidsoftvdp1.c's currentPixel, currentPixelIsVisible) in and
 * out as there */
void QuadRevLine(int tid, int n, u32 rowaddr, int noclip, const u16 *gt)
{
   QuadLine *L = &quad_rev_line[tid];
   QuadPen pen;
   pen.cp = currentPixel;
   pen.vis = currentPixelIsVisible;
   L->n = n; L->rowaddr = rowaddr; L->noclip = noclip;
   L->gt = gt;
   pen = QuadRevPlot(L, pen, quad_rev_inbuf[tid]);
   currentPixel = pen.cp;
   currentPixelIsVisible = pen.vis;
}
