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

/*! \file vidsoftquad.h
    \brief The per-line state of the software renderer's VDP1 quad plotting
    (vidsoftvdp1.c) and the last-line-first plot loops in vidsoftquad.c.
*/

#ifndef VIDSOFTQUAD_H
#define VIDSOFTQUAD_H

#include "vdp1.h"

/* per-line values for QuadPlotPoints(), passed by value so they stay in
 * registers */
typedef struct {
   const u32 *pts;
   const u16 *tix;   /* each point's place in its texture row (QuadWalkTex) */
   u16 *fb;
   u8 *fb8;
   u8 *ram;
   Vdp1 *regs;
   vdp1cmd_struct *cmd;
   u32 rowaddr, colorbank, colorlut;
   int colormode, drawmode, flip, SPD, endcodes, isTextured, untexturedColor;
   int eclimit;      /* the end codes that end a line: 2, or never under high speed shrink */
   int mesh, msbon, dil_skip, cw, interlace, width, noclip, n, user_clip;
   int row_lo, row_hi;
   const u16 *gt;    /* each point's Gouraud levels (Vdp1ShadeLine), or NULL */
   u8 *stamp;   /* last-line-first quads (vidsoftquad.c only): the pixels later lines wrote */
   u32 gen;     /* the value of stamp[] that marks them */
} QuadLine;

typedef struct {
   int cp, vis;
} QuadPen;

/* the pen of vidsoftvdp1.c's VDP1 drawing threads (thread-local there) */
typedef struct _COLOR_PARAMS
{
   double r,g,b;
} COLOR_PARAMS;
#if defined(__GNUC__) || defined(__clang__)
#define VDP1_TLS __thread __attribute__((tls_model("initial-exec")))
#else
#define VDP1_TLS
#endif
extern VDP1_TLS COLOR_PARAMS leftColumnColor;
extern VDP1_TLS int currentPixel;
extern VDP1_TLS int currentPixelIsVisible;

/* How the chip steps through a texture's `last` + 1 texels (or rows) over `len` dots (or lines):
   by dot j it has passed (a j + b) / d of them, whole. More texels than dots: each dot takes the
   texel its middle falls on; fewer: the first and last texels sit on the first and last dots.
   rev: read from the far end (a flipped texture), which moves the ties the other way. */
static INLINE void Vdp1TexelRule(int len, int last, int rev, int *a, int *b, int *d)
{
   rev = rev && last > 0;
   if (len <= last)
   {
      *a = 2 * (last + 1); *b = last + 1 - rev; *d = 2 * len;
   }
   else if (len > 1)
   {
      *a = 2 * last; *b = len - 2 + rev; *d = 2 * (len - 1);
   }
   else
   {
      *a = 0; *b = 0; *d = 1;
   }
}

/* vidsoftquad.c */
int QuadRevStart(int tid, const vdp1cmd_struct *cmd, Vdp1 *regs, u8 *ram, u8 *fb, int fb8, int dil_skip, int cw,
                 int interlace, int width, int row_lo, int row_hi, int miny, int maxy, const u32 *pts,
                 const u16 *tix);
int QuadWalk(u32 *pts, int x1, int y1, int x2, int y2);
/* A textured line's count of texels passed, for QuadWalkTex(): the same for every line of a
   quad with as many steps along its major axis (QuadTexStepSet) */
typedef struct {
   int major;       /* the steps it was worked out for; -1: none yet */
   int bit;         /* high speed shrink: the bit of the texels it reads, or -1 without it */
   u64 start, step;
} QuadTexStep;
void QuadTexStepSet(QuadTexStep *s, int major, int cw, int flip, int eos);
int QuadWalkTex(u32 *pts, u16 *tix, int x1, int y1, int x2, int y2, const QuadTexStep *s, int clipx, int clipy);
void QuadRevLine(int tid, int n, u32 rowaddr, int noclip, const u16 *gt);
/* The chip's Gouraud levels, packed as in the Gouraud table: of an edge at each of its n steps, of a
   line at each point of its walk */
void Vdp1ShadeEdge(u16 *out, int n, u16 g0, u16 g1);
int Vdp1ShadeLine(u16 *out, int x1, int y1, int x2, int y2, int greedy, u16 g0, u16 g1);

#endif
