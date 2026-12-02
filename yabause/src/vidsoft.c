/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  Copyright 2003-2004 Guillaume Duhamel
    Copyright 2004-2008 Theo Berkau
    Copyright 2006 Fabien Coulon
    Copyright 2015 R. Danbrook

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

/*! \file vidsoft.c
    \brief Software video renderer interface.
*/

#include "vidsoft.h"
#include "vidsoftquad.h"
#include "yabprof.h"
#include "vidshared.h"
#include "debug.h"
#include "vdp2.h"
#include "titan/titan.h"
#include "vidsoftkeep.h"
#include "vidsoftpriv.h"

extern Vdp2 vidsoft_render_regs;   /* the registers a picture is drawn with: see VIDSoftVdp2DrawStart */

#include "yui.h"
#include "threads.h"
#include "yabause.h"
#include <limits.h>
#include <time.h>

#include <stdlib.h>
#include <limits.h>

pixel_t *dispbuffer=NULL;
u8 *vdp1framebuffer[2]= { NULL, NULL };
u8 *vdp1frontframebuffer;
u8 *vdp1backframebuffer;
/* Exact skip (vdp2.c, where both are defined: this file sits at GCC's inlining
   limit). Bumped when the shown sprite picture may change: a frame change or
   a new framebuffer mode (how the buffer is read); a deferred draw into the
   shown buffer counts in vdp1_st_run. */
extern u32 vidsoft_vdp1_front_gen;
/* the field whose picture is on screen: drawn, or skipped as unchanged */
extern u32 vdp2_picture_frame;
u8 sprite_window_mask[704 * 512];

int vdp2width;
int rbg0width = 0;
int vdp2height;

int vdp2_x_hires = 0;
int vdp2_interlace = 0;
int rbg0height = 0;
int vidsoft_num_layer_threads = 0;

/* Bring a render thread's copy of VDP1 or VDP2 RAM up to date: only the
 * 4 KB pages written since the last copy (all VRAM writes go through the
 * Vdp1Ram/Vdp2Ram write handlers, which mark them; init and state loads
 * mark everything). Games change a few pages a frame, so this replaces two
 * 512 KB copies per drawn frame on the emulation thread. YAB_SNAPSHOT_VERIFY=1
 * compares the whole copy afterwards and reports pages that differ. */
static int snapshot_verify = -1;
static unsigned long snapshot_mismatches;

void VidsoftSyncRamCopy(u8 *dst, const u8 *src, u32 *dirty, const char *what)
{
   int w;
   for (w = 0; w < 4; w++)
   {
      u32 bits = dirty[w];
      dirty[w] = 0;
      while (bits)
      {
         int first = __builtin_ctz(bits), n = 0;
         while (first + n < 32 && (bits >> (first + n)) & 1)
            n++;
         memcpy(dst + ((w * 32 + first) << 12), src + ((w * 32 + first) << 12), (size_t)n << 12);
         bits &= ~(n == 32 ? 0xFFFFFFFFu : ((1u << n) - 1) << first);
      }
   }
   if (snapshot_verify < 0)
      snapshot_verify = getenv("YAB_SNAPSHOT_VERIFY") && getenv("YAB_SNAPSHOT_VERIFY")[0] == '1';
   if (snapshot_verify)
   {
      int page, bad = 0, firstbad = -1;
      for (page = 0; page < 128; page++)
         if (memcmp(dst + (page << 12), src + (page << 12), 4096))
         {
            if (firstbad < 0) firstbad = page;
            bad++;
         }
      if (bad)
      {
         snapshot_mismatches += bad;
         fprintf(stderr, "snapshot verify: %s copy stale in %d pages (first %d), %lu so far\n", what, bad, firstbad, snapshot_mismatches);
         memcpy(dst, src, 0x80000);
      }
   }
}
/* Rotation screens whose coefficient table holds line colour data and is
   read per dot (Panzer Dragoon's sea haze): take the line colour per pixel,
   as the hardware does, instead of once per line. Core option. */
int vidsoft_rotation_dot_linecolor = 1;
int bad_cycle_setting[6] = { 0 };

/* Vdp2ColorRamGetColorCM() for every address, built once per drawn frame
 * from the colour RAM the layers draw from (the threads' snapshot, or the
 * live one when there are no layer threads). The colour depends
 * only on addr & 0x7FF in modes 0/1 and addr & 0x3FF in mode 2, so
 * vidsoft_pal[addr & vidsoft_pal_mask] is the same colour, without decoding
 * RGB555 per pixel. Used only while the colour mode and colour RAM are the
 * ones it was built from. */
static u32 vidsoft_pal[2048];
static u32 vidsoft_pal_mask;
static int vidsoft_pal_mode = -1;
static const u8 *vidsoft_pal_src;

void VidsoftBuildPalette(u8 *color_ram)
{
   const int mode = Vdp2Internal.ColorMode;
   const int n = mode == 2 ? 1024 : 2048;
   int i;

   vidsoft_pal_mode = -1;
   if (mode > 2)
      return;
   for (i = 0; i < n; i++)
      vidsoft_pal[i] = Vdp2ColorRamGetColorCM(mode, i, color_ram);
   vidsoft_pal_mask = n - 1;
   vidsoft_pal_src = color_ram;
   vidsoft_pal_mode = mode;
}

//////////////////////////////////////////////////////////////////////////////

static INLINE void Vdp2PatternAddr(vdp2draw_struct *info, Vdp2* regs, u8* ram)
{
   switch(info->patterndatasize)
   {
      case 1:
      {
         u16 tmp = T1ReadWord(ram, info->addr);         

         info->addr += 2;
         info->specialfunction = (info->supplementdata >> 9) & 0x1;
         info->specialcolorfunction = (info->supplementdata >> 8) & 0x1;

         switch(info->colornumber)
         {
            case 0: // in 16 colors
               info->paladdr = ((tmp & 0xF000) >> 8) | ((info->supplementdata & 0xE0) << 3);
               break;
            default: // not in 16 colors
               info->paladdr = (tmp & 0x7000) >> 4;
               break;
         }

         switch(info->auxmode)
         {
            case 0:
               info->flipfunction = (tmp & 0xC00) >> 10;

               switch(info->patternwh)
               {
                  case 1:
                     info->charaddr = (tmp & 0x3FF) | ((info->supplementdata & 0x1F) << 10);
                     break;
                  case 2:
                     info->charaddr = ((tmp & 0x3FF) << 2) | (info->supplementdata & 0x3) | ((info->supplementdata & 0x1C) << 10);
                     break;
               }
               break;
            case 1:
               info->flipfunction = 0;

               switch(info->patternwh)
               {
                  case 1:
                     info->charaddr = (tmp & 0xFFF) | ((info->supplementdata & 0x1C) << 10);
                     break;
                  case 2:
                     info->charaddr = ((tmp & 0xFFF) << 2) | (info->supplementdata & 0x3) | ((info->supplementdata & 0x10) << 10);
                     break;
               }
               break;
         }

         break;
      }
      case 2: {
         u16 tmp1 = T1ReadWord(ram, info->addr);
         u16 tmp2 = T1ReadWord(ram, info->addr+2);
         info->addr += 4;
         info->charaddr = tmp2 & 0x7FFF;
         info->flipfunction = (tmp1 & 0xC000) >> 14;
         switch(info->colornumber) {
            case 0:
               info->paladdr = (tmp1 & 0x7F) << 4;
               break;
            default:
               info->paladdr = ((tmp1 & 0x70) << 4);
               break;
         }
         info->specialfunction = (tmp1 & 0x2000) >> 13;
         info->specialcolorfunction = (tmp1 & 0x1000) >> 12;
         break;
      }
   }

   if (!(regs->VRSIZE & 0x8000))
      info->charaddr &= 0x3FFF;

   info->charaddr *= 0x20; // selon Runik
   if (info->specialprimode == 1) {
      info->priority = (info->priority & 0xE) | (info->specialfunction & 1);
   }
}

/* The picture's colour offsets are added after colour calculation, by the compositor: the layers
   leave their dots without them (TitanOffsetAfterCalc). */
int vidsoft_ofs_late;

//////////////////////////////////////////////////////////////////////////////

static INLINE int Vdp2FetchPixelCN(int colornumber, int colormode, vdp2draw_struct *info, int x, int y, u32 *color, u32 *dot, u8 * ram, int charaddr, int paladdr, u8* vdp2_color_ram)
{
   switch(colornumber)
   {
      case 0: // 4 BPP
         *dot = T1ReadByte(ram, ((charaddr + ((y * info->cellw) + x) / 2) & 0x7FFFF));
         if (!(x & 0x1)) *dot >>= 4;
         if (!(*dot & 0xF) && info->transparencyenable) return 0;
         else
         {
            *color = Vdp2ColorRamGetColorCM(colormode, info->coloroffset + (paladdr | (*dot & 0xF)),vdp2_color_ram);
            return 1;
         }
      case 1: // 8 BPP
         *dot = T1ReadByte(ram, ((charaddr + (y * info->cellw) + x) & 0x7FFFF));
         if (!(*dot & 0xFF) && info->transparencyenable) return 0;
         else
         {
            *color = Vdp2ColorRamGetColorCM(colormode, info->coloroffset + (paladdr | (*dot & 0xFF)), vdp2_color_ram);
            return 1;
         }
      case 2: // 16 BPP(palette)
         *dot = T1ReadWord(ram, ((charaddr + ((y * info->cellw) + x) * 2) & 0x7FFFF));
         /* the 11 bits that index the palette decide: the word's others are not read */
         if (!(*dot & 0x7FF) && info->transparencyenable) return 0;
         else
         {
            *color = Vdp2ColorRamGetColorCM(colormode, info->coloroffset + *dot, vdp2_color_ram);
            return 1;
         }
      case 3: // 16 BPP(RGB)      
         *dot = T1ReadWord(ram, ((charaddr + ((y * info->cellw) + x) * 2) & 0x7FFFF));
         if (!(*dot & 0x8000) && info->transparencyenable) return 0;
         else
         {
            *color = COLSAT2YAB16(0, *dot);
            return 1;
         }
      case 4: // 32 BPP
         *dot = T1ReadLong(ram, ((charaddr + ((y * info->cellw) + x) * 4) & 0x7FFFF));
         if (!(*dot & 0x80000000) && info->transparencyenable) return 0;
         else
         {
            *color = COLSAT2YAB32(0, *dot);
            return 1;
         }
      default:
         return 0;
   }
}

static INLINE int Vdp2FetchPixel(vdp2draw_struct *info, int x, int y, u32 *color, u32 *dot, u8 * ram, int charaddr, int paladdr, u8* vdp2_color_ram)
{
   return Vdp2FetchPixelCN(info->colornumber, Vdp2Internal.ColorMode, info, x, y, color, dot, ram, charaddr, paladdr, vdp2_color_ram);
}

//////////////////////////////////////////////////////////////////////////////

int TestSpriteWindow(int wctl, int x, int y)
{
   int mask;
   int addr = (y*vdp2width) + x;

   if (addr >= (704 * 512))
      return 0;

   mask = sprite_window_mask[addr];

   if (wctl & 0x20)//sprite window enabled on layer
   {
      if (wctl & 0x10)//inside or outside
      {
         if (mask == 0)
            return 0;
      }
      else
      {
         if (mask)
            return 0;
      }

      return 1;
   }
   return 3;
}

//////////////////////////////////////////////////////////////////////////////

int WindowLogic(int wctl, int w0, int w1)
{
   if (((wctl & 0x80) == 0x80))
      /* AND logic, returns 0 only if both the windows are active */
      return w0 || w1;
   else
      /* OR logic, returns 0 if one of the windows is active */
      return w0 && w1;
}

//////////////////////////////////////////////////////////////////////////////

/* TestBothWindow(wctl, clip, x, y) for x = 0..width-1 of line y, into out[].
 * Without the sprite window the result depends on x only through
 * comparisons with the windows' xstart/xend, so it is constant between
 * those points: evaluate it once per run. */
void VidsoftWindowLine(int wctl, clipping_struct *clip, int y, int width, u8 *out)
{
   int bp[6], n = 0, k, j;
   bp[n++] = 0;
   if (wctl & 0x2) { bp[n++] = clip[0].xstart; bp[n++] = clip[0].xend + 1; }
   if (wctl & 0x8) { bp[n++] = clip[1].xstart; bp[n++] = clip[1].xend + 1; }
   for (k = 1; k < n; k++)          /* sort */
      for (j = k; j > 0 && bp[j - 1] > bp[j]; j--)
      {
         int t = bp[j]; bp[j] = bp[j - 1]; bp[j - 1] = t;
      }
   for (k = 0; k < n; k++)
   {
      int a = bp[k] < 0 ? 0 : bp[k];
      int b = k + 1 < n ? bp[k + 1] : width;
      if (b > width) b = width;
      if (a < b)
         memset(out + a, TestBothWindow(wctl, clip, a, y) ? 1 : 0, b - a);
   }
}

/* The same as a lookup table when it can be one: NULL when the sprite
 * window takes part (its test reads a per-pixel mask), so callers fall back
 * to TestBothWindow() per pixel */
static const u8 *VidsoftWinTable(int wctl, clipping_struct *clip, int y, int width, u8 *buf)
{
   if (wctl & 0x20)
      return NULL;
   VidsoftWindowLine(wctl, clip, y, width, buf);
   return buf;
}
/* With no window enabled the answer is fixed: tested here, so it stays free
 * per pixel even where the compiler doesn't inline TestBothWindow() (an
 * out-of-line call per pixel made Sega Rally's RBG0, which has no window,
 * 7% slower) */
#define WIN_AT(tab, wctl, clip, x, y) ((tab) ? (tab)[x] : ((wctl) & 0x2a) == 0 ? !((wctl) & 0x80) : TestBothWindow(wctl, clip, x, y))
/* Their buffers, one pair per Titan layer (a layer is drawn by one thread
 * at a time). Not on the stack: 2 KB more locals in the big drawing
 * functions are best avoided. */
/* The drawing slot of this thread: 0 for the emulation thread and the layer
   threads (each draws layers of its own), 1-3 for the band workers, which
   draw a layer on several threads at once. Per-layer scratch buffers are per
   slot (large thread-local arrays would not fit the static TLS block a
   dlopened core's initial-exec variables need). */
VDP1_TLS int vidsoft_slot;
static u8 vidsoft_win_buf[4][6][2][1024];

//////////////////////////////////////////////////////////////////////////////

static INLINE void GeneratePlaneAddrTable(vdp2draw_struct *info, u32 *planetbl, void FASTCALL (* PlaneAddr)(void *, int, Vdp2* ), Vdp2* regs)
{
   int i;

   for (i = 0; i < (info->mapwh*info->mapwh); i++)
   {
      PlaneAddr(info, i, regs);
      planetbl[i] = info->addr;
   }
}

//////////////////////////////////////////////////////////////////////////////

/* Not inlined: its callers reach it once a cell at most, and this file is at the compiler's
   limit of inlining, where a copy more of it takes the per-dot window test out of a rotation
   line's loop */
static __attribute__((noinline)) void FASTCALL Vdp2MapCalcXY(vdp2draw_struct *info, int *x, int *y,
                                 screeninfo_struct *sinfo, Vdp2* regs, u8 * ram)
{
   int planenum;
   int flipfunction;
   const int pagesize_bits=info->pagewh_bits*2;
   const int cellwh=(2 + info->patternwh);

   const int check = ((y[0] >> cellwh) << 16) | (x[0] >> cellwh);
   if(check != sinfo->oldcellcheck || info->tilesrc != sinfo)
   {
      info->tilesrc = sinfo;
      sinfo->oldcellx = x[0] >> cellwh;
      sinfo->oldcelly = y[0] >> cellwh;
	  sinfo->oldcellcheck = (sinfo->oldcelly << 16) | sinfo->oldcellx;

      // Calculate which plane we're dealing with
      planenum = ((y[0] >> sinfo->planepixelheight_bits) * info->mapwh) + (x[0] >> sinfo->planepixelwidth_bits);
      x[0] = (x[0] & sinfo->planepixelwidth_mask);
      y[0] = (y[0] & sinfo->planepixelheight_mask);

      // Fetch and decode pattern name data
      info->addr = sinfo->planetbl[planenum];

      // Figure out which page it's on(if plane size is not 1x1)
      info->addr += ((  ((y[0] >> sinfo->pagepixelwh_bits) << pagesize_bits) << info->planew_bits) +
                     (   (x[0] >> sinfo->pagepixelwh_bits) << pagesize_bits) +
                     (((y[0] & sinfo->pagepixelwh_mask) >> cellwh) << info->pagewh_bits) +
                     ((x[0] & sinfo->pagepixelwh_mask) >> cellwh)) << (info->patterndatasize_bits+1);

      Vdp2PatternAddr(info, regs, ram); // Heh, this could be optimized
   }

   flipfunction = info->flipfunction;

   // Figure out which pixel in the tile we want
   if (info->patternwh == 1)
   {
      x[0] &= 8-1;
      y[0] &= 8-1;

	  switch(flipfunction & 0x3)
	  {
	  case 0: //none
		  break;
	  case 1: //horizontal flip
		  x[0] = 8 - 1 - x[0];
		  break;
	  case 2: // vertical flip
         y[0] = 8 - 1 - y[0];
		 break;
	  case 3: //flip both
         x[0] = 8 - 1 - x[0];
		 y[0] = 8 - 1 - y[0];
		 break;
	  }
   }
   else
   {
      if (flipfunction)
      {
         y[0] &= 16 - 1;
         if (flipfunction & 0x2)
         {
            if (!(y[0] & 8))
               y[0] = 8 - 1 - y[0] + 16;
            else
               y[0] = 16 - 1 - y[0];
         }
         else if (y[0] & 8)
            y[0] += 8;

         if (flipfunction & 0x1)
         {
            if (!(x[0] & 8))
               y[0] += 8;

            x[0] &= 8-1;
            x[0] = 8 - 1 - x[0];
         }
         else if (x[0] & 8)
         {
            y[0] += 8;
            x[0] &= 8-1;
         }
         else
            x[0] &= 8-1;
      }
      else
      {
         y[0] &= 16 - 1;

         if (y[0] & 8)
            y[0] += 8;
         if (x[0] & 8)
            y[0] += 8;
         x[0] &= 8-1;
      }
   }
}

/* Vdp2MapCalcXY() for the fast path of Vdp2DrawScroll(), inlined into its
 * per-format line loops. */
static INLINE __attribute__((always_inline)) void Vdp2MapCalcXYFast(vdp2draw_struct *info, int *x, int *y,
                                 screeninfo_struct *sinfo, Vdp2* regs, u8 * ram)
{
   int planenum;
   int flipfunction;
   const int pagesize_bits=info->pagewh_bits*2;
   const int cellwh=(2 + info->patternwh);

   const int check = ((y[0] >> cellwh) << 16) | (x[0] >> cellwh);
   if(check != sinfo->oldcellcheck || info->tilesrc != sinfo)
   {
      info->tilesrc = sinfo;
      sinfo->oldcellx = x[0] >> cellwh;
      sinfo->oldcelly = y[0] >> cellwh;
	  sinfo->oldcellcheck = (sinfo->oldcelly << 16) | sinfo->oldcellx;

      // Calculate which plane we're dealing with
      planenum = ((y[0] >> sinfo->planepixelheight_bits) * info->mapwh) + (x[0] >> sinfo->planepixelwidth_bits);
      x[0] = (x[0] & sinfo->planepixelwidth_mask);
      y[0] = (y[0] & sinfo->planepixelheight_mask);

      // Fetch and decode pattern name data
      info->addr = sinfo->planetbl[planenum];

      // Figure out which page it's on(if plane size is not 1x1)
      info->addr += ((  ((y[0] >> sinfo->pagepixelwh_bits) << pagesize_bits) << info->planew_bits) +
                     (   (x[0] >> sinfo->pagepixelwh_bits) << pagesize_bits) +
                     (((y[0] & sinfo->pagepixelwh_mask) >> cellwh) << info->pagewh_bits) +
                     ((x[0] & sinfo->pagepixelwh_mask) >> cellwh)) << (info->patterndatasize_bits+1);

      Vdp2PatternAddr(info, regs, ram); // Heh, this could be optimized

   }

   flipfunction = info->flipfunction;

   // Figure out which pixel in the tile we want
   if (info->patternwh == 1)
   {
      x[0] &= 8-1;
      y[0] &= 8-1;

	  switch(flipfunction & 0x3)
	  {
	  case 0: //none
		  break;
	  case 1: //horizontal flip
		  x[0] = 8 - 1 - x[0];
		  break;
	  case 2: // vertical flip
         y[0] = 8 - 1 - y[0];
		 break;
	  case 3: //flip both
         x[0] = 8 - 1 - x[0];
		 y[0] = 8 - 1 - y[0];
		 break;
	  }
   }
   else
   {
      if (flipfunction)
      {
         y[0] &= 16 - 1;
         if (flipfunction & 0x2)
         {
            if (!(y[0] & 8))
               y[0] = 8 - 1 - y[0] + 16;
            else
               y[0] = 16 - 1 - y[0];
         }
         else if (y[0] & 8)
            y[0] += 8;

         if (flipfunction & 0x1)
         {
            if (!(x[0] & 8))
               y[0] += 8;

            x[0] &= 8-1;
            x[0] = 8 - 1 - x[0];
         }
         else if (x[0] & 8)
         {
            y[0] += 8;
            x[0] &= 8-1;
         }
         else
            x[0] &= 8-1;
      }
      else
      {
         y[0] &= 16 - 1;

         if (y[0] & 8)
            y[0] += 8;
         if (x[0] & 8)
            y[0] += 8;
         x[0] &= 8-1;
      }
   }
}

/* Screen-over mode 1, a dot outside the display area: the cell the screen-over pattern name
   register names, repeated. Its pattern name is decoded as the tile lookup's current cell,
   under a key no cell of the map has, and x and y are left inside it: the lookup that
   follows takes the dot from it and looks no cell up. */
static __attribute__((noinline)) void Vdp2RotOverCell(vdp2draw_struct *info, const vdp2rotationparameterfp_struct *p,
                                                      screeninfo_struct *sinfo, Vdp2 *regs, int *x, int *y)
{
   const int cellwh = 2 + info->patternwh;
   if (sinfo->oldcellcheck != 0x40000000 || info->tilesrc != sinfo)
   {
      u8 pn[4] = { (u8)(p->overpn >> 8), (u8)p->overpn, 0, 0 };
      info->addr = 0;
      Vdp2PatternAddr(info, regs, pn);
      sinfo->oldcellcheck = 0x40000000;
      info->tilesrc = sinfo;
   }
   *x &= (1 << cellwh) - 1;
   *y = (*y & ((1 << cellwh) - 1)) | (0x4000 << cellwh);
}

/* A rotation screen's dot at (x, y) against its display area, by the screen-over mode:
   0 the area repeats; 1 outside it one cell repeats (Vdp2RotOverCell; a bitmap repeats);
   2 nothing outside it; 3 nothing outside 512x512. Returns 0 where there is no dot. */
static INLINE int Vdp2RotArea(vdp2draw_struct *info, const vdp2rotationparameterfp_struct *p,
                              screeninfo_struct *sinfo, Vdp2 *regs, int *x, int *y)
{
   switch (p->screenover)
   {
      case 1:
         if (!info->isbitmap && ((*x > sinfo->xmask) || (*y > sinfo->ymask)))
         {
            Vdp2RotOverCell(info, p, sinfo, regs, x, y);
            return 1;
         }
         /* fall through */
      case 0:
         *x &= sinfo->xmask;
         *y &= sinfo->ymask;
         return 1;
      case 2:
         return !((*x > sinfo->xmask) || (*y > sinfo->ymask));
      default:
         return !((*x > 511) || (*y > 511));
   }
}

//////////////////////////////////////////////////////////////////////////////

static INLINE void SetupScreenVars(vdp2draw_struct *info, screeninfo_struct *sinfo, void FASTCALL (* PlaneAddr)(void *, int, Vdp2*), Vdp2* regs)
{
   if (!info->isbitmap)
   {
      sinfo->pagepixelwh=64*8;
	  sinfo->pagepixelwh_bits = 9;
	  sinfo->pagepixelwh_mask = 511;

      sinfo->planepixelwidth=info->planew*sinfo->pagepixelwh;
	  sinfo->planepixelwidth_bits = 8+info->planew;
	  sinfo->planepixelwidth_mask = (1<<(sinfo->planepixelwidth_bits))-1;

      sinfo->planepixelheight=info->planeh*sinfo->pagepixelwh;
	  sinfo->planepixelheight_bits = 8+info->planeh;
	  sinfo->planepixelheight_mask = (1<<(sinfo->planepixelheight_bits))-1;

      sinfo->screenwidth=info->mapwh*sinfo->planepixelwidth;
      sinfo->screenheight=info->mapwh*sinfo->planepixelheight;
      sinfo->oldcellx=-1;
      sinfo->oldcelly=-1;
      sinfo->oldcellcheck=-1;
      info->tilesrc = NULL;
      sinfo->xmask = sinfo->screenwidth-1;
      sinfo->ymask = sinfo->screenheight-1;
      GeneratePlaneAddrTable(info, sinfo->planetbl, PlaneAddr, regs);
   }
   else
   {
      sinfo->pagepixelwh = 0;
	  sinfo->pagepixelwh_bits = 0;
	  sinfo->pagepixelwh_mask = 0;
      sinfo->planepixelwidth=0;
	  sinfo->planepixelwidth_bits=0;
	  sinfo->planepixelwidth_mask=0;
      sinfo->planepixelheight=0;
	  sinfo->planepixelheight_bits=0;
	  sinfo->planepixelheight_mask=0;
      sinfo->screenwidth=0;
      sinfo->screenheight=0;
      sinfo->oldcellx=0;
      sinfo->oldcelly=0;
      sinfo->oldcellcheck=0;
      sinfo->xmask = info->cellw-1;
      sinfo->ymask = info->cellh-1;
   }
}

/* Does a rotation screen that is not turned stay inside its display area (512x512 in
   screen-over mode 3) over the whole picture? Its edge is never seen then and the
   screen-over mode makes no difference. */
static int Vdp2RotStaysInside(vdp2draw_struct *info, const vdp2rotationparameterfp_struct *p,
                              screeninfo_struct *sinfo, Vdp2 *regs)
{
   const s64 xs = (((s64)p->kx * (p->Xst - p->Px)) >> FP_SIZE) + p->Px + p->Mx;
   const s64 ys = (((s64)p->ky * (p->Yst - p->Py)) >> FP_SIZE) + p->Py + p->My;
   const s64 xe = xs + (s64)p->kx * (rbg0width - 1), ye = ys + (s64)p->ky * (vdp2height - 1);
   s64 w, h;

   SetupScreenVars(info, sinfo, info->PlaneAddr, regs);
   w = (s64)(p->screenover == 3 ? 512 : sinfo->xmask + 1) << FP_SIZE;
   h = (s64)(p->screenover == 3 ? 512 : sinfo->ymask + 1) << FP_SIZE;
   return xs >= 0 && xe >= 0 && xs < w && xe < w && ys >= 0 && ye >= 0 && ys < h && ye < h;
}

/* The same for one line of a turned screen with coefficients of 1, from the line's start
   (Xs, Ys): both its ends inside, so every dot of it */
static INLINE int Vdp2RotLineInside(const vdp2rotationparameterfp_struct *p, const screeninfo_struct *sinfo,
                                    fixed32 Xs, fixed32 Ys)
{
   const s64 x0 = (s64)Xs + p->Xp, y0 = (s64)Ys + p->Yp;
   const s64 x1 = x0 + (s64)p->dX * (rbg0width - 1), y1 = y0 + (s64)p->dY * (rbg0width - 1);
   const s64 w = (s64)(p->screenover == 3 ? 512 : sinfo->xmask + 1) << FP_SIZE;
   const s64 h = (s64)(p->screenover == 3 ? 512 : sinfo->ymask + 1) << FP_SIZE;
   return x0 >= 0 && x1 >= 0 && x0 < w && x1 < w && y0 >= 0 && y1 >= 0 && y0 < h && y1 < h;
}

//////////////////////////////////////////////////////////////////////////////

static u8 FASTCALL GetAlpha(vdp2draw_struct * info, u32 color, u32 dot)
{
   if (((info->specialcolormode == 1) || (info->specialcolormode == 2)) && ((info->specialcolorfunction & 1) == 0)) {
      /* special color calculation mode 1 and 2 enables color calculation only when special color function = 1 */
      return 0x3F;
   } else if (info->specialcolormode == 2) {
      /* special color calculation 2 enables color calculation according to lower bits of the color code */
      if ((info->specialcode & (1 << ((dot & 0xF) >> 1))) == 0) {
         return 0x3F;
      }
   } else if ((info->specialcolormode == 3) && ((color & 0x80000000) == 0)) {
      /* special color calculation mode 3 enables color calculation only for dots with MSB = 1 */
      return 0x3F;
   }
   return info->alpha;
}

//////////////////////////////////////////////////////////////////////////////

int PixelIsSpecialPriority(int specialcode, int dot)
{
   dot &= 0xf;

   if (specialcode & 0x01)
   {
      if (dot == 0 || dot == 1)
         return 1;
   }
   if (specialcode & 0x02)
   {
      if (dot == 2 || dot == 3)
         return 1;
   }
   if (specialcode & 0x04)
   {
      if (dot == 4 || dot == 5)
         return 1;
   }
   if (specialcode & 0x08)
   {
      if (dot == 6 || dot == 7)
         return 1;
   }
   if (specialcode & 0x10)
   {
      if (dot == 8 || dot == 9)
         return 1;
   }
   if (specialcode & 0x20)
   {
      if (dot == 0xa || dot == 0xb)
         return 1;
   }
   if (specialcode & 0x40)
   {
      if (dot == 0xc || dot == 0xd)
         return 1;
   }
   if (specialcode & 0x80)
   {
      if (dot == 0xe || dot == 0xf)
         return 1;
   }

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void Vdp2GetInterlaceInfo(int * start_line, int * line_increment)
{
   if (vdp2_interlace)
   {
      if (vdp2_is_odd_frame)
      {
         *start_line = 1;
      }
      else
      {
         *start_line = 0;
      }

      *line_increment = 2;
   }
   else
   {
      *start_line = 0;
      *line_increment = 1;
   }
}

//////////////////////////////////////////////////////////////////////////////

/* Draws a run of pixels that all lie in the same 8-pixel block of the same
 * tile row, so the tile data, tile row (yf) and flip are fixed and the in-tile
 * column steps by dir per pixel. Same per-pixel steps as the general loop in
 * Vdp2DrawScroll(); colornumber/colormode are constants at each call site so
 * the fetch is specialised per colour format. */
static INLINE __attribute__((always_inline)) void Vdp2DrawScrollRun(const int colornumber, const int colormode,
   vdp2draw_struct *info, Vdp2 *regs, u8 *ram, u8 *color_ram, struct PixelData *titan_line,
   int i, int run, int xf, int dir, int yf, int j, int fresh, u32 meta_base, int post_calc,
   int cc_win_fixed, int cc_win_pass, int cc_wctl, clipping_struct *colorcalcwindow, const u8 *cc_tab)
{
   const int charaddr = info->charaddr;
   const int paladdr = info->paladdr;
   int k;

   for (k = 0; k < run; k++, xf += dir)
   {
      const int px = i + k;
      u32 color, dot, pixel;
      int priority;

      if (!Vdp2FetchPixelCN(colornumber, colormode, info, xf, yf, &color, &dot, ram, charaddr, paladdr, color_ram))
         goto transparent;

      priority = info->priority;

      //per-pixel priority is on
      if (info->specialprimode == 2)
      {
         priority = info->priority & 0xE;

         if (info->specialfunction & 1)
         {
            if (PixelIsSpecialPriority(info->specialcode,dot))
               priority |= 1;
         }
      }

      if (priority == 0)
         goto transparent;

      {
         u8 alpha;
         if (cc_win_fixed ? !cc_win_pass : !WIN_AT(cc_tab, cc_wctl, colorcalcwindow, px, j))
            alpha = 0x3F;
         else
            alpha = GetAlpha(info, color, dot);

         pixel = COLSAT2YAB32(alpha, color);
         if (post_calc == 1)
            pixel = DoColorOffset(info, pixel);
         else if (post_calc == 2)
            pixel = info->PostPixelFetchCalc(info, pixel);

         titan_line[px].pixel = pixel;
         titan_line[px].meta = meta_base | TitanPackMeta(priority, 0, 0, 0);
         continue;
      }

transparent:
      if (fresh)
      {
         titan_line[px].pixel = 0;
         titan_line[px].meta = 0;
      }
   }
}

/* COLOR_ADD(pixel, cor, cog, cob) with the offset split into a positive and
 * a negative part, one byte per channel (red in bits 0-7, as in COLOR_ADD;
 * see ColorOffsetParts): a saturating byte add, then a saturating byte
 * subtract. Only one part is non-zero per channel, so each channel is
 * clamped to 0..255 as in COLOR_ADD (an offset of -256 subtracts 255 and
 * still gives 0); the top byte (alpha) has 0 in both parts. Two instructions
 * on ARMv6+ (UQADD8, UQSUB8) instead of ~20. */
static INLINE u32 ColorOffsetSat(u32 pixel, u32 pos, u32 neg)
{
#if defined(__arm__) && defined(__ARM_FEATURE_SIMD32)
   __asm__("uqadd8 %0, %0, %1" : "+r"(pixel) : "r"(pos));
   __asm__("uqsub8 %0, %0, %1" : "+r"(pixel) : "r"(neg));
   return pixel;
#else
   u32 out = 0;
   int b;
   for (b = 0; b < 32; b += 8)
   {
      int c = (int)((pixel >> b) & 0xFF) + (int)((pos >> b) & 0xFF);
      if (c > 0xFF) c = 0xFF;
      c -= (int)((neg >> b) & 0xFF);
      if (c < 0) c = 0;
      out |= (u32)c << b;
   }
   return out;
#endif
}

static INLINE void ColorOffsetParts(const s32 *co, u32 *pos, u32 *neg)
{
   int k;
   *pos = *neg = 0;
   for (k = 0; k < 3; k++)
   {
      if (co[k] > 0)
         *pos |= (u32)co[k] << (k * 8);
      else if (co[k] < 0)
         *neg |= (u32)(co[k] < -0xFF ? 0xFF : -co[k]) << (k * 8);
   }
}

/* One line (span) of a 4bpp or 8bpp scroll layer in the usual case: what
 * Vdp2DrawScrollLineFast() does with Vdp2DrawScrollRun() per run, in two
 * passes. Pass 1 (Vdp2PalLineRuns) walks the tiles and writes one record per
 * run: tile row address, first palette entry, alpha, priority (meta), flip.
 * Pass 2 (Vdp2PalDraw*) draws the records. Each pass fits in the registers;
 * together in one loop (or a call per run) they didn't, and the pixel loop
 * reloaded its values from the stack.
 * Same pixels as Vdp2DrawScrollRun(). The caller makes sure that: vidsoft_pal
 * was built from this colour RAM in this colour mode, cellw is 8, there is no
 * per-pixel priority (specialprimode != 2), post_calc is 0 or 1, the colour
 * calc window is the same for the whole line (cc_win_fixed) and the special
 * colour calculation mode is not 3. Per tile pass 1 checks the rest (else
 * that run is drawn by Vdp2DrawScrollRun() at once): the alpha doesn't depend
 * on the pixel (not mode 2 with the tile's special colour function on),
 * charaddr is a multiple of 0x20, paladdr has no bits under the dot (so
 * paladdr | dot == paladdr + dot) and the run's palette entries don't wrap.
 * A tile row is then 4 or 8 bytes, aligned to its size: masking the row's
 * address with 0x7FFFF once masks every pixel's, and a row that is all zero
 * (with transparency on) is transparent. */
struct PalRun
{
   const u8 *row;
   const u32 *palp;
   u32 alpha, meta;
   s16 i;
   s8 xf, dir;
   u8 run, kind;   /* kind: PALRUN_DRAW, or PALRUN_CLEAR (transparent) */
};
#define PALRUN_DRAW 1
#define PALRUN_CLEAR 2
/* one buffer per Titan layer and drawing slot (vidsoft_slot); a line has at
 * most 704 pixels: 704 / 8 + 1 runs, +1 where x wraps */
static struct PalRun vidsoft_palruns[4][6][96];

/* Vdp2DrawScrollRun() out of line, for the runs pass 1 leaves to it (colour
 * calc window fixed for the line) */
static __attribute__((noinline)) void Vdp2DrawScrollRunOld(int colornumber, int colormode,
   vdp2draw_struct *info, Vdp2 *regs, u8 *ram, u8 *color_ram, struct PixelData *titan_line,
   int i, int run, int xf, int dir, int yf, int j, int fresh, u32 meta_base, int post_calc, int cc_win_pass)
{
   if (colornumber == 0)
      Vdp2DrawScrollRun(0, colormode, info, regs, ram, color_ram, titan_line, i, run, xf, dir, yf, j, fresh, meta_base, post_calc, 1, cc_win_pass, 0, NULL, NULL);
   else
      Vdp2DrawScrollRun(1, colormode, info, regs, ram, color_ram, titan_line, i, run, xf, dir, yf, j, fresh, meta_base, post_calc, 1, cc_win_pass, 0, NULL, NULL);
}

/* Pass 1: returns the number of records written to r */
static INLINE __attribute__((always_inline)) int Vdp2PalLineRuns(const int colornumber, struct PalRun *r,
   vdp2draw_struct *info, screeninfo_struct *sinfo, Vdp2 *regs, u8 *ram, u8 *color_ram, int colormode,
   struct PixelData *titan_line, int linescrollx, int Y, int j, int fresh, u32 meta_base, int post_calc,
   int cc_win_pass, int start, int end)
{
   const u32 dotmask = colornumber == 0 ? 0xF : 0xFF;
   const u32 palmask = vidsoft_pal_mask;
   const int scm = info->specialcolormode;
   const int te = info->transparencyenable;
   /* GetAlpha() without the pixel, behind the colour calc window: 0x3F where
    * the window is closed, or where special colour calculation mode 1 or 2 is
    * off for the tile */
   const u32 alpha_on = cc_win_pass ? (u32)(u8)info->alpha << 24 : 0x3Fu << 24;
   const int scm12 = scm == 1 || scm == 2;
   const int xmask = sinfo->xmask;
   int n = 0, i = start;

   while (i < end)
   {
      const int base = (info->x + i) & xmask;
      int run, x, y;

      x = base;
      if (linescrollx)
         x = (x + linescrollx) & xmask;

      run = 8 - (x & 7);
      if (run > xmask + 1 - base)
         run = xmask + 1 - base;
      if (run > end - i)
         run = end - i;

      y = Y;
      Vdp2MapCalcXYFast(info, &x, &y, sinfo, regs, ram);

      if ((scm == 2 && (info->specialcolorfunction & 1)) || (info->charaddr & 0x1F) ||
          (info->paladdr & dotmask) || info->coloroffset + info->paladdr + dotmask > palmask)
         Vdp2DrawScrollRunOld(colornumber, colormode, info, regs, ram, color_ram, titan_line, i, run, x,
                              (info->flipfunction & 1) ? -1 : 1, y, j, fresh, meta_base, post_calc, cc_win_pass);
      else
      {
         const u8 *row = ram + ((info->charaddr + y * (colornumber == 0 ? 4 : 8)) & 0x7FFFF);
         u32 w[2];

         memcpy(w, row, colornumber == 0 ? 4 : 8);
         /* nothing to draw: priority 0, or only zero dots with transparency on */
         if (info->priority == 0 || (te && (colornumber == 0 ? w[0] : w[0] | w[1]) == 0))
         {
            if (fresh)
            {
               r[n].i = i;
               r[n].run = run;
               r[n].kind = PALRUN_CLEAR;
               n++;
            }
         }
         else
         {
            r[n].row = row;
            r[n].palp = vidsoft_pal + info->coloroffset + info->paladdr;
            r[n].alpha = scm12 && !(info->specialcolorfunction & 1) ? 0x3Fu << 24 : alpha_on;
            r[n].meta = meta_base | TitanPackMeta(info->priority, 0, 0, 0);
            r[n].i = i;
            r[n].xf = x;
            r[n].dir = (info->flipfunction & 1) ? -1 : 1;
            r[n].run = run;
            r[n].kind = PALRUN_DRAW;
            n++;
         }
      }
      i += run;
   }
   return n;
}

/* Pass 2; ofs (colour offset on/off) is a constant at each call site.
 * flags: 1 = transparency enabled, 2 = fresh line (write transparent pixels
 * too); ofs_pos/ofs_neg: ColorOffsetParts() */
static INLINE __attribute__((always_inline)) void Vdp2PalDrawBody(const int colornumber, const int ofs,
   const struct PalRun *r, int n, struct PixelData *titan_line, int flags, u32 ofs_pos, u32 ofs_neg)
{
   /* dot | opaque_zero is 0 only for a transparent pixel */
   const u32 opaque_zero = !(flags & 1);
   const int fresh = flags & 2;
   const struct PalRun *rend = r + n;

   for (; r < rend; r++)
   {
      struct PixelData *out = titan_line + r->i;
      struct PixelData *end = out + r->run;

      if (r->kind == PALRUN_CLEAR)
      {
         for (; out < end; out++)
         {
            out->pixel = 0;
            out->meta = 0;
         }
         continue;
      }

      {
         const u8 *row = r->row;
         const u32 *palp = r->palp;
         const u32 alpha = r->alpha, meta = r->meta;
         const int dir = r->dir;
         int xf = r->xf;
         const u8 *p = row + xf;

         for (; out < end; out++, xf += dir, p += dir)
         {
            u32 dot, pixel;

            if (colornumber == 0)
            {
               dot = row[xf >> 1];
               dot = (xf & 1) ? dot & 0xF : dot >> 4;
            }
            else
               dot = *p;

            if ((dot | opaque_zero) == 0)
            {
               if (fresh)
               {
                  out->pixel = 0;
                  out->meta = 0;
               }
               continue;
            }

            pixel = alpha | (palp[dot] & 0xFFFFFF);
            if (ofs)
               pixel = ColorOffsetSat(pixel, ofs_pos, ofs_neg);
            out->pixel = pixel;
            out->meta = meta;
         }
      }
   }
}

#define PAL_DRAW_FN(NAME, CN, OFS) \
static __attribute__((noinline)) void NAME(const struct PalRun *r, int n, struct PixelData *titan_line, int flags, u32 ofs_pos, u32 ofs_neg) \
{ \
   Vdp2PalDrawBody(CN, OFS, r, n, titan_line, flags, ofs_pos, ofs_neg); \
}
PAL_DRAW_FN(Vdp2PalDraw4, 0, 0)
PAL_DRAW_FN(Vdp2PalDraw4Ofs, 0, 1)
PAL_DRAW_FN(Vdp2PalDraw8, 1, 0)
PAL_DRAW_FN(Vdp2PalDraw8Ofs, 1, 1)
#undef PAL_DRAW_FN

/* Both passes for one line (span) */
static INLINE __attribute__((always_inline)) void Vdp2DrawScrollLinePal(const int colornumber,
   vdp2draw_struct *info, screeninfo_struct *sinfo, Vdp2 *regs, u8 *ram, u8 *color_ram, int colormode,
   struct PixelData *titan_line, int linescrollx, int Y, int j, int fresh, u32 meta_base, int post_calc,
   int cc_win_pass, int start, int end)
{
   struct PalRun *r = vidsoft_palruns[vidsoft_slot][info->titan_which_layer];
   const int flags = (info->transparencyenable ? 1 : 0) | (fresh ? 2 : 0);
   const int n = Vdp2PalLineRuns(colornumber, r, info, sinfo, regs, ram, color_ram, colormode, titan_line, linescrollx, Y, j, fresh, meta_base, post_calc, cc_win_pass, start, end);
   u32 ofs_pos = 0, ofs_neg = 0;

   if (post_calc == 1)
   {
      ColorOffsetParts(&info->cor, &ofs_pos, &ofs_neg);
      (colornumber == 0 ? Vdp2PalDraw4Ofs : Vdp2PalDraw8Ofs)(r, n, titan_line, flags, ofs_pos, ofs_neg);
   }
   else
      (colornumber == 0 ? Vdp2PalDraw4 : Vdp2PalDraw8)(r, n, titan_line, flags, 0, 0);
}

/* One line of the fast path in Vdp2DrawScroll(), for one colour format: the
 * line splits into runs inside one 8-pixel block (split further where x
 * wraps) that share tile data, row and flip. Kept as one function per format
 * so the run body is inlined once instead of being called for every run. */
static INLINE __attribute__((always_inline)) void Vdp2DrawScrollLineFast(const int colornumber, const int colormode,
   vdp2draw_struct *info, screeninfo_struct *sinfo, Vdp2 *regs, u8 *ram, u8 *color_ram,
   struct PixelData *titan_line, int linescrollx, int Y, int j, int fresh, u32 meta_base, int post_calc,
   int cc_win_fixed, int cc_win_pass, int cc_wctl, clipping_struct *colorcalcwindow, const u8 *cc_tab, int start, int end)
{
   int i = start;

   /* the usual 4bpp/8bpp line: Vdp2DrawScrollLinePal() (its conditions that
    * hold for the whole line; it tests the per-tile ones) */
   if (colornumber <= 1 && colormode == vidsoft_pal_mode && color_ram == vidsoft_pal_src &&
       info->cellw == 8 && info->specialprimode != 2 && post_calc != 2 &&
       cc_win_fixed && info->specialcolormode != 3)
   {
      Vdp2DrawScrollLinePal(colornumber, info, sinfo, regs, ram, color_ram, colormode, titan_line, linescrollx, Y, j, fresh, meta_base, post_calc, cc_win_pass, start, end);
      return;
   }

   while (i < end)
   {
      const int base = (info->x + i) & sinfo->xmask;
      int run, dir, x, y;

      x = base;
      if (linescrollx)
         x = (x + linescrollx) & sinfo->xmask;

      run = 8 - (x & 7);
      if (run > sinfo->xmask + 1 - base)
         run = sinfo->xmask + 1 - base;
      if (run > end - i)
         run = end - i;

      y = Y;
      Vdp2MapCalcXYFast(info, &x, &y, sinfo, regs, ram);
      dir = (info->flipfunction & 1) ? -1 : 1;

      Vdp2DrawScrollRun(colornumber, colormode, info, regs, ram, color_ram, titan_line, i, run, x, dir, y, j, fresh, meta_base, post_calc, cc_win_fixed, cc_win_pass, cc_wctl, colorcalcwindow, cc_tab);
      i += run;
   }
}

/* The fast path for a horizontally zoomed line (coordinate increment != 1, as in
 * Virtua Fighter 2's backgrounds): each pixel's x is computed with the same
 * expression as the per-pixel loop in Vdp2DrawScroll(), but the tile lookup
 * (Vdp2MapCalcXYFast) runs only when x enters a new 8-pixel block; inside a
 * block the in-tile column is linear in x, as in Vdp2DrawScrollLineFast(). */
static INLINE __attribute__((always_inline)) void Vdp2DrawScrollLineZoom(const int colornumber, const int colormode,
   vdp2draw_struct *info, screeninfo_struct *sinfo, Vdp2 *regs, u8 *ram, u8 *color_ram,
   struct PixelData *titan_line, int linescrollx, int Y, int j, int fresh, u32 meta_base, int post_calc,
   int cc_win_fixed, int cc_win_pass, int cc_wctl, clipping_struct *colorcalcwindow, const u8 *cc_tab, int start, int end,
   const int *mosaic_x)
{
   int i, block = -1, x0 = 0, xf0 = 0, yf = 0, dir = 1;
   /* NBG0 and NBG1 count in 1/256 dot, the line's fraction and the dots' steps summed as the chip
      sums them; an unrotated RBG0 the same in 1/65536 dot, its step being a coefficient of 16
      bits of fraction (the sum wraps at 2^32, where the screen's width has long wrapped) */
   const int fixed = info->titan_which_layer != TITAN_RBG0;
   const int inc8 = (int)(info->coordincx * 256.0f), frac8 = info->linexfrac;
   const u32 inc16 = (u32)(int)(info->coordincx * 65536.0f);
   for (i = start; i < end; i++)
   {
      int x = fixed ? info->x + ((frac8 + mosaic_x[i] * inc8) >> 8) :
                      info->x + (int)(((u32)frac8 + (u32)mosaic_x[i] * inc16) >> 16);
      x &= sinfo->xmask;
      if (linescrollx)
      {
         x += linescrollx;
         x &= sinfo->xmask;
      }
      if ((x >> 3) != block)
      {
         int xc = x, y = Y;
         Vdp2MapCalcXYFast(info, &xc, &y, sinfo, regs, ram);
         block = x >> 3;
         x0 = x;
         xf0 = xc;
         yf = y;
         dir = (info->flipfunction & 1) ? -1 : 1;
      }
      Vdp2DrawScrollRun(colornumber, colormode, info, regs, ram, color_ram, titan_line, i, 1, xf0 + dir * (x - x0), dir, yf, j, fresh, meta_base, post_calc, cc_win_fixed, cc_win_pass, cc_wctl, colorcalcwindow, cc_tab);
   }
}

/* one out-of-line copy of the line loop per colour format. Not noinline:
   vidsoft.c is at GCC's per-file inlining limit, and taking these out of
   Vdp2DrawScroll changed what got inlined in the rotation and sprite paths
   (Sega Rally's rotated RBG0 3% slower on the device). */
#define SCROLL_LINE_FN(NAME, CN) \
static void NAME(const int colormode, vdp2draw_struct *info, screeninfo_struct *sinfo, Vdp2 *regs, u8 *ram, u8 *color_ram, \
   struct PixelData *titan_line, int linescrollx, int Y, int j, int fresh, u32 meta_base, int post_calc, \
   int cc_win_fixed, int cc_win_pass, int cc_wctl, clipping_struct *colorcalcwindow, const u8 *cc_tab, int start, int end) \
{ \
   Vdp2DrawScrollLineFast(CN, colormode, info, sinfo, regs, ram, color_ram, titan_line, linescrollx, Y, j, fresh, meta_base, post_calc, cc_win_fixed, cc_win_pass, cc_wctl, colorcalcwindow, cc_tab, start, end); \
}
SCROLL_LINE_FN(Vdp2DrawScrollLine4bpp, 0)
SCROLL_LINE_FN(Vdp2DrawScrollLine8bpp, 1)
SCROLL_LINE_FN(Vdp2DrawScrollLine16bppPal, 2)
SCROLL_LINE_FN(Vdp2DrawScrollLine16bppRGB, 3)
SCROLL_LINE_FN(Vdp2DrawScrollLine32bpp, 4)
#undef SCROLL_LINE_FN

#define SCROLL_ZOOM_FN(NAME, CN) \
static void NAME(const int colormode, vdp2draw_struct *info, screeninfo_struct *sinfo, Vdp2 *regs, u8 *ram, u8 *color_ram, \
   struct PixelData *titan_line, int linescrollx, int Y, int j, int fresh, u32 meta_base, int post_calc, \
   int cc_win_fixed, int cc_win_pass, int cc_wctl, clipping_struct *colorcalcwindow, const u8 *cc_tab, int start, int end, \
   const int *mosaic_x) \
{ \
   Vdp2DrawScrollLineZoom(CN, colormode, info, sinfo, regs, ram, color_ram, titan_line, linescrollx, Y, j, fresh, meta_base, post_calc, cc_win_fixed, cc_win_pass, cc_wctl, colorcalcwindow, cc_tab, start, end, mosaic_x); \
}
SCROLL_ZOOM_FN(Vdp2DrawScrollZoom4bpp, 0)
SCROLL_ZOOM_FN(Vdp2DrawScrollZoom8bpp, 1)
SCROLL_ZOOM_FN(Vdp2DrawScrollZoom16bppPal, 2)
SCROLL_ZOOM_FN(Vdp2DrawScrollZoom16bppRGB, 3)
SCROLL_ZOOM_FN(Vdp2DrawScrollZoom32bpp, 4)
#undef SCROLL_ZOOM_FN

/* x and y after mosaic, per mosaic size: built once at init (it used to be
   built by the first layer thread to draw, which set its "built" flag first,
   so another layer thread could read a half-built table) */
static int mosaic_table[16][1024];

void VidsoftInitMosaicTable(void)
{
   int i, j;
   for (i = 0; i < 16; i++)
      for (j = 0; j < 1024; j++)
         mosaic_table[i][j] = j / (i + 1) * (i + 1);
}

/* Vertical cell scroll per 8-pixel screen column, for NBG0 (n 0) or NBG1 (n 1):
 * out[t] is the value (11.8 fixed point) column t adds to the line's Y. The
 * table is read in the VRAM access slots the cycle pattern gives the layer's
 * cell scroll (code 0xC, 0xD) in the table's bank, the address moving on at
 * every such slot in any bank; a value fetched in the column's first cycles
 * (0-1 for NBG0, 0-2 for NBG1, NBG0's first column 0-2) counts for that
 * column, a later one for the next (as Mednafen). Grandia fetches once a
 * column at cycle 0, the Capcom intros twice, at cycles 0 and 1, the second
 * counting. */
static void VidsoftCellScrollColumns(const Vdp2 *regs, const u8 *ram, int n, int columns, u32 *out)
{
   const u16 cyc[8] = { regs->CYCA0L, regs->CYCA0U, regs->CYCA1L, regs->CYCA1U,
                        regs->CYCB0L, regs->CYCB0U, regs->CYCB1L, regs->CYCB1U };
   const int mode = (regs->RAMCTL >> 8) & 3;
   const int on0 = regs->SCRCTL & 1, on1 = (regs->SCRCTL >> 8) & 1;
   const int max_cyc = (regs->TVMD & 6) ? 4 : 8;
   const int code = n ? 0xD : 0xC, latch = n ? 4 : 3;
   u8 vcp[4][8];
   int inc[8], b, c, t;
   u32 addr = (regs->VCSTA.all & 0x7FFFE) << 1, tmp = 0, last = 0;

   for (b = 0; b < 4; b++)
   {
      const int esb = b & (2 | ((mode >> (b >> 1)) & 1));
      for (c = 0; c < 8; c++)
         vcp[b][c] = (cyc[esb * 2 + (c >> 2)] >> (12 - 4 * (c & 3))) & 0xF;
   }
   for (c = 0; c < 8; c++)
   {
      inc[c] = 0;
      for (b = 0; b < 4; b++)
         inc[c] |= (on0 && vcp[b][c] == 0xC) || (on1 && vcp[b][c] == 0xD);
   }
   for (t = 0; t < columns; t++)
   {
      for (c = 0; c < max_cyc; c++)
      {
         if (c == latch)
         {
            out[t] = tmp;
            tmp = last;
         }
         if (vcp[(addr >> 17) & 3][c] == code)
         {
            last = ((T1ReadWord(ram, addr & 0x7FFFF) << 8) | (T1ReadWord(ram, (addr + 2) & 0x7FFFF) >> 8)) & 0x7FFFF;
            if (c <= (n ? 2 : 1 + !t))
               tmp = last;
         }
         if (inc[c])
            addr = (addr + 4) & 0x7FFFC;
      }
      if (max_cyc <= latch)
         out[t] = tmp;
   }
}

/* YAB_BAND_TEST=N: every scroll and rotation screen drawn in bands of N lines, one after another
   (each must draw what the whole frame at once does) */
static int vidsoft_band_test = -1;
/* YAB_BAND_TEST=N (tests): every layer drawn in bands of N lines, one band after another */
int VidsoftBandTest(void)
{
   if (vidsoft_band_test < 0)
      vidsoft_band_test = getenv("YAB_BAND_TEST") ? atoi(getenv("YAB_BAND_TEST")) : 0;
   return vidsoft_band_test;
}

/* With YAB_BAND_MAJOR=1 too (tests): band after band, every layer of the band
   is drawn and the band composited (VIDSoftVdp2DrawScreens), on this thread.
   Band workers: N threads (YAB_BAND_WORKERS=N, 0-3; by default 3 where four
   or more CPUs are online and the Number of Threads option is 4 or more) each draw every layer of a run of lines and
   composite it, while the emulation goes on, in place of the layer threads'
   whole layers and the compositing at VBlank-IN. This thread's
   band, [vidsoft_band_y0, vidsoft_band_y1), is set while a band's layers are
   drawn, vidsoft_band_y0 -1 otherwise (each layer then draws all its bands) */
static int vidsoft_band_major = -1, vidsoft_band_workers = -1;
VDP1_TLS int vidsoft_band_y0 = -1, vidsoft_band_y1;
int vidsoft_band_major_frame;   /* this frame was composited band by band */
int VidsoftBandMajor(void)
{
   if (vidsoft_band_major < 0)
      vidsoft_band_major = getenv("YAB_BAND_MAJOR") && getenv("YAB_BAND_MAJOR")[0] == '1' && VidsoftBandTest() > 0;
   return vidsoft_band_major;
}
int VidsoftBandWorkers(void)
{
   if (vidsoft_band_workers < 0)
   {
      /* three workers measured best on the ARC-S's four cores (2026-11-24,
         twelve games at 1.104 GHz, against no workers: -4.3 % in all; Panzer
         Dragoon Saga -22 %, Radiant Silvergun +2.6 %) */
      const char *e = getenv("YAB_BAND_WORKERS");
      vidsoft_band_workers = e ? atoi(e) : YabThreadCpuCount() >= 4 && yabsys.NumThreads >= 4 ? 3 : 0;
      if (vidsoft_band_workers > 3)
         vidsoft_band_workers = 3;
      if (vidsoft_band_workers < 0)
         vidsoft_band_workers = 0;
   }
   return vidsoft_band_workers;
}

/* The bands a layer h lines high draws now, one per call: [*y0, *y1), and
   whether it is its last; *y0 starts at -1, 0 is returned after the last.
   This thread's band alone if set (none if the layer ends above it), else
   the frame in YAB_BAND_TEST bands, or whole. */
int VidsoftNextBand(int h, int *y0, int *y1, int *last)
{
   const int n = VidsoftBandTest();
   if (vidsoft_band_y0 >= 0)
   {
      if (*y0 >= 0 || vidsoft_band_y0 >= h)
         return 0;
      *y0 = vidsoft_band_y0;
      *y1 = vidsoft_band_y1;
   }
   else if (n <= 0)
   {
      if (*y0 >= 0)
         return 0;
      *y0 = 0;
      *y1 = h;
   }
   else
   {
      *y0 = *y0 < 0 ? 0 : *y0 + n;
      if (*y0 >= h)
         return 0;
      *y1 = *y0 + n;
   }
   *last = *y1 >= h;
   return 1;
}

/* Draws the display lines [band_y0, band_y1) of a scroll screen; the lines before band_y0 are
   walked for what they carry to the next (line scroll tables, line window addresses, the Titan row
   of each enabled line) and not drawn. info is the frame's: each band starts from a copy of it.
   The layer-line reuse ends its frame with the last band (last) */
static void FASTCALL Vdp2DrawScrollBand(vdp2draw_struct *info, Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data,
                                         int band_y0, int band_y1, int last)
{
   int i, j;
   int x, y;
   clipping_struct clip[2];
   u32 linewnd0addr, linewnd1addr;
   u32 line_window_base[2] = { 0 };
   screeninfo_struct sinfo;
   int scrolly;
   int *mosaic_y, *mosaic_x;
   clipping_struct colorcalcwindow[2];
   int start_line = 0, line_increment = 0;
   int charaddr, paladdr;
   int output_y = 0;
   const u8 *keep_ends;
   u32 linescrollx_table[512] = { 0 };
   u32 linescrolly_table[512] = { 0 };
   /* a bitmap with vertical cell scroll: each line's Y with its fraction
      (1/256), and each 8-pixel screen column's scroll value, added per pixel */
   u32 linescrolly_fix[512] = { 0 };
   u32 vcs_cell[704 / 8 + 2];
   const int bm_vcs = info->isbitmap && info->isverticalscroll;
   float lineszoom_table[512] = { 0 };
   int num_vertical_cell_scroll_enabled = 0;

   SetupScreenVars(info, &sinfo, info->PlaneAddr, regs);

   scrolly = info->y;

   clip[0].xstart = clip[0].ystart = clip[0].xend = clip[0].yend = 0;
   clip[1].xstart = clip[1].ystart = clip[1].xend = clip[1].yend = 0;
   ReadWindowData(info->wctl, clip, regs);
   linewnd0addr = linewnd1addr = 0;
   ReadLineWindowData(&info->islinewindow, info->wctl, &linewnd0addr, &linewnd1addr,regs);
   line_window_base[0] = linewnd0addr;
   line_window_base[1] = linewnd1addr;
   /* color calculation window: in => no color calc, out => color calc */
   ReadWindowData(regs->WCTLD >> 8, colorcalcwindow, regs);
   mosaic_x = mosaic_table[info->mosaicxmask-1];
   mosaic_y = mosaic_table[info->mosaicymask-1];

   Vdp2GetInterlaceInfo(&start_line, &line_increment);

   if (regs->SCRCTL & 1)
      num_vertical_cell_scroll_enabled++;
   if (regs->SCRCTL & 0x100)
      num_vertical_cell_scroll_enabled++;

   if (bm_vcs)
      VidsoftCellScrollColumns(regs, ram, info->titan_which_layer == TITAN_NBG1, 704 / 8 + 2, vcs_cell);

   /* The line scroll table: an entry holds the X, Y and zoom values that are on, in that order,
      and is read every lineinc lines; display line j takes entry j / lineinc (the odd field of a
      double-density screen too). info->linescrolltbl is left past the last entry read. */
   if (info->islinescroll)
   {
      const u32 tbl = info->linescrolltbl;
      const int has_x = info->islinescroll & 0x1, has_y = (info->islinescroll >> 1) & 0x1;
      const int entry = (has_x + has_y + ((info->islinescroll >> 2) & 0x1)) * 4;
      for (j = 0; j < vdp2height; j++)
      {
         const u32 at = tbl + (j / info->lineinc) * entry;

         //horizontal line scroll, with its fraction
         if (has_x)
            linescrollx_table[j] = (T1ReadLong(ram, at & 0x7FFFC) >> 8) & 0x7FFFF;

         //vertical line scroll
         if (has_y)
         {
            const u32 v = T1ReadLong(ram, (at + has_x * 4) & 0x7FFFC);
            linescrolly_table[j] = ((v >> 16) & 0x7FF) + scrolly;
            linescrolly_fix[j] = ((v >> 8) & 0x7FFFF) + (scrolly << 8);
            y = info->y;
         }

         //line zoom
         if (info->islinescroll & 0x4)
            lineszoom_table[j] = (T1ReadLong(ram, (at + (has_x + has_y) * 4) & 0x7FFFC) & 0x7FF00) / (float)65536.0;
      }
      info->linescrolltbl = tbl + ((vdp2height + info->lineinc - 1) / info->lineinc) * entry;
   }

   for (j = start_line; j < vdp2height && j < band_y1; j += line_increment)
   {
      int Y;
      int linescrollx = 0;
      /* the line's Y with its fraction (NBG0 and NBG1 in 1/256 dot, an unrotated RBG0 in 1/65536) */
      const int fixed = info->titan_which_layer != TITAN_RBG0;
      const int incy8 = (int)(info->coordincy * 256.0f);
      u32 y8;
      info->linexfrac = info->xfrac;
      // precalculate the coordinate for the line(it's faster) and do line
      // scroll
      if (info->islinescroll)
      {
         //horizontal line scroll: its value and the scroll register's fraction, as one sum
         if (info->islinescroll & 0x1)
         {
            const int x8 = linescrollx_table[j] + info->xfrac;
            linescrollx = x8 >> 8;
            info->linexfrac = x8 & 0xFF;
         }

         //vertical line scroll
         if (info->islinescroll & 0x2)
         {
            /* the table's value, and the vertical steps of the lines since it was read (a
               double-density field steps two lines at a time, from the even one) */
            const int since = mosaic_y[j] & (info->lineinc - 1) & (vdp2_interlace ? ~1 : ~0);
            info->y = linescrolly_table[j];
            y8 = linescrolly_fix[j] + info->yfrac + incy8 * since;
         }
         else
            y8 = (info->y << 8) + info->yfrac + incy8 * mosaic_y[j];

         //line zoom
         if (info->islinescroll & 0x4)
         {
            info->coordincx = lineszoom_table[j];
         }
      }
      else
         y8 = (info->y << 8) + info->yfrac + incy8 * mosaic_y[j];
      if (fixed)
         y = y8 >> 8;
      else
      {
         y = info->y + (int)(((u32)info->yfrac + (u32)mosaic_y[j] * (u32)(int)(info->coordincy * 65536.0f)) >> 16);
         y8 = (u32)y << 8;
      }

      if (vdp2_interlace)
      {
         linewnd0addr = line_window_base[0] + (j * 4);
         linewnd1addr = line_window_base[1] + (j * 4);
      }

      // if line window is enabled, adjust clipping values
      ReadLineWindowClip(info->islinewindow, clip, &linewnd0addr, &linewnd1addr, ram, regs);
      y &= sinfo.ymask;

      if (bm_vcs)
         linescrolly_fix[j & 511] = y8;
      else if (info->isverticalscroll && (!vdp2_x_hires))//seems to be ignored in hi res
      {
         // this is *wrong*, vertical scroll use a different value per cell
         // info->verticalscrolltbl should be incremented by info->verticalscrollinc
         // each time there's a cell change and reseted at the end of the line...
         // or something like that :)
         u32 scroll_value = 0;
         int y_value = 0;
         
         if (vdp2_interlace)
            y_value = j / 2;
         else
            y_value = j;

         if (num_vertical_cell_scroll_enabled == 1)
         {
            scroll_value = cell_data[y_value].data[0] >> 16;
         }
         else
         {
            if (info->titan_which_layer == TITAN_NBG0)
               scroll_value = cell_data[y_value].data[0] >> 16;//reload cell data per line for sonic 2, 2 player mode
            else if (info->titan_which_layer == TITAN_NBG1)
               scroll_value = cell_data[y_value].data[1] >> 16;
         }

         y += scroll_value;
         y &= 0x1FF;
      }

      Y=y;

      if (vdp2_interlace)
         info->LoadLineParams(info, &sinfo, j / 2, lines);
      else
         info->LoadLineParams(info, &sinfo, j, lines);

      if (!info->enable)
         continue;

      /* another band's line */
      if (j < band_y0)
      {
         output_y++;
         continue;
      }

      /* layer-line reuse (vidsoftkeep.c): nothing this line reads changed
       * since the last field drew it, so its Titan row was kept; the cell
       * cache starts afresh after it. A row kept but for its ends (the layer
       * moved) has those drawn, as the spans a window lets through. */
      keep_ends = VidsoftKeepRow(info, output_y, Y, linescrollx);
      if (keep_ends == NULL)
      {
         sinfo.oldcellcheck = -1;
         output_y++;
         continue;
      }

      {
         /* Loop invariants for this line, hoisted out of the pixel loop. With
          * no window enabled TestBothWindow() gives the same answer for every
          * pixel, and with no horizontal zoom the float x step is exact. */
         const int layer_win_fixed = (info->wctl & 0x2a) == 0;
         const int layer_win_pass = !(info->wctl & 0x80);
         const int cc_wctl = regs->WCTLD >> 8;
         const int cc_win_fixed = (cc_wctl & 0x2a) == 0;
         const int cc_win_pass = !(cc_wctl & 0x80);
         /* window tests per line instead of per pixel (where they can be) */
         const u8 *win_tab = layer_win_fixed ? NULL : VidsoftWinTable(info->wctl, clip, j, vdp2width, vidsoft_win_buf[vidsoft_slot][info->titan_which_layer][0]);
         const u8 *cc_tab = cc_win_fixed ? NULL : VidsoftWinTable(cc_wctl, colorcalcwindow, j, vdp2width, vidsoft_win_buf[vidsoft_slot][info->titan_which_layer][1]);
         const int zoom_x = info->coordincx != 1.0f;
         const int post_calc = info->PostPixelFetchCalc == &DoNothing ? 0 :
                               info->PostPixelFetchCalc == &DoColorOffset ? 1 : 2;
         const int layer = info->titan_which_layer;
         const u32 meta_base = TitanPackMeta(0, info->linescreen, info->titan_shadow_type, info->titan_shadow_enabled);
         struct PixelData *titan_line = TitanGetLayerLine(layer, output_y);
         const int skip_line = layer_win_fixed && !layer_win_pass;
         /* A line that is still stale from an earlier frame gets every pixel
          * written (zero where nothing is drawn) instead of being cleared first */
         /* (a row kept but for its ends: on the fast path below, and not claimed again) */
         const int ends = keep_ends != vidsoft_keep_draw;
         const int fresh = skip_line || ends ? 0 : TitanClaimLayerLine(layer, output_y);
         /* Fast path: without mosaic. Unzoomed, x advances
          * by one per pixel, so the line splits into runs inside one 8-pixel
          * block (split further where x wraps) that share tile data, row and
          * flip; zoomed, x is computed per pixel and the tile lookup is redone
          * only when x enters a new block. Vdp2MapCalcXY() is still called at
          * the start of each block, keeping its tile state exactly as before. A
          * layer window only selects which spans of the line are drawn. */
         const int fast = !info->isbitmap && info->mosaicxmask == 1 &&
                          ((sinfo.xmask & (sinfo.xmask + 1)) == 0);
         /* the cell scroll column a bitmap's pixels are in (bm_vcs) */
         int vcs_x_cell = -1;
         u32 vcs_cur = 0;

         if (fast && !skip_line)
         {
            const int colormode = Vdp2Internal.ColorMode;
            /* the spans to draw: a window's, or a kept row's ends (its window lets every dot
               through) */
            const u8 *const span_tab = ends ? keep_ends : win_tab;
            int start = 0, end = vdp2width;
            for (;;)
            {
               if (!layer_win_fixed || ends)
               {
                  /* the next span the window lets through; pixels it hides
                   * are transparent, as in the per-pixel path */
                  while (start < vdp2width && !WIN_AT(span_tab, info->wctl, clip, start, j))
                  {
                     if (fresh)
                     {
                        titan_line[start].pixel = 0;
                        titan_line[start].meta = 0;
                     }
                     start++;
                  }
                  if (start >= vdp2width)
                     break;
                  end = start + 1;
                  while (end < vdp2width && WIN_AT(span_tab, info->wctl, clip, end, j))
                     end++;
               }
#define SCROLL_LINE(FN) FN(colormode, info, &sinfo, regs, ram, color_ram, titan_line, linescrollx, Y, j, fresh, meta_base, post_calc, cc_win_fixed, cc_win_pass, cc_wctl, colorcalcwindow, cc_tab, start, end)
#define SCROLL_ZOOM(FN) FN(colormode, info, &sinfo, regs, ram, color_ram, titan_line, linescrollx, Y, j, fresh, meta_base, post_calc, cc_win_fixed, cc_win_pass, cc_wctl, colorcalcwindow, cc_tab, start, end, mosaic_x)
               if (zoom_x)
                  switch (info->colornumber)
                  {
                  case 0: SCROLL_ZOOM(Vdp2DrawScrollZoom4bpp); break;
                  case 1: SCROLL_ZOOM(Vdp2DrawScrollZoom8bpp); break;
                  case 2: SCROLL_ZOOM(Vdp2DrawScrollZoom16bppPal); break;
                  case 3: SCROLL_ZOOM(Vdp2DrawScrollZoom16bppRGB); break;
                  case 4: SCROLL_ZOOM(Vdp2DrawScrollZoom32bpp); break;
                  default:
                     Vdp2DrawScrollLineZoom(info->colornumber, colormode, info, &sinfo, regs, ram, color_ram, titan_line, linescrollx, Y, j, fresh, meta_base, post_calc, cc_win_fixed, cc_win_pass, cc_wctl, colorcalcwindow, cc_tab, start, end, mosaic_x);
                     break;
                  }
               else
               switch (info->colornumber)
               {
               case 0: SCROLL_LINE(Vdp2DrawScrollLine4bpp); break;
               case 1: SCROLL_LINE(Vdp2DrawScrollLine8bpp); break;
               case 2: SCROLL_LINE(Vdp2DrawScrollLine16bppPal); break;
               case 3: SCROLL_LINE(Vdp2DrawScrollLine16bppRGB); break;
               case 4: SCROLL_LINE(Vdp2DrawScrollLine32bpp); break;
               default: // other formats draw nothing, but the line still has to be walked
                  Vdp2DrawScrollLineFast(info->colornumber, colormode, info, &sinfo, regs, ram, color_ram, titan_line, linescrollx, Y, j, fresh, meta_base, post_calc, cc_win_fixed, cc_win_pass, cc_wctl, colorcalcwindow, cc_tab, start, end);
                  break;
               }
#undef SCROLL_LINE
#undef SCROLL_ZOOM
               if (end >= vdp2width)
                  break;
               start = end;
            }
         }
         else
         for (i = skip_line ? vdp2width : 0; i < vdp2width; i++)
         {
            u32 color, dot, pixel;
            int priority;

            // See if screen position is clipped, if it isn't, continue
            if (!layer_win_fixed && !WIN_AT(win_tab, info->wctl, clip, i, j))
               goto transparent;

            if (zoom_x)
               x = info->titan_which_layer != TITAN_RBG0 ?
                   info->x + ((info->linexfrac + mosaic_x[i] * (int)(info->coordincx * 256.0f)) >> 8) :
                   info->x + (int)(((u32)info->linexfrac + (u32)mosaic_x[i] * (u32)(int)(info->coordincx * 65536.0f)) >> 16);
            else
               x = info->x + mosaic_x[i];
            x &= sinfo.xmask;

            if (linescrollx) {
               x += linescrollx;
               /* at the bitmap's or the map's width (Grandia packs its movie's
                  352-pixel lines into a 512-wide bitmap with line scroll) */
               x &= sinfo.xmask;
            }

            // Fetch Pixel, if it isn't transparent, continue
            if (!info->isbitmap)
            {
               // Tile
               y=Y;
               Vdp2MapCalcXY(info, &x, &y, &sinfo, regs, ram);
            }
            else if (bm_vcs)
            {
               if ((x >> 3) != vcs_x_cell)
               {
                  vcs_x_cell = x >> 3;
                  vcs_cur = vcs_cell[(i + 7) >> 3];
               }
               y = ((linescrolly_fix[j & 511] + vcs_cur) >> 8) & sinfo.ymask;
            }

            charaddr = info->charaddr;
            paladdr = info->paladdr;

            if (!Vdp2FetchPixel(info, x, y, &color, &dot, ram, charaddr, paladdr,color_ram))
               goto transparent;

            priority = info->priority;

            //per-pixel priority is on
            if (info->specialprimode == 2)
            {
               priority = info->priority & 0xE;

               if (info->specialfunction & 1)
               {
                  if (PixelIsSpecialPriority(info->specialcode,dot))
                  {
                     priority |= 1;
                  }
               }
            }

            if (priority == 0)
               goto transparent;

            // Apply color offset and color calculation/special color calculation
            // and then continue.
            // We almost need to know well ahead of time what the top
            // and second pixel is in order to work this.
            {
               u8 alpha;
               /* if we're in the valid area of the color calculation window, don't do color calculation */
               if (cc_win_fixed ? !cc_win_pass : !WIN_AT(cc_tab, cc_wctl, colorcalcwindow, i, j))
                  alpha = 0x3F;
               else
                  alpha = GetAlpha(info, color, dot);

               pixel = COLSAT2YAB32(alpha, color);
               if (post_calc == 1)
                  pixel = DoColorOffset(info, pixel);
               else if (post_calc == 2)
                  pixel = info->PostPixelFetchCalc(info, pixel);

               // same as TitanPutPixel()
               titan_line[i].pixel = pixel;
               titan_line[i].meta = meta_base | TitanPackMeta(priority, 0, 0, 0);
               continue;
            }

transparent:
            if (fresh)
            {
               titan_line[i].pixel = 0;
               titan_line[i].meta = 0;
            }
         }

         /* This line holds only this layer's pixels, so tell the compositor
          * the highest priority it can contain: the layer priority, or with
          * special priority per tile/pixel, that with the low bit set */
         if (fresh)
            TitanSetLineMaxPriority(layer, output_y, info->specialprimode == 0 ? info->priority :
                                                     info->specialprimode <= 2 ? (info->priority | 1) : 7);
      }
      output_y++;
   }    
   if (last)
   {
      if (vidsoft_band_y0 >= 0)
         VidsoftKeepDrawnLater(info, ram);   /* a band worker: once every band is drawn */
      else
         VidsoftKeepDrawn(info, ram);
   }
}

static void FASTCALL Vdp2DrawScroll(vdp2draw_struct *info, Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data)
{
   int y0 = -1, y1, last;
   if (vidsoft_band_y0 < 0 && VidsoftBandTest() <= 0)
   {
      Vdp2DrawScrollBand(info, lines, regs, ram, color_ram, cell_data, 0, vdp2height, 1);
      return;
   }
   while (VidsoftNextBand(vdp2height, &y0, &y1, &last))
   {
      vdp2draw_struct band = *info;
      Vdp2DrawScrollBand(&band, lines, regs, ram, color_ram, cell_data, y0, y1, last);
      if (last)
         *info = band;   /* the state the whole frame leaves */
   }
}

//////////////////////////////////////////////////////////////////////////////

void Rbg0PutHiresPixel(vdp2draw_struct *info, u32 color, u32 dot, int i, int j)
{
   u32 pixel = info->PostPixelFetchCalc(info, COLSAT2YAB32(GetAlpha(info, color, dot), color));
   int x_pos = i * 2;
   TitanPutPixel(info->priority, x_pos, j, pixel, info->linescreen, info);
   TitanPutPixel(info->priority, x_pos + 1, j, pixel, info->linescreen, info);
}

//////////////////////////////////////////////////////////////////////////////

void Rbg0PutPixel(vdp2draw_struct *info, u32 color, u32 dot, int i, int j)
{
   if (vdp2_x_hires)
   {
      Rbg0PutHiresPixel(info, color, dot, i, j);
   }
   else
      TitanPutPixel(info->priority, i, j, info->PostPixelFetchCalc(info, COLSAT2YAB32(GetAlpha(info, color, dot), color)), info->linescreen, info);
}

//////////////////////////////////////////////////////////////////////////////

/* 1 when the coefficients are read once a line: per dot only from colour
   RAM (CRKTE) or from a VRAM bank set to coefficient data (RDBS 1); an
   undivided bank takes its first half's setting (as Mednafen) */
int Rbg0CheckRam(Vdp2* regs)
{
   const u16 r = regs->RAMCTL;
   const int a0 = (r & 3) == 1, b0 = ((r >> 4) & 3) == 1;
   const int a1 = (r & 0x100) ? ((r >> 2) & 3) == 1 : a0;
   const int b1 = (r & 0x200) ? ((r >> 6) & 3) == 1 : b0;
   if (r & 0x8000)
      return 0;
   return !(a0 || a1 || b0 || b1);
}

/* The coefficient read of Vdp2ReadCoefficientFP() (vidshared.h), inlined:
 * the rotation loop below does it for every dot. cram is Vdp2CoefCram,
 * held by the caller so the loop keeps it in a register */
static INLINE __attribute__((always_inline)) void Vdp2ReadCoefficientFPInline(vdp2rotationparameterfp_struct *parameter, u32 addr, u8 *ram, u8 *cram)
{
   fixed32 k;
   if (parameter->coefmode == 3)
   {
      Vdp2ReadCoefficientFP(parameter, addr, ram);
      return;
   }
   if (parameter->coefdatasize == 2)
   {
      s32 i;
      addr &= 0x7FFFE;
      i = cram ? T2ReadWord(cram, 0x800 | (addr & 0x7FE)) : T1ReadWord(ram, addr);
      parameter->msb = (i >> 15) & 0x1;
      k = (signed) ((i & 0x7FFF) | (i & 0x4000 ? 0xFFFFC000 : 0x00000000)) * 64;
   }
   else
   {
      s32 i;
      addr &= 0x7FFFC;
      i = cram ? ((u32)T2ReadWord(cram, 0x800 | (addr & 0x7FC)) << 16) | T2ReadWord(cram, 0x800 | ((addr + 2) & 0x7FE))
               : T1ReadLong(ram, addr);
      parameter->linescreen = (i >> 24) & 0x7F;
      parameter->msb = (i >> 31) & 0x1;
      k = (signed) ((i & 0x00FFFFFF) | (i & 0x00800000 ? 0xFF800000 : 0x00000000));
   }
   switch (parameter->coefmode)
   {
      case 0: parameter->kx = parameter->ky = k; break;
      case 1: parameter->kx = k; break;
      default: parameter->ky = k; break;
   }
}

/* State of one line of Vdp2DrawRotationFP()'s coefficient loop */
struct RotCoefLine
{
   vdp2draw_struct *info;
   vdp2rotationparameterfp_struct *p, *p2;
   screeninfo_struct *sinfo, *sinfo2;
   Vdp2 *regs;
   u8 *ram, *color_ram;
   clipping_struct *clip, *rpwindow;
   const u8 *wintab, *rptab;        /* per-line window tables, or NULL (see VidsoftWinTable) */
   int userpwindow;
   fixed32 Xsp, Ysp, Xsp2, Ysp2;   /* the per-line part of the rotated position */
   u32 coefy, rcoefy, coefy2, rcoefy2;
   u32 *dotlc;
   int dotlc_en, dotlc_en2;
   u32 dotlc_word, dotlc_last, dotlc_color;
   int j;
};

/* One line of the coefficient loop of Vdp2DrawRotationFP(), for one colour
 * format (not hi-res). Same steps and results as the generic loop, with the
 * per-line terms hoisted (A*xmul + B*ymul + C*zmul, and dX*i kept as a running
 * sum, which is the same value modulo 2^32), the coefficient read, tile
 * lookup and pixel fetch inlined, and the pixel written straight into the
 * Titan line, claimed once, instead of through Rbg0PutPixel(). */
static INLINE __attribute__((always_inline)) void Vdp2DrawRotationCoefLine(const int colornumber, struct RotCoefLine *L)
{
   vdp2draw_struct *const info = L->info;
   vdp2rotationparameterfp_struct *const p = L->p, *const p2 = L->p2;
   u8 *const ram = L->ram, *const color_ram = L->color_ram;
   u8 *const coef_cram = Vdp2CoefCram;
   const int j = L->j;
   const int colormode = Vdp2Internal.ColorMode;
   const int win_fixed = (info->wctl & 0x2a) == 0, win_pass = !(info->wctl & 0x80);
   const int p2_coef = p2 != NULL && p2->coefenab;
   const int priority = info->priority;
   const int post_calc = info->PostPixelFetchCalc == &DoNothing ? 0 :
                         info->PostPixelFetchCalc == &DoColorOffset ? 1 : 2;
   const int layer = info->titan_which_layer;
   const u32 meta = TitanPackMeta(priority, info->linescreen, info->titan_shadow_type, info->titan_shadow_enabled);
   struct PixelData *line = NULL;
   u32 coefx = 0, rcoefx = 0, coefx2 = 0, rcoefx2 = 0;
   u32 dxi = 0, dyi = 0, dxi2 = 0, dyi2 = 0;
   int i;

   for (i = 0; i < rbg0width; i++)
   {
      u32 color, dot;
      int x, y;
      const u32 cdx = dxi, cdy = dyi, cdx2 = dxi2, cdy2 = dyi2;
      dxi += (u32)p->dX;
      dyi += (u32)p->dY;
      if (p2 != NULL)
      {
         dxi2 += (u32)p2->dX;
         dyi2 += (u32)p2->dY;
      }

      if (p->deltaKAx != 0)
      {
         Vdp2ReadCoefficientFPInline(p, p->coeftbladdr + (L->coefy + coefx + toint(rcoefx + L->rcoefy)) * p->coefdatasize, ram, coef_cram);
         coefx += toint(p->deltaKAx);
         rcoefx += decipart(p->deltaKAx);
      }
      if (p2_coef && (p2->deltaKAx != 0))
      {
         Vdp2ReadCoefficientFPInline(p2, p2->coeftbladdr + (L->coefy2 + coefx2 + toint(rcoefx2 + L->rcoefy2)) * p2->coefdatasize, ram, coef_cram);
         coefx2 += toint(p2->deltaKAx);
         rcoefx2 += decipart(p2->deltaKAx);
      }

      if (win_fixed ? !win_pass : !WIN_AT(L->wintab, info->wctl, L->clip, i, j))
         continue;

      if (((! L->userpwindow) && p->msb) || (L->userpwindow && (! WIN_AT(L->rptab, L->regs->WCTLD, L->rpwindow, i, j))))
      {
         if ((p2 == NULL) || (p2->coefenab && p2->msb)) continue;

         x = touint(mulfixed(p2->kx, (fixed32)((u32)L->Xsp2 + cdx2)) + p2->Xp);
         y = touint(mulfixed(p2->ky, (fixed32)((u32)L->Ysp2 + cdy2)) + p2->Yp);
         if (info->isbitmap)
            info->charaddr = info->bmcharaddr[1 - info->rotatenum];

         switch(p2->screenover) {
            case 1:
               if (!info->isbitmap && ((x > L->sinfo2->xmask) || (y > L->sinfo2->ymask)))
               {
                  Vdp2RotOverCell(info, p2, L->sinfo2, L->regs, &x, &y);
                  break;
               }
               /* fall through */
            case 0:
               x &= L->sinfo2->xmask;
               y &= L->sinfo2->ymask;
               break;
            case 2:
               if ((x > L->sinfo2->xmask) || (y > L->sinfo2->ymask)) continue;
               break;
            case 3:
               if ((x > 511) || (y > 511)) continue;
         }

         if (!info->isbitmap)
            Vdp2MapCalcXYFast(info, &x, &y, L->sinfo2, L->regs, ram);
      }
      else if (p->msb) continue;
      else
      {
         x = touint(mulfixed(p->kx, (fixed32)((u32)L->Xsp + cdx)) + p->Xp);
         y = touint(mulfixed(p->ky, (fixed32)((u32)L->Ysp + cdy)) + p->Yp);
         if (p2 != NULL && info->isbitmap)
            info->charaddr = info->bmcharaddr[info->rotatenum];

         switch(p->screenover) {
            case 1:
               if (!info->isbitmap && ((x > L->sinfo->xmask) || (y > L->sinfo->ymask)))
               {
                  Vdp2RotOverCell(info, p, L->sinfo, L->regs, &x, &y);
                  break;
               }
               /* fall through */
            case 0:
               x &= L->sinfo->xmask;
               y &= L->sinfo->ymask;
               break;
            case 2:
               if ((x > L->sinfo->xmask) || (y > L->sinfo->ymask)) continue;
               break;
            case 3:
               if ((x > 511) || (y > 511)) continue;
         }

         if (!info->isbitmap)
            Vdp2MapCalcXYFast(info, &x, &y, L->sinfo, L->regs, ram);
      }

      if (!Vdp2FetchPixelCN(colornumber, colormode, info, x, y, &color, &dot, ram, info->charaddr, info->paladdr, color_ram))
         continue;

      if (L->dotlc)
      {
         /* which parameter drew this pixel: the same test as above */
         const int use2 = ((! L->userpwindow) && p->msb) || (L->userpwindow && (! WIN_AT(L->rptab, L->regs->WCTLD, L->rpwindow, i, j)));
         u32 addr = L->dotlc_word;
         if (use2 ? L->dotlc_en2 : L->dotlc_en)
            addr = (L->dotlc_word & 0x780) | (use2 ? p2->linescreen : p->linescreen);
         if (addr != L->dotlc_last)
         {
            L->dotlc_last = addr;
            L->dotlc_color = COLSAT2YAB32(0x3F, Vdp2ColorRamGetColor(addr, color_ram));
         }
         L->dotlc[j * vdp2width + i] = L->dotlc_color;
      }

      if (priority == 0)
         continue;
      if (!line)
      {
         /* TitanPutPixel() clears a line that is stale from an earlier frame
          * on its first write */
         line = TitanGetLayerLine(layer, j);
         if (TitanClaimLayerLine(layer, j))
            memset(line, 0, sizeof(struct PixelData) * vdp2width);
      }
      {
         u32 pixel = COLSAT2YAB32(GetAlpha(info, color, dot), color);
         if (post_calc == 1)
            pixel = DoColorOffset(info, pixel);
         else if (post_calc == 2)
            pixel = info->PostPixelFetchCalc(info, pixel);
         line[i].pixel = pixel;
         line[i].meta = meta;
      }
   }
}

/* Vdp2ColorRamGetColorCM(), always inlined (the compiler kept it out of line
 * in the rotation loop, a call per pixel) */
static INLINE __attribute__((always_inline)) u32 Vdp2ColorRamGetColorCMI(const int colormode, u32 addr, const u8 *vdp2_color_ram)
{
   if (colormode == 0 || colormode == 1)
   {
      u32 tmp = T2ReadWord((u8 *)vdp2_color_ram, (addr << 1) & 0xFFF);
      return (((tmp & 0x1F) << 3) | ((tmp & 0x03E0) << 6) | ((tmp & 0x7C00) << 9)) | ((tmp & 0x8000) << 16);
   }
   if (colormode == 2)
      return T2ReadLong((u8 *)vdp2_color_ram, (addr << 2) & 0xFFF);
   return 0;
}

/* One line of the coefficient loop when every coefficient of the line is the
 * same (coefficients per line: deltaKAx == 0 for both parameters), without a
 * rotation parameter window or per-dot line colours: the line's parameter
 * (A, or B where A's coefficient MSB is set) is chosen once, as are the
 * screen-over rule and GetAlpha()'s rule, and the colour lookup is inlined.
 * Same steps and results as Vdp2DrawRotationCoefLine(). CN is the colour
 * format, BM 1 for a bitmap screen; colormode is passed through for the
 * colour lookup. Used by Panzer Dragoon, Shining Force III (bitmap) and
 * others for their rotating floors and backgrounds. HR 1 = hi-res: the
 * rotation is computed for rbg0width (half the screen's) pixels and each is
 * written to two Titan pixels, as Rbg0PutHiresPixel() does. */
static INLINE __attribute__((always_inline)) void Vdp2DrawRotationKLineBody(const int CN, const int BM, const int HR, const int colormode,
   vdp2draw_struct *info, vdp2rotationparameterfp_struct *q, screeninfo_struct *qs, fixed32 Xs, fixed32 Ys,
   Vdp2 *regs, u8 *ram, u8 *color_ram, const u8 *wintab, clipping_struct *clip, int j)
{
   const int win_fixed = (info->wctl & 0x2a) == 0, win_pass = !(info->wctl & 0x80);
   const int wctl = info->wctl;
   const int post_calc = info->PostPixelFetchCalc == &DoNothing ? 0 :
                         info->PostPixelFetchCalc == &DoColorOffset ? 1 : 2;
   const int layer = info->titan_which_layer;
   const u32 meta = TitanPackMeta(info->priority, info->linescreen, info->titan_shadow_type, info->titan_shadow_enabled);
   /* GetAlpha(), inlined: the mode and code are per screen, the special colour
    * function bit is per tile (Vdp2PatternAddr() sets it) */
   const int scmode = info->specialcolormode;
   const u8 alpha = info->alpha;
   const int specialcode = info->specialcode;
   const fixed32 kx = q->kx, ky = q->ky, Xp = q->Xp, Yp = q->Yp;
   const u32 dX = (u32)q->dX, dY = (u32)q->dY;
   const int over = q->screenover, xmask = qs->xmask, ymask = qs->ymask;
   const int transparent = info->transparencyenable;
   const int cellw = info->cellw, coloroffset = info->coloroffset;
   struct PixelData *line = NULL;
   u32 ax = (u32)Xs, ay = (u32)Ys;
   int i;

   for (i = 0; i < rbg0width; i++)
   {
      u32 color, dot, pixel;
      int x, y, a;
      const u32 cx = ax, cy = ay;
      ax += dX;
      ay += dY;

      if (win_fixed ? !win_pass : !WIN_AT(wintab, wctl, clip, i, j))
         continue;

      x = touint(mulfixed(kx, (fixed32)cx) + Xp);
      y = touint(mulfixed(ky, (fixed32)cy) + Yp);
      if (over == 0)
      {
         x &= xmask;
         y &= ymask;
      }
      else if (over == 2)
      {
         if ((x > xmask) || (y > ymask)) continue;
      }
      else if (over == 3)
      {
         if ((x > 511) || (y > 511)) continue;
      }
      else if (!BM && ((x > xmask) || (y > ymask)))
         Vdp2RotOverCell(info, q, qs, regs, &x, &y);
      else
      {
         x &= xmask;
         y &= ymask;
      }

      if (!BM)
         Vdp2MapCalcXYFast(info, &x, &y, qs, regs, ram);

      {
         const int charaddr = info->charaddr, paladdr = info->paladdr;
         if (CN == 0)
         {
            dot = T1ReadByte(ram, ((charaddr + ((y * cellw) + x) / 2) & 0x7FFFF));
            if (!(x & 0x1)) dot >>= 4;
            if (!(dot & 0xF) && transparent) continue;
            color = Vdp2ColorRamGetColorCMI(colormode, coloroffset + (paladdr | (dot & 0xF)), color_ram);
         }
         else if (CN == 1)
         {
            dot = T1ReadByte(ram, ((charaddr + (y * cellw) + x) & 0x7FFFF));
            if (!(dot & 0xFF) && transparent) continue;
            color = Vdp2ColorRamGetColorCMI(colormode, coloroffset + (paladdr | (dot & 0xFF)), color_ram);
         }
         else if (CN == 2)
         {
            dot = T1ReadWord(ram, ((charaddr + ((y * cellw) + x) * 2) & 0x7FFFF));
            if (!(dot & 0x7FF) && transparent) continue;
            color = Vdp2ColorRamGetColorCMI(colormode, coloroffset + dot, color_ram);
         }
         else if (CN == 3)
         {
            dot = T1ReadWord(ram, ((charaddr + ((y * cellw) + x) * 2) & 0x7FFFF));
            if (!(dot & 0x8000) && transparent) continue;
            color = COLSAT2YAB16(0, dot);
         }
         else /* CN == 4 */
         {
            dot = T1ReadLong(ram, ((charaddr + ((y * cellw) + x) * 4) & 0x7FFFF));
            if (!(dot & 0x80000000) && transparent) continue;
            color = COLSAT2YAB32(0, dot);
         }
      }

      if (!line)
      {
         /* TitanPutPixel() clears a line that is stale from an earlier frame
          * on its first write */
         line = TitanGetLayerLine(layer, j);
         if (TitanClaimLayerLine(layer, j))
            memset(line, 0, sizeof(struct PixelData) * vdp2width);
      }
      if ((scmode == 1 || scmode == 2) && !(info->specialcolorfunction & 1))
         a = 0x3F;
      else if (scmode == 2)
         a = (specialcode & (1 << ((dot & 0xF) >> 1))) ? alpha : 0x3F;
      else if (scmode == 3 && !(color & 0x80000000))
         a = 0x3F;
      else
         a = alpha;
      pixel = COLSAT2YAB32(a, color);
      if (post_calc == 1)
         pixel = DoColorOffset(info, pixel);
      else if (post_calc == 2)
         pixel = info->PostPixelFetchCalc(info, pixel);
      if (HR)
      {
         line[2 * i].pixel = line[2 * i + 1].pixel = pixel;
         line[2 * i].meta = line[2 * i + 1].meta = meta;
      }
      else
      {
         line[i].pixel = pixel;
         line[i].meta = meta;
      }
   }
}

#define ROT_KLINE_FN(NAME, CN, BM, HR) \
static void NAME(vdp2draw_struct *info, vdp2rotationparameterfp_struct *q, screeninfo_struct *qs, fixed32 Xs, fixed32 Ys, \
   Vdp2 *regs, u8 *ram, u8 *color_ram, const u8 *wintab, clipping_struct *clip, int j) \
{ \
   switch (Vdp2Internal.ColorMode) \
   { \
   case 0: Vdp2DrawRotationKLineBody(CN, BM, HR, 0, info, q, qs, Xs, Ys, regs, ram, color_ram, wintab, clip, j); break; \
   case 1: Vdp2DrawRotationKLineBody(CN, BM, HR, 1, info, q, qs, Xs, Ys, regs, ram, color_ram, wintab, clip, j); break; \
   case 2: Vdp2DrawRotationKLineBody(CN, BM, HR, 2, info, q, qs, Xs, Ys, regs, ram, color_ram, wintab, clip, j); break; \
   default: Vdp2DrawRotationKLineBody(CN, BM, HR, 3, info, q, qs, Xs, Ys, regs, ram, color_ram, wintab, clip, j); break; \
   } \
}
ROT_KLINE_FN(Vdp2RotKLine4bpp, 0, 0, 0)
ROT_KLINE_FN(Vdp2RotKLine8bpp, 1, 0, 0)
ROT_KLINE_FN(Vdp2RotKLine16bppPal, 2, 0, 0)
ROT_KLINE_FN(Vdp2RotKLine16bppRGB, 3, 0, 0)
ROT_KLINE_FN(Vdp2RotKLine32bpp, 4, 0, 0)
ROT_KLINE_FN(Vdp2RotKLine4bppBM, 0, 1, 0)
ROT_KLINE_FN(Vdp2RotKLine8bppBM, 1, 1, 0)
ROT_KLINE_FN(Vdp2RotKLine16bppPalBM, 2, 1, 0)
ROT_KLINE_FN(Vdp2RotKLine16bppRGBBM, 3, 1, 0)
ROT_KLINE_FN(Vdp2RotKLine32bppBM, 4, 1, 0)
/* hi-res: only the cases the hi-res games draw (Die Hard Arcade: 4bpp tiles;
 * Virtua Fighter 2, Fighters Megamix: 8bpp tiles) */
ROT_KLINE_FN(Vdp2RotKLineHr4bpp, 0, 0, 1)
ROT_KLINE_FN(Vdp2RotKLineHr8bpp, 1, 0, 1)
#undef ROT_KLINE_FN
/* by [bitmap][colour format] */
static void (*const vdp2_rot_kline[2][5])(vdp2draw_struct *, vdp2rotationparameterfp_struct *, screeninfo_struct *,
                                          fixed32, fixed32, Vdp2 *, u8 *, u8 *, const u8 *, clipping_struct *, int) = {
   { Vdp2RotKLine4bpp, Vdp2RotKLine8bpp, Vdp2RotKLine16bppPal, Vdp2RotKLine16bppRGB, Vdp2RotKLine32bpp },
   { Vdp2RotKLine4bppBM, Vdp2RotKLine8bppBM, Vdp2RotKLine16bppPalBM, Vdp2RotKLine16bppRGBBM, Vdp2RotKLine32bppBM } };

/* The values of one tile for Vdp2RotLeanLine() */
struct RotLeanTile
{
   u32 charaddr, fxy, alpha, meta;
   const u8 *tp;          /* the tile's 64 bytes (ROTLEAN_PAL) */
   const u32 *palp;       /* its 256 palette entries (ROTLEAN_PAL) */
   int kind;              /* ROTLEAN_SKIP (priority 0), ROTLEAN_PAL, ROTLEAN_ANY */
};
#define ROTLEAN_SKIP 0
#define ROTLEAN_PAL 1
#define ROTLEAN_ANY 2

static INLINE __attribute__((always_inline)) void Vdp2RotLeanTileVals(vdp2draw_struct *info, u8 *ram, struct RotLeanTile *t)
{
   /* GetAlpha() for special colour calculation mode 0 or 1 */
   const u32 a = (info->specialcolormode == 1 && !(info->specialcolorfunction & 1)) ? 0x3F : info->alpha;
   const u32 cb = info->charaddr & 0x7FFFF;
   t->charaddr = info->charaddr;
   t->fxy = ((info->flipfunction & 2) ? 0x38 : 0) | ((info->flipfunction & 1) ? 7 : 0);
   t->alpha = a << 24;
   t->meta = TitanPackMeta(info->priority, info->linescreen, info->titan_shadow_type, info->titan_shadow_enabled);
   t->tp = ram + cb;
   t->palp = vidsoft_pal + ((info->coloroffset + info->paladdr) & vidsoft_pal_mask);
   /* ROTLEAN_PAL: the tile doesn't wrap at the end of VRAM, so masking its
    * address once masks each pixel's; and with no bits under the dot in the
    * palette address and the colour RAM offset, coloroffset + (paladdr | dot)
    * is their sum + dot, whose entries don't wrap (the mask is 1023 or 2047) */
   t->kind = info->priority == 0 ? ROTLEAN_SKIP :
             (cb <= 0x7FFFF - 63 && !((info->coloroffset | info->paladdr) & 0xFF)) ? ROTLEAN_PAL : ROTLEAN_ANY;
}

/* Vdp2MapCalcXYFast()'s lookup of a new tile, out of the pixel loop */
static __attribute__((noinline)) void Vdp2RotLeanNewTile(vdp2draw_struct *info, screeninfo_struct *sinfo, Vdp2 *regs, u8 *ram,
   int x, int y, struct RotLeanTile *t)
{
   Vdp2MapCalcXYFast(info, &x, &y, sinfo, regs, ram);
   Vdp2RotLeanTileVals(info, ram, t);
}

/* For the layer-line reuse (vidsoftkeep.c): the tile lookup at (x, y) of a
 * rotated line, which leaves the cell cache as the pixel loop does there */
void VidsoftRotLookup(vdp2draw_struct *info, screeninfo_struct *sinfo, Vdp2 *regs, u8 *ram, int x, int y)
{
   struct RotLeanTile t;
   sinfo->oldcellcheck = -1;
   Vdp2RotLeanNewTile(info, sinfo, regs, ram, x, y, &t);
}

/* One line of the no-coefficient rotation loop of Vdp2DrawRotationFP() in the
 * case Sega Rally draws its road-side backgrounds in: 8bpp tiles of one cell,
 * scale 1.0, no window, special colour calculation mode 0 or 1, no colour
 * offset, and the palette built for this frame (vidsoft_pal). Same pixels and
 * the same tile lookup state as that loop: the same position (mulfixed() by
 * 1.0 is the identity, dX*i is a running sum, the same modulo 2^32) and mask;
 * the tile's values (character address, palette, flip, alpha and priority,
 * which special priority mode 1 sets per tile) are taken again when the
 * position enters another tile, which is when Vdp2MapCalcXY() looks one up.
 * The pixels of one tile are drawn by an inner loop that keeps its values in
 * registers: the tile number is (pos >> 19) & (mask >> 3), so the position
 * is still in the tile while the bits (mask >> 3) << 19 stay the same. */
static __attribute__((noinline)) void Vdp2RotLeanLine(vdp2draw_struct *info, vdp2rotationparameterfp_struct *p, screeninfo_struct *sinfo,
   fixed32 Xs, fixed32 Ys, Vdp2 *regs, u8 *ram, int j)
{
   const u32 dX = (u32)p->dX, dY = (u32)p->dY;
   const u32 xmask = sinfo->xmask, ymask = sinfo->ymask;
   const u32 xbits = (xmask >> 3) << 19, ybits = (ymask >> 3) << 19;
   const u32 opaque_zero = info->transparencyenable ? 0 : 0x100;
   const int width = rbg0width;
   struct PixelData *const line = TitanGetLayerLine(info->titan_which_layer, j);
   int claimed = 0;
   struct RotLeanTile t;
   u32 ax = (u32)Xs + (u32)p->Xp, ay = (u32)Ys + (u32)p->Yp;
   /* the tile values in info are this cache's last lookup's, or none are */
   int old = info->tilesrc == sinfo ? sinfo->oldcellcheck : -1;
   int i = 0;

   Vdp2RotLeanTileVals(info, ram, &t);
   while (i < width)
   {
      const u32 x = (ax >> 16) & xmask, y = (ay >> 16) & ymask;
      const int check = ((y >> 3) << 16) | (x >> 3);
      if (check != old)
      {
         Vdp2RotLeanNewTile(info, sinfo, regs, ram, x, y, &t);
         old = check;
      }
      if (claimed && t.kind == ROTLEAN_PAL)
      {
         /* the rest of the pixels in this tile */
         const u8 *const tp = t.tp;
         const u32 *const palp = t.palp;
         const u32 fxy = t.fxy, alpha = t.alpha, meta = t.meta;
         const u32 ax0 = ax, ay0 = ay;
         struct PixelData *out = line + i, *const end = line + width;
         do
         {
            const u32 dot = tp[(((ax >> 16) & 7) | ((ay >> 13) & 0x38)) ^ fxy];
            if (dot | opaque_zero)
            {
               out->pixel = alpha | (palp[dot] & 0xFFFFFF);
               out->meta = meta;
            }
            out++;
            ax += dX;
            ay += dY;
         } while (out < end && !(((ax ^ ax0) & xbits) | ((ay ^ ay0) & ybits)));
         i = out - line;
         continue;
      }
      /* one pixel */
      if (t.kind != ROTLEAN_SKIP)
      {
         const u32 dot = T1ReadByte(ram, (t.charaddr + ((((y & 7) << 3) | (x & 7)) ^ t.fxy)) & 0x7FFFF);
         if (dot | opaque_zero)
         {
            if (!claimed)
            {
               /* TitanPutPixel() clears a line that is stale from an earlier
                * frame on its first write */
               claimed = 1;
               if (TitanClaimLayerLine(info->titan_which_layer, j))
                  memset(line, 0, sizeof(struct PixelData) * vdp2width);
            }
            line[i].pixel = t.alpha | (vidsoft_pal[(info->coloroffset + (info->paladdr | dot)) & vidsoft_pal_mask] & 0xFFFFFF);
            line[i].meta = t.meta;
         }
      }
      ax += dX;
      ay += dY;
      i++;
   }
}

/* Draws the display lines [band_y0, band_y1) of a rotation screen, the earlier lines walked for
   what they carry (the start coordinates, the coefficient table row, the line colour table
   address, the line window addresses) and not drawn; as Vdp2DrawScrollBand. parameter is
   rewritten as coefficients are read: each band starts from a copy of the frame's */
static void FASTCALL Vdp2DrawRotationFPBand(vdp2draw_struct *info, vdp2rotationparameterfp_struct *parameter, Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data,
                                            int band_y0, int band_y1, int last)
{
   int i, j;
   u8 *const winbuf = vidsoft_win_buf[vidsoft_slot][info->titan_which_layer][0], *const rpbuf = vidsoft_win_buf[vidsoft_slot][info->titan_which_layer][1];
   const u8 *wintab = NULL, *rptab = NULL;
   int x, y;
   screeninfo_struct sinfo;
   vdp2rotationparameterfp_struct *p=&parameter[info->rotatenum];
   Vdp2CoefCram = (regs->RAMCTL & 0x8000) ? color_ram : NULL;
   clipping_struct clip[2];
   u32 linewnd0addr, linewnd1addr;

   clip[0].xstart = clip[0].ystart = clip[0].xend = clip[0].yend = 0;
   clip[1].xstart = clip[1].ystart = clip[1].xend = clip[1].yend = 0;
   ReadWindowData(info->wctl, clip, regs);
   linewnd0addr = linewnd1addr = 0;
   ReadLineWindowData(&info->islinewindow, info->wctl, &linewnd0addr, &linewnd1addr, regs);

   Vdp2ReadRotationTableFP(info->rotatenum, p, regs, ram);

   if (!p->coefenab)
   {
      fixed32 xmul, ymul, zmul;

      // Since coefficients aren't being used, we can simplify the drawing process
      // (as a scroll screen, which repeats: only where the display area does, or is never left)
      if (IsScreenRotatedFP(p) && (p->screenover == 0 || Vdp2RotStaysInside(info, p, &sinfo, regs)))
      {
         // No rotation: the start with its fraction, the coefficients the steps
         const fixed32 xs = mulfixed(p->kx, (p->Xst - p->Px)) + p->Px + p->Mx;
         const fixed32 ys = mulfixed(p->ky, (p->Yst - p->Py)) + p->Py + p->My;
         const int fracbits = info->titan_which_layer == TITAN_RBG0 ? 0 : 8;
         info->x = touint(xs);
         info->y = touint(ys);
         info->xfrac = decipart(xs) >> fracbits;
         info->yfrac = decipart(ys) >> fracbits;
         info->coordincx = tofloat(p->kx);
         info->coordincy = tofloat(p->ky);
      }
      else
      {
         GenerateRotatedVarFP(p, &xmul, &ymul, &zmul);

         // Do simple rotation
         CalculateRotationValuesFP(p);

         SetupScreenVars(info, &sinfo, info->PlaneAddr, regs);

         for (j = 0; j < vdp2height && j < band_y1; j++)
         {
            info->LoadLineParams(info, &sinfo, j, lines);
            ReadLineWindowClip(info->islinewindow, clip, &linewnd0addr, &linewnd1addr, ram, regs);
            if (j < band_y0)
            {
               /* another band's line */
               xmul += p->deltaXst;
               ymul += p->deltaYst;
               continue;
            }
            wintab = (info->wctl & 0x2a) && rbg0width <= 1024 ? VidsoftWinTable(info->wctl, clip, j, rbg0width, winbuf) : NULL;

            /* (the lean line knows no screen-over mode: for a line that never leaves the area) */
            if (!vdp2_x_hires && !info->isbitmap && info->colornumber == 1 && info->patternwh == 1 && info->cellw == 8 &&
                p->kx == tofixed(1) && p->ky == tofixed(1) && (info->wctl & 0xaa) == 0 && info->specialcolormode <= 1 &&
                info->PostPixelFetchCalc == &DoNothing && Vdp2Internal.ColorMode == vidsoft_pal_mode && color_ram == vidsoft_pal_src &&
                (p->screenover == 0 || Vdp2RotLineInside(p, &sinfo, Vdp2RotSum(p->A, xmul, p->B, ymul, p->C, zmul),
                                                         Vdp2RotSum(p->D, xmul, p->E, ymul, p->F, zmul))))
               Vdp2RotLeanLine(info, p, &sinfo, Vdp2RotSum(p->A, xmul, p->B, ymul, p->C, zmul),
                  Vdp2RotSum(p->D, xmul, p->E, ymul, p->F, zmul), regs, ram, j);
            /* The coefficient loop's per-line loops give the same pixels:
             * their running dX sum is mulfixed(dX, tofixed(i)) modulo 2^32,
             * and they test the position against the display area as this
             * loop does. They take the priority once per line, so not with
             * special priority mode 1 (a priority bit per tile). */
            else if (!vdp2_x_hires && info->colornumber <= 4 && info->priority != 0 && info->specialprimode != 1)
               vdp2_rot_kline[info->isbitmap ? 1 : 0][info->colornumber](info, p, &sinfo,
                  Vdp2RotSum(p->A, xmul, p->B, ymul, p->C, zmul), Vdp2RotSum(p->D, xmul, p->E, ymul, p->F, zmul),
                  regs, ram, color_ram, wintab, clip, j);
            else
            for (i = 0; i < rbg0width; i++)
            {
               u32 color, dot;

               if (!WIN_AT(wintab, info->wctl, clip, i, j))
                  continue;

               x = GenerateRotatedXPosFP(p, i, xmul, ymul, zmul);
               y = GenerateRotatedYPosFP(p, i, xmul, ymul, zmul);
               if (!Vdp2RotArea(info, p, &sinfo, regs, &x, &y))
                  continue;

               // Convert coordinates into graphics
               if (!info->isbitmap)
               {
                  // Tile
                  Vdp2MapCalcXY(info, &x, &y, &sinfo, regs, ram);
               }
 
               // Fetch pixel
               if (!Vdp2FetchPixel(info, x, y, &color, &dot, ram, info->charaddr,info->paladdr, color_ram))
               {
                  continue;
               }

               Rbg0PutPixel(info, color, dot, i, j);
            }
            xmul += p->deltaXst;
            ymul += p->deltaYst;
         }

         return;
      }
   }
   else
   {
      fixed32 xmul, ymul, zmul;
      u32 coefx, coefy;
      u32 rcoefx, rcoefy;
      u32 lineAddr = 0, lineColor, lineInc = 0;   /* set and read only with a line screen */
      u16 lineColorAddr;

      fixed32 xmul2 = 0, ymul2 = 0, zmul2 = 0;   /* set and read only with a second parameter */
      u32 coefx2, coefy2;
      u32 rcoefx2, rcoefy2;
      screeninfo_struct sinfo2;
      vdp2rotationparameterfp_struct *p2 = NULL;

      clipping_struct rpwindow[2];
      int userpwindow = 0;
      u32 *dotlc = NULL;          /* per-pixel line colours, see above */
      int dotlc_en = 0, dotlc_en2 = 0;
      u32 dotlc_word = 0, dotlc_last = 0xFFFFFFFF, dotlc_color = 0;
      int isrplinewindow = 0;
      u32 rplinewnd0addr = 0, rplinewnd1addr = 0;   /* set and read only with a rotation parameter window */

      if ((regs->RPMD & 3) == 2)
         p2 = &parameter[1 - info->rotatenum];
      else if ((regs->RPMD & 3) == 3)
      {
         ReadWindowData(regs->WCTLD, rpwindow, regs);
         rplinewnd0addr = rplinewnd1addr = 0;
         ReadLineWindowData(&isrplinewindow, regs->WCTLD, &rplinewnd0addr, &rplinewnd1addr, regs);
         userpwindow = 1;
         p2 = &parameter[1 - info->rotatenum];
      }

      GenerateRotatedVarFP(p, &xmul, &ymul, &zmul);

      // Rotation using Coefficient Tables(now this stuff just gets wacky. It
      // has to be done in software, no exceptions)
      CalculateRotationValuesFP(p);

      SetupScreenVars(info, &sinfo, p->PlaneAddr, regs);
      coefx = coefy = 0;
      rcoefx = 0;
      /* the table's start has a fraction too: the lines' steps add to it */
      rcoefy = p->coefenab ? decipart(p->KAst) : 0;

      if (p2 != NULL)
      {
         Vdp2ReadRotationTableFP(1 - info->rotatenum, p2, regs, ram);
         GenerateRotatedVarFP(p2, &xmul2, &ymul2, &zmul2);
         CalculateRotationValuesFP(p2);
         SetupScreenVars(info, &sinfo2, p2->PlaneAddr, regs);
         coefx2 = coefy2 = 0;
         rcoefx2 = 0;
         rcoefy2 = p2->coefenab ? decipart(p2->KAst) : 0;
      }

      if (Rbg0CheckRam(regs))//sonic r / all star baseball 97
      {
         if (p->coefenab && p->coefmode == 0)
         {
            p->deltaKAx = 0;
         }

         if (p2 && p2->coefenab && p2->coefmode == 0)
         {
            p2->deltaKAx = 0;
         }
      }

      if (info->linescreen)
      {
         if ((info->rotatenum == 0) && (regs->KTCTL & 0x10))
            info->linescreen = 2;
         else if (regs->KTCTL & 0x1000)
            info->linescreen = 3;
         if (regs->VRSIZE & 0x8000)
            lineAddr = (regs->LCTA.all & 0x7FFFF) << 1;
         else
            lineAddr = (regs->LCTA.all & 0x3FFFF) << 1;

         lineInc = regs->LCTA.part.U & 0x8000 ? 2 : 0;

         /* the coefficient's line colour bits replace the low 7 bits of the
            line colour table's address; with per-dot coefficients that is
            per pixel */
         if (info->linescreen > 1 && vidsoft_rotation_dot_linecolor &&
             (p->deltaKAx != 0 || (p2 != NULL && p2->coefenab && p2->deltaKAx != 0)))
         {
            const int a_is_p = p == &parameter[0];
            dotlc = TitanGetDotLineColors(info->rotatenum);
            if (dotlc)
            {
               dotlc_en = (regs->KTCTL & (a_is_p ? 0x10 : 0x1000)) != 0;
               dotlc_en2 = (regs->KTCTL & (a_is_p ? 0x1000 : 0x10)) != 0;
               info->linescreen = TITAN_LINESCREEN_DOT + info->rotatenum;
            }
         }
      }

      for (j = 0; j < rbg0height && j < band_y1; j++)
      {
         if (p->deltaKAx == 0)
         {
            Vdp2ReadCoefficientFP(p,
                                  p->coeftbladdr +
                                  (coefy + touint(rcoefy)) *
                                  p->coefdatasize, ram);
         }
         if ((p2 != NULL) && p2->coefenab && (p2->deltaKAx == 0))
         {
            Vdp2ReadCoefficientFP(p2,
                                  p2->coeftbladdr +
                                  (coefy2 + touint(rcoefy2)) *
                                  p2->coefdatasize, ram);
         }

         if (dotlc)
         {
            dotlc_word = T1ReadWord(ram, lineAddr) & 0x7FF;
            lineAddr += lineInc;
         }
         else if (info->linescreen > 1)
         {
            lineColorAddr = (T1ReadWord(ram, lineAddr) & 0x780) | p->linescreen;
            lineColor = Vdp2ColorRamGetColor(lineColorAddr, color_ram);
            lineAddr += lineInc;
            if (j >= band_y0)
               TitanPutLineHLine(info->linescreen, j, COLSAT2YAB32(0x3F, lineColor));
         }

         info->LoadLineParams(info, &sinfo, j, lines);
         ReadLineWindowClip(info->islinewindow, clip, &linewnd0addr, &linewnd1addr, ram, regs);

         if (userpwindow)
            ReadLineWindowClip(isrplinewindow, rpwindow, &rplinewnd0addr, &rplinewnd1addr, ram, regs);

         /* another band's line */
         if (j < band_y0)
            goto rot_next_line;

         wintab = (info->wctl & 0x2a) && rbg0width <= 1024 ? VidsoftWinTable(info->wctl, clip, j, rbg0width, winbuf) : NULL;
         rptab = userpwindow && rbg0width <= 1024 ? VidsoftWinTable(regs->WCTLD, rpwindow, j, rbg0width, rpbuf) : NULL;

         /* hi-res, coefficients per line (as below), 4bpp or 8bpp tiles, and a
          * rotation parameter window, if any, the same along the line: one
          * parameter for the line, chosen as the loop below chooses it per
          * pixel; the per-line loop for half the width, each pixel written
          * twice. Not with special priority mode 1: the priority is per tile,
          * which that loop takes once per line. */
         if (vdp2_x_hires && p->deltaKAx == 0 && (p2 == NULL || !p2->coefenab || p2->deltaKAx == 0) && !dotlc &&
             !info->isbitmap && info->colornumber <= 1 && info->priority != 0 && info->specialprimode != 1 &&
             (!userpwindow || (rptab != NULL && !memchr(rptab, !rptab[0], rbg0width))))
         {
            void (*const hr)(vdp2draw_struct *, vdp2rotationparameterfp_struct *, screeninfo_struct *, fixed32, fixed32,
                             Vdp2 *, u8 *, u8 *, const u8 *, clipping_struct *, int) =
               info->colornumber == 0 ? Vdp2RotKLineHr4bpp : Vdp2RotKLineHr8bpp;
            if (userpwindow ? rptab[0] : !p->msb)
            {
               if (!p->msb)
                  hr(info, p, &sinfo, Vdp2RotSum(p->A, xmul, p->B, ymul, p->C, zmul),
                     Vdp2RotSum(p->D, xmul, p->E, ymul, p->F, zmul), regs, ram, color_ram, wintab, clip, j);
            }
            else if (p2 != NULL && !(p2->coefenab && p2->msb))
               hr(info, p2, &sinfo2, Vdp2RotSum(p2->A, xmul2, p2->B, ymul2, p2->C, zmul2),
                  Vdp2RotSum(p2->D, xmul2, p2->E, ymul2, p2->F, zmul2), regs, ram, color_ram, wintab, clip, j);
         }
         else if (!vdp2_x_hires)
         {
            struct RotCoefLine L;
            L.info = info; L.p = p; L.p2 = p2; L.sinfo = &sinfo; L.sinfo2 = &sinfo2;
            L.regs = regs; L.ram = ram; L.color_ram = color_ram;
            L.clip = clip; L.rpwindow = rpwindow; L.userpwindow = userpwindow;
            L.wintab = wintab; L.rptab = rptab;
            L.Xsp = Vdp2RotSum(p->A, xmul, p->B, ymul, p->C, zmul);
            L.Ysp = Vdp2RotSum(p->D, xmul, p->E, ymul, p->F, zmul);
            L.Xsp2 = L.Ysp2 = 0;
            L.coefy2 = L.rcoefy2 = 0;
            if (p2 != NULL)
            {
               L.Xsp2 = Vdp2RotSum(p2->A, xmul2, p2->B, ymul2, p2->C, zmul2);
               L.Ysp2 = Vdp2RotSum(p2->D, xmul2, p2->E, ymul2, p2->F, zmul2);
               L.coefy2 = coefy2; L.rcoefy2 = rcoefy2;
            }
            L.coefy = coefy; L.rcoefy = rcoefy;
            L.dotlc = dotlc; L.dotlc_en = dotlc_en; L.dotlc_en2 = dotlc_en2;
            L.dotlc_word = dotlc_word; L.dotlc_last = dotlc_last; L.dotlc_color = dotlc_color;
            L.j = j;
            /* (priority 0 draws nothing but still walks the tiles, whose
             * lookup state carries over: left to the full loop) */
            if (p->deltaKAx == 0 && (p2 == NULL || !p2->coefenab || p2->deltaKAx == 0) && !dotlc && !userpwindow &&
                info->colornumber <= 4 && info->priority != 0)
            {
               /* coefficients per line: one parameter for the whole line */
               vdp2rotationparameterfp_struct *q = NULL;
               screeninfo_struct *qs = NULL;
               fixed32 Xs = 0, Ys = 0;
               if (!p->msb)
               {
                  q = p; qs = &sinfo; Xs = L.Xsp; Ys = L.Ysp;
               }
               else if (p2 != NULL && !(p2->coefenab && p2->msb))
               {
                  q = p2; qs = &sinfo2; Xs = L.Xsp2; Ys = L.Ysp2;
               }
               /* (layer-line reuse, vidsoftkeep.c: 1 = the row was kept) */
               if (q != NULL && p2 != NULL && info->isbitmap)
                  info->charaddr = info->bmcharaddr[q == p ? info->rotatenum : 1 - info->rotatenum];
               if (q != NULL && !VidsoftKeepRot(info, q, qs, Xs, Ys, regs, ram, wintab, j))
                  vdp2_rot_kline[info->isbitmap ? 1 : 0][info->colornumber](info, q, qs, Xs, Ys, regs, ram, color_ram, wintab, clip, j);
            }
            else
            switch (info->colornumber)
            {
               case 0: Vdp2DrawRotationCoefLine(0, &L); break;
               case 1: Vdp2DrawRotationCoefLine(1, &L); break;
               case 2: Vdp2DrawRotationCoefLine(2, &L); break;
               case 3: Vdp2DrawRotationCoefLine(3, &L); break;
               case 4: Vdp2DrawRotationCoefLine(4, &L); break;
               default: Vdp2DrawRotationCoefLine(info->colornumber, &L); break;
            }
            dotlc_last = L.dotlc_last; dotlc_color = L.dotlc_color;
         }
         else
         for (i = 0; i < rbg0width; i++)
         {
            u32 color, dot;

            if (p->deltaKAx != 0)
            {
               Vdp2ReadCoefficientFP(p,
                                     p->coeftbladdr +
                                     (coefy + coefx + toint(rcoefx + rcoefy)) *
                                     p->coefdatasize, ram);
               coefx += toint(p->deltaKAx);
               rcoefx += decipart(p->deltaKAx);
            }
            if ((p2 != NULL) && p2->coefenab && (p2->deltaKAx != 0))
            {
               Vdp2ReadCoefficientFP(p2,
                                     p2->coeftbladdr +
                                     (coefy2 + coefx2 + toint(rcoefx2 + rcoefy2)) *
                                     p2->coefdatasize, ram);
               coefx2 += toint(p2->deltaKAx);
               rcoefx2 += decipart(p2->deltaKAx);
            }

            if (!WIN_AT(wintab, info->wctl, clip, i, j))
               continue;

            if (((! userpwindow) && p->msb) || (userpwindow && (! WIN_AT(rptab, regs->WCTLD, rpwindow, i, j))))
            {
               if ((p2 == NULL) || (p2->coefenab && p2->msb)) continue;

               x = GenerateRotatedXPosFP(p2, i, xmul2, ymul2, zmul2);
               y = GenerateRotatedYPosFP(p2, i, xmul2, ymul2, zmul2);
               if (info->isbitmap)
                  info->charaddr = info->bmcharaddr[1 - info->rotatenum];

               if (!Vdp2RotArea(info, p2, &sinfo2, regs, &x, &y))
                  continue;

               // Convert coordinates into graphics
               if (!info->isbitmap)
               {
                  // Tile
                  Vdp2MapCalcXY(info, &x, &y, &sinfo2, regs, ram);
               }
            }
            else if (p->msb) continue;
            else
            {
               x = GenerateRotatedXPosFP(p, i, xmul, ymul, zmul);
               y = GenerateRotatedYPosFP(p, i, xmul, ymul, zmul);
               if (p2 != NULL && info->isbitmap)
                  info->charaddr = info->bmcharaddr[info->rotatenum];

               if (!Vdp2RotArea(info, p, &sinfo, regs, &x, &y))
                  continue;

               // Convert coordinates into graphics
               if (!info->isbitmap)
               {
                  // Tile
                  Vdp2MapCalcXY(info, &x, &y, &sinfo, regs, ram);
               }
            }

            // Fetch pixel
            if (!Vdp2FetchPixel(info, x, y, &color, &dot, ram, info->charaddr, info->paladdr, color_ram))
            {
               continue;
            }

            if (dotlc)
            {
               /* which parameter drew this pixel: the same test as above */
               const int use2 = ((! userpwindow) && p->msb) || (userpwindow && (! WIN_AT(rptab, regs->WCTLD, rpwindow, i, j)));
               u32 addr = dotlc_word;
               if (use2 ? dotlc_en2 : dotlc_en)
                  addr = (dotlc_word & 0x780) | (use2 ? p2->linescreen : p->linescreen);
               if (addr != dotlc_last)
               {
                  dotlc_last = addr;
                  dotlc_color = COLSAT2YAB32(0x3F, Vdp2ColorRamGetColor(addr, color_ram));
               }
               if (vdp2_x_hires)
                  dotlc[j * vdp2width + i * 2] = dotlc[j * vdp2width + i * 2 + 1] = dotlc_color;
               else
                  dotlc[j * vdp2width + i] = dotlc_color;
            }

            Rbg0PutPixel(info, color, dot, i, j);
         }
      rot_next_line:
         xmul += p->deltaXst;
         ymul += p->deltaYst;
         coefx = 0;
         rcoefx = 0;
         coefy += toint(p->deltaKAst);
         rcoefy += decipart(p->deltaKAst);

         if (p2 != NULL)
         {
            xmul2 += p2->deltaXst;
            ymul2 += p2->deltaYst;
            if (p2->coefenab)
            {
               coefx2 = 0;
               rcoefx2 = 0;
               coefy2 += toint(p2->deltaKAst);
               rcoefy2 += decipart(p2->deltaKAst);
            }
         }
      }
      return;
   }

   Vdp2DrawScrollBand(info, lines, regs, ram, color_ram, cell_data, band_y0, band_y1, last);
}

static void FASTCALL Vdp2DrawRotationFP(vdp2draw_struct *info, vdp2rotationparameterfp_struct *parameter, Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data)
{
   int y0 = -1, y1, h, last;
   if (vidsoft_band_y0 < 0 && VidsoftBandTest() <= 0)
   {
      Vdp2DrawRotationFPBand(info, parameter, lines, regs, ram, color_ram, cell_data, 0, INT_MAX, 1);
      return;
   }
   h = vdp2height > rbg0height ? vdp2height : rbg0height;
   while (VidsoftNextBand(h, &y0, &y1, &last))
   {
      vdp2draw_struct band = *info;
      vdp2rotationparameterfp_struct bandp[2];
      bandp[0] = parameter[0];
      bandp[1] = parameter[1];
      /* interlaced, the layer's lines are a field's (compositing reads row
         y / 2 for display line y): the band's rows are half its lines */
      const int r0 = vdp2_interlace ? y0 / 2 : y0;
      const int r1 = last ? INT_MAX : vdp2_interlace ? y1 / 2 : y1;
      Vdp2DrawRotationFPBand(&band, bandp, lines, regs, ram, color_ram, cell_data, r0, r1, last);
      if (last)
      {
         /* the state the whole frame leaves (VidsoftKeepRotDrawn and the caller read it) */
         *info = band;
         parameter[0] = bandp[0];
         parameter[1] = bandp[1];
      }
   }
}

//////////////////////////////////////////////////////////////////////////////

/* The back screen's display lines [y0, y1) */
static void Vdp2DrawBackScreenBand(int y0, int y1)
{
   int i, j;
   if (y1 > vdp2height)
      y1 = vdp2height;

   // Only draw black if TVMD's DISP and BDCLMD bits are cleared
   if ((vidsoft_render_regs.TVMD & 0x8000) == 0 && (vidsoft_render_regs.TVMD & 0x100) == 0)
   {
      // Draw Black
      for (j = y0; j < y1; j++)
         TitanPutBackHLine(j, COLSAT2YAB32(0x3F, 0));
   }
   else
   {
      // Draw Back Screen
      u32 scrAddr;
      u16 dot;
      vdp2draw_struct info = { 0 };
      /* its ratio, for the screen over it when the ratios are the second screen's */
      const int alpha = (vidsoft_render_regs.CCCTL & 0x200) ? ((~(vidsoft_render_regs.CCRLB >> 8) & 0x1F) << 1) + 1 : 0x3F;

      ReadVdp2ColorOffset(&vidsoft_render_regs, &info, (1 << 5), 0);

      if (vidsoft_render_regs.VRSIZE & 0x8000)
         scrAddr = (((vidsoft_render_regs.BKTAU & 0x7) << 16) | vidsoft_render_regs.BKTAL) * 2;
      else
         scrAddr = (((vidsoft_render_regs.BKTAU & 0x3) << 16) | vidsoft_render_regs.BKTAL) * 2;

      if (vidsoft_render_regs.BKTAU & 0x8000)
      {
         // Per Line
         scrAddr += 2 * y0;
         for (i = y0; i < y1; i++)
         {
            dot = T1ReadWord(Vdp2Ram, scrAddr);
            scrAddr += 2;

            TitanPutBackHLine(i, info.PostPixelFetchCalc(&info, COLSAT2YAB16(alpha, dot)));
         }
      }
      else
      {
         // Single Color
         dot = T1ReadWord(Vdp2Ram, scrAddr);

         for (j = y0; j < y1; j++)
            TitanPutBackHLine(j, info.PostPixelFetchCalc(&info, COLSAT2YAB16(alpha, dot)));
      }
   }
}

//////////////////////////////////////////////////////////////////////////////

/* The line screen's display lines [y0, y1) */
static void Vdp2DrawLineScreenBand(int y0, int y1)
{
   u32 scrAddr;
   u16 color;
   u32 dot;
   int i;
	int alpha;

   /* no need to go further if no screen is using the line screen */
   if (vidsoft_render_regs.LNCLEN == 0)
      return;

   if (vidsoft_render_regs.VRSIZE & 0x8000)
      scrAddr = (vidsoft_render_regs.LCTA.all & 0x7FFFF) << 1;
   else
      scrAddr = (vidsoft_render_regs.LCTA.all & 0x3FFFF) << 1;

   /* its ratio, used when the ratios are the second screen's: stored as a layer's */
   alpha = ((~vidsoft_render_regs.CCRLB & 0x1f) << 1) + 1;
   if (y1 > vdp2height)
      y1 = vdp2height;

   if (vidsoft_render_regs.LCTA.part.U & 0x8000)
   {
      /* per line */
      scrAddr += 2 * y0;
      for (i = y0; i < y1; i++)
      {
         color = T1ReadWord(Vdp2Ram, scrAddr) & 0x7FF;
         dot = Vdp2ColorRamGetColor(color, Vdp2ColorRam);
         scrAddr += 2;

         TitanPutLineHLine(1, i, COLSAT2YAB32(alpha, dot));
      }
   }
   else
   {
      /* single color, implemented but not tested... */
      color = T1ReadWord(Vdp2Ram, scrAddr) & 0x7FF;
      dot = Vdp2ColorRamGetColor(color, Vdp2ColorRam);
      for (i = y0; i < y1; i++)
         TitanPutLineHLine(1, i, COLSAT2YAB32(alpha, dot));
   }
}

void Vdp2DrawBackScreen(void)
{
   int y0 = -1, y1, last;
   while (VidsoftNextBand(vdp2height, &y0, &y1, &last))
      Vdp2DrawBackScreenBand(y0, y1);
}

void Vdp2DrawLineScreen(void)
{
   int y0 = -1, y1, last;
   while (VidsoftNextBand(vdp2height, &y0, &y1, &last))
      Vdp2DrawLineScreenBand(y0, y1);
}

//////////////////////////////////////////////////////////////////////////////

/* Colour calculation per line (U21, Die Hard Arcade): a game may switch CCCTL
   or change the ratios (CCRNA/CCRNB/CCRR) in the middle of the display, a
   raster split. The layer setup reads them once, as they are at VBlank-OUT;
   when they differ between the lines of the display just captured
   (Vdp2Lines), vidsoft_cc_lines is set and every layer line takes its enable
   and ratio from its own line (LoadLineParams*). Only then: the lines are a
   frame old, so a game that changes them during the VBlank (a fade) still
   sees the change in this frame, as before. Set by VidsoftCheckColorCalcLines
   before the layer threads are woken. */
int vidsoft_cc_lines = 0;

/* info->alpha of a layer: bit = its CCCTL enable bit, ratio = its 5-bit
   colour calculation ratio */
static __attribute__((noinline)) int VidsoftLayerAlpha(const Vdp2 *regs, u16 bit, u16 ratio)
{
   int alpha;
   if (regs->CCCTL & (0x200 | bit))
      alpha = ((~ratio & 0x1F) << 1) + 1;
   else
      alpha = 0x3F;
   if ((regs->CCCTL & (0x200 | bit)) == (0x200 | bit)) alpha |= 0x80;
   else if ((regs->CCCTL & (0x100 | bit)) == (0x100 | bit)) alpha |= 0x80;
   return alpha;
}

/* A line's priority from its own registers: a game may change a layer's
   priority inside the display (Need for Speed's cockpit: RBG0, the steering
   wheel, at 1 above line 112 and 6 below). The cached tile carries the
   priority, so it is looked up again when the priority changes. Not with
   special priority mode 1, whose bit 0 comes from each tile. */
static INLINE void LoadLinePriority(vdp2draw_struct * info, screeninfo_struct * sinfo, int priority)
{
   if (info->specialprimode != 1 && info->priority != priority)
   {
      info->priority = priority;
      sinfo->oldcellcheck = -1;
   }
}

static void LoadLineParamsNBG0(vdp2draw_struct * info, screeninfo_struct * sinfo, int line, Vdp2* lines)
{
   Vdp2 * regs;

   regs = Vdp2RestoreRegs(line, lines);
   if (regs == NULL) return;
   if (vidsoft_cc_lines)
      info->alpha = VidsoftLayerAlpha(regs, 0x1, regs->CCRNA);
   ReadVdp2ColorOffset(regs, info, 0x1, 0x1);
   info->specialprimode = regs->SFPRMD & 0x3;
   LoadLinePriority(info, sinfo, regs->PRINA & 0x7);
   info->enable = regs->BGON & 0x1 || regs->BGON & 0x20;//nbg0 or rbg1
   GeneratePlaneAddrTable(info, sinfo->planetbl, info->PlaneAddr, regs);//sonic 2, 2 player mode
}

//////////////////////////////////////////////////////////////////////////////

#ifdef YAB_PROFILE
void Vdp2DrawNBG0Body(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data);
void Vdp2DrawNBG0(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data) { YAB_PROF_TBEGIN(PROF_L_NBG0); Vdp2DrawNBG0Body(lines, regs, ram, color_ram, cell_data); YAB_PROF_TEND(PROF_L_NBG0); }
#define Vdp2DrawNBG0 Vdp2DrawNBG0Body
#endif
void Vdp2DrawNBG0(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data)
#ifdef YAB_PROFILE
#undef Vdp2DrawNBG0
#endif
{
   vdp2draw_struct info = { 0 };
   vdp2rotationparameterfp_struct parameter[2];

   info.titan_which_layer = TITAN_NBG0;
   info.titan_shadow_enabled = (regs->SDCTL >> 0) & 1;

   parameter[0].PlaneAddr = (void FASTCALL (*)(void *, int, Vdp2*))&Vdp2ParameterAPlaneAddr;
   parameter[1].PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2ParameterBPlaneAddr;

   if (regs->BGON & 0x20)
   {
      // RBG1 mode
      info.enable = regs->BGON & 0x20;

      // Read in Parameter B
      Vdp2ReadRotationTableFP(1, &parameter[1], regs, ram);

      if((info.isbitmap = regs->CHCTLA & 0x2) != 0)
      {
         // Bitmap Mode
         ReadBitmapSize(&info, regs->CHCTLA >> 2, 0x3);

         info.charaddr = (regs->MPOFR & 0x70) * 0x2000;
         info.paladdr = (regs->BMPNA & 0x7) << 8;
         info.flipfunction = 0;
         info.specialfunction = 0;
         info.specialcolorfunction = (regs->BMPNA & 0x10) >> 4;
      }
      else
      {
         // Tile Mode
         info.mapwh = 4;
         ReadPlaneSize(&info, regs->PLSZ >> 12);
         ReadPatternData(&info, regs->PNCN0, regs->CHCTLA & 0x1);
      }

      info.rotatenum = 1;
      info.rotatemode = 0;
      info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2ParameterBPlaneAddr;
   }
   else if (regs->BGON & 0x1)
   {
      // NBG0 mode
      info.enable = regs->BGON & 0x1;

      if((info.isbitmap = regs->CHCTLA & 0x2) != 0)
      {
         // Bitmap Mode
         ReadBitmapSize(&info, regs->CHCTLA >> 2, 0x3);

         info.x = regs->SCXIN0 & 0x7FF;
         info.y = regs->SCYIN0 & 0x7FF;
         info.xfrac = regs->SCXDN0 >> 8;
         info.yfrac = regs->SCYDN0 >> 8;

         info.charaddr = (regs->MPOFN & 0x7) * 0x20000;
         info.paladdr = (regs->BMPNA & 0x7) << 8;
         info.flipfunction = 0;
         info.specialfunction = 0;
         info.specialcolorfunction = (regs->BMPNA & 0x10) >> 4;
      }
      else
      {
         // Tile Mode
         info.mapwh = 2;

         ReadPlaneSize(&info, regs->PLSZ);

         info.x = regs->SCXIN0 & 0x7FF;
         info.y = regs->SCYIN0 & 0x7FF;
         info.xfrac = regs->SCXDN0 >> 8;
         info.yfrac = regs->SCYDN0 >> 8;
         ReadPatternData(&info, regs->PNCN0, regs->CHCTLA & 0x1);
      }

      info.coordincx = (regs->ZMXN0.all & 0x7FF00) / (float) 65536;
      info.coordincy = (regs->ZMYN0.all & 0x7FF00) / (float) 65536;
      info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2NBG0PlaneAddr;
   }

   info.transparencyenable = !(regs->BGON & 0x100);
   info.specialprimode = regs->SFPRMD & 0x3;

   info.colornumber = (regs->CHCTLA & 0x70) >> 4;

   info.alpha = VidsoftLayerAlpha(regs, 0x1, regs->CCRNA);
   info.specialcolormode = regs->SFCCMD & 0x3;
   if (regs->SFSEL & 0x1)
      info.specialcode = regs->SFCODE >> 8;
   else
      info.specialcode = regs->SFCODE & 0xFF;
   info.linescreen = 0;
   if (regs->LNCLEN & 0x1)
      info.linescreen = 1;

   info.coloroffset = (regs->CRAOFA & 0x7) << 8;
   ReadVdp2ColorOffset(regs, &info, 0x1, 0x1);
   info.priority = regs->PRINA & 0x7;

   if (!(info.enable & Vdp2External.disptoggle))
      return;

   ReadMosaicData(&info, 0x1, regs);
   ReadLineScrollData(&info, regs->SCRCTL & 0xFF, regs->LSTA0.all);
   if (regs->SCRCTL & 1)
   {
      info.isverticalscroll = 1;
      info.verticalscrolltbl = (regs->VCSTA.all & 0x7FFFE) << 1;
      if (regs->SCRCTL & 0x100)
         info.verticalscrollinc = 8;
      else
         info.verticalscrollinc = 4;
   }
   else
      info.isverticalscroll = 0;
   info.wctl = regs->WCTLA;

   info.LoadLineParams = (void (*)(void *, void *,int ,Vdp2*)) LoadLineParamsNBG0;

   if (info.enable == 1)
   {
      // NBG0 draw
      Vdp2DrawScroll(&info, lines, regs, ram, color_ram, cell_data);
   }
   else
   {
      // RBG1 draw
      Vdp2DrawRotationFP(&info, parameter, lines, regs, ram, color_ram, cell_data);
   }
}

//////////////////////////////////////////////////////////////////////////////

static void LoadLineParamsNBG1(vdp2draw_struct * info, screeninfo_struct * sinfo, int line, Vdp2* lines)
{
   Vdp2 * regs;

   regs = Vdp2RestoreRegs(line, lines);
   if (regs == NULL) return;
   if (vidsoft_cc_lines)
      info->alpha = VidsoftLayerAlpha(regs, 0x2, regs->CCRNA >> 8);
   ReadVdp2ColorOffset(regs, info, 0x2, 0x2);
   info->specialprimode = (regs->SFPRMD >> 2) & 0x3;
   LoadLinePriority(info, sinfo, (regs->PRINA >> 8) & 0x7);
   info->enable = regs->BGON & 0x2;//f1 challenge map when zoomed out
   GeneratePlaneAddrTable(info, sinfo->planetbl, info->PlaneAddr, regs);
}

//////////////////////////////////////////////////////////////////////////////

#ifdef YAB_PROFILE
void Vdp2DrawNBG1Body(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data);
void Vdp2DrawNBG1(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data) { YAB_PROF_TBEGIN(PROF_L_NBG1); Vdp2DrawNBG1Body(lines, regs, ram, color_ram, cell_data); YAB_PROF_TEND(PROF_L_NBG1); }
#define Vdp2DrawNBG1 Vdp2DrawNBG1Body
#endif
void Vdp2DrawNBG1(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data)
#ifdef YAB_PROFILE
#undef Vdp2DrawNBG1
#endif
{
   vdp2draw_struct info = { 0 };

   info.titan_which_layer = TITAN_NBG1;
   info.titan_shadow_enabled = (regs->SDCTL >> 1) & 1;

   info.enable = regs->BGON & 0x2;
   info.transparencyenable = !(regs->BGON & 0x200);
   info.specialprimode = (regs->SFPRMD >> 2) & 0x3;

   info.colornumber = (regs->CHCTLA & 0x3000) >> 12;

   if((info.isbitmap = regs->CHCTLA & 0x200) != 0)
   {
      ReadBitmapSize(&info, regs->CHCTLA >> 10, 0x3);

      info.x = regs->SCXIN1 & 0x7FF;
      info.y = regs->SCYIN1 & 0x7FF;
      info.xfrac = regs->SCXDN1 >> 8;
      info.yfrac = regs->SCYDN1 >> 8;

      info.charaddr = ((regs->MPOFN & 0x70) >> 4) * 0x20000;
      info.paladdr = regs->BMPNA & 0x700;
      info.flipfunction = 0;
      info.specialfunction = 0;
      info.specialcolorfunction = (regs->BMPNA & 0x1000) >> 12;
   }
   else
   {
      info.mapwh = 2;

      ReadPlaneSize(&info, regs->PLSZ >> 2);

      info.x = regs->SCXIN1 & 0x7FF;
      info.y = regs->SCYIN1 & 0x7FF;
      info.xfrac = regs->SCXDN1 >> 8;
      info.yfrac = regs->SCYDN1 >> 8;

      ReadPatternData(&info, regs->PNCN1, regs->CHCTLA & 0x100);
   }

   info.alpha = VidsoftLayerAlpha(regs, 0x2, regs->CCRNA >> 8);
   info.specialcolormode = (regs->SFCCMD >> 2) & 0x3;
   if (regs->SFSEL & 0x2)
      info.specialcode = regs->SFCODE >> 8;
   else
      info.specialcode = regs->SFCODE & 0xFF;
   info.linescreen = 0;
   if (regs->LNCLEN & 0x2)
      info.linescreen = 1;

   info.coloroffset = (regs->CRAOFA & 0x70) << 4;
   ReadVdp2ColorOffset(regs, &info, 0x2, 0x2);
   info.coordincx = (regs->ZMXN1.all & 0x7FF00) / (float) 65536;
   info.coordincy = (regs->ZMYN1.all & 0x7FF00) / (float) 65536;

   info.priority = (regs->PRINA >> 8) & 0x7;
   info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2NBG1PlaneAddr;

   if (!(info.enable & Vdp2External.disptoggle) ||
       (regs->BGON & 0x1 && (regs->CHCTLA & 0x70) >> 4 == 4)) // If NBG0 16M mode is enabled, don't draw
      return;

   ReadMosaicData(&info, 0x2, regs);
   ReadLineScrollData(&info, regs->SCRCTL >> 8, regs->LSTA1.all);
   if (regs->SCRCTL & 0x100)
   {
      info.isverticalscroll = 1;
      if (regs->SCRCTL & 0x1)
      {
         info.verticalscrolltbl = 4 + ((regs->VCSTA.all & 0x7FFFE) << 1);
         info.verticalscrollinc = 8;
      }
      else
      {
         info.verticalscrolltbl = (regs->VCSTA.all & 0x7FFFE) << 1;
         info.verticalscrollinc = 4;
      }
   }
   else
      info.isverticalscroll = 0;
   info.wctl = regs->WCTLA >> 8;

   info.LoadLineParams = (void(*)(void *, void*, int, Vdp2*)) LoadLineParamsNBG1;

   Vdp2DrawScroll(&info, lines, regs, ram, color_ram, cell_data);
}

//////////////////////////////////////////////////////////////////////////////

static void LoadLineParamsNBG2(vdp2draw_struct * info, screeninfo_struct * sinfo, int line, Vdp2* lines)
{
   Vdp2 * regs;

   regs = Vdp2RestoreRegs(line, lines);
   if (regs == NULL) return;
   if (vidsoft_cc_lines)
      info->alpha = VidsoftLayerAlpha(regs, 0x4, regs->CCRNB);
   ReadVdp2ColorOffset(regs, info, 0x4, 0x4);
   info->specialprimode = (regs->SFPRMD >> 4) & 0x3;
   LoadLinePriority(info, sinfo, regs->PRINB & 0x7);
   info->enable = regs->BGON & 0x4;
   GeneratePlaneAddrTable(info, sinfo->planetbl, info->PlaneAddr, regs);
}

//////////////////////////////////////////////////////////////////////////////

#ifdef YAB_PROFILE
void Vdp2DrawNBG2Body(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data);
void Vdp2DrawNBG2(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data) { YAB_PROF_TBEGIN(PROF_L_NBG2); Vdp2DrawNBG2Body(lines, regs, ram, color_ram, cell_data); YAB_PROF_TEND(PROF_L_NBG2); }
#define Vdp2DrawNBG2 Vdp2DrawNBG2Body
#endif
void Vdp2DrawNBG2(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data)
#ifdef YAB_PROFILE
#undef Vdp2DrawNBG2
#endif
{
   vdp2draw_struct info = { 0 };

   info.titan_which_layer = TITAN_NBG2;
   info.titan_shadow_enabled = (regs->SDCTL >> 2) & 1;

   info.enable = regs->BGON & 0x4;
   info.transparencyenable = !(regs->BGON & 0x400);
   info.specialprimode = (regs->SFPRMD >> 4) & 0x3;

   info.colornumber = (regs->CHCTLB & 0x2) >> 1;	
   info.mapwh = 2;

   ReadPlaneSize(&info, regs->PLSZ >> 4);
   /* shown a cell late (Vdp2CellDelay): the whole layer a cell to the right */
   info.x = (regs->SCXN2 & 0x7FF) - 8 * bad_cycle_setting[TITAN_NBG2];
   info.y = regs->SCYN2 & 0x7FF;
   ReadPatternData(&info, regs->PNCN2, regs->CHCTLB & 0x1);
    
   info.alpha = VidsoftLayerAlpha(regs, 0x4, regs->CCRNB);
   info.specialcolormode = (regs->SFCCMD >> 4) & 0x3;
   if (regs->SFSEL & 0x4)
      info.specialcode = regs->SFCODE >> 8;
   else
      info.specialcode = regs->SFCODE & 0xFF;
   info.linescreen = 0;
   if (regs->LNCLEN & 0x4)
      info.linescreen = 1;

   info.coloroffset = regs->CRAOFA & 0x700;
   ReadVdp2ColorOffset(regs, &info, 0x4, 0x4);
   info.coordincx = info.coordincy = 1;

   info.priority = regs->PRINB & 0x7;
   info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2NBG2PlaneAddr;

   if (!(info.enable & Vdp2External.disptoggle) ||
      (regs->BGON & 0x1 && (regs->CHCTLA & 0x70) >> 4 >= 2)) // If NBG0 2048/32786/16M mode is enabled, don't draw
      return;

   ReadMosaicData(&info, 0x4, regs);
   info.islinescroll = 0;
   info.isverticalscroll = 0;
   info.wctl = regs->WCTLB;
   info.isbitmap = 0;

   info.LoadLineParams = (void(*)(void *,void*, int, Vdp2*)) LoadLineParamsNBG2;

   Vdp2DrawScroll(&info, lines, regs, ram, color_ram, cell_data);
}

//////////////////////////////////////////////////////////////////////////////

static void LoadLineParamsNBG3(vdp2draw_struct * info, screeninfo_struct * sinfo, int line, Vdp2* lines)
{
   Vdp2 * regs;

   regs = Vdp2RestoreRegs(line, lines);
   if (regs == NULL) return;
   if (vidsoft_cc_lines)
      info->alpha = VidsoftLayerAlpha(regs, 0x8, regs->CCRNB >> 8);
   ReadVdp2ColorOffset(regs, info, 0x8, 0x8);
   info->specialprimode = (regs->SFPRMD >> 6) & 0x3;
   LoadLinePriority(info, sinfo, (regs->PRINB >> 8) & 0x7);
   info->enable = regs->BGON & 0x8;
   GeneratePlaneAddrTable(info, sinfo->planetbl, info->PlaneAddr, regs);
}

//////////////////////////////////////////////////////////////////////////////

#ifdef YAB_PROFILE
void Vdp2DrawNBG3Body(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data);
void Vdp2DrawNBG3(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data) { YAB_PROF_TBEGIN(PROF_L_NBG3); Vdp2DrawNBG3Body(lines, regs, ram, color_ram, cell_data); YAB_PROF_TEND(PROF_L_NBG3); }
#define Vdp2DrawNBG3 Vdp2DrawNBG3Body
#endif
void Vdp2DrawNBG3(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data)
#ifdef YAB_PROFILE
#undef Vdp2DrawNBG3
#endif
{
   vdp2draw_struct info = { 0 };

   info.titan_which_layer = TITAN_NBG3;
   info.titan_shadow_enabled = (regs->SDCTL >> 3) & 1;

   info.enable = regs->BGON & 0x8;
   info.transparencyenable = !(regs->BGON & 0x800);
   info.specialprimode = (regs->SFPRMD >> 6) & 0x3;

   info.colornumber = (regs->CHCTLB & 0x20) >> 5;
	
   info.mapwh = 2;

   ReadPlaneSize(&info, regs->PLSZ >> 6);
   info.x = (regs->SCXN3 & 0x7FF) - 8 * bad_cycle_setting[TITAN_NBG3];
   info.y = regs->SCYN3 & 0x7FF;
   ReadPatternData(&info, regs->PNCN3, regs->CHCTLB & 0x10);

   info.alpha = VidsoftLayerAlpha(regs, 0x8, regs->CCRNB >> 8);
   info.specialcolormode = (regs->SFCCMD >> 6) & 0x3;
   if (regs->SFSEL & 0x8)
      info.specialcode = regs->SFCODE >> 8;
   else
      info.specialcode = regs->SFCODE & 0xFF;
   info.linescreen = 0;
   if (regs->LNCLEN & 0x8)
      info.linescreen = 1;

   info.coloroffset = (regs->CRAOFA & 0x7000) >> 4;
   ReadVdp2ColorOffset(regs, &info, 0x8, 0x8);
   info.coordincx = info.coordincy = 1;

   info.priority = (regs->PRINB >> 8) & 0x7;
   info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2NBG3PlaneAddr;

   if (!(info.enable & Vdp2External.disptoggle) ||
      (regs->BGON & 0x1 && (regs->CHCTLA & 0x70) >> 4 == 4) || // If NBG0 16M mode is enabled, don't draw
      (regs->BGON & 0x2 && (regs->CHCTLA & 0x3000) >> 12 >= 2)) // If NBG1 2048/32786 is enabled, don't draw
      return;

   ReadMosaicData(&info, 0x8, regs);
   info.islinescroll = 0;
   info.isverticalscroll = 0;
   info.wctl = regs->WCTLB >> 8;
   info.isbitmap = 0;

   info.LoadLineParams = (void(*)(void *, void*, int, Vdp2*)) LoadLineParamsNBG3;

   Vdp2DrawScroll(&info, lines, regs, ram, color_ram, cell_data);
}

//////////////////////////////////////////////////////////////////////////////

static void LoadLineParamsRBG0(vdp2draw_struct * info, screeninfo_struct * sinfo, int line, Vdp2* lines)
{
   Vdp2 * regs;

   regs = Vdp2RestoreRegs(line, lines);
   if (regs == NULL) return;
   if (vidsoft_cc_lines)
      info->alpha = VidsoftLayerAlpha(regs, 0x10, regs->CCRR);
   ReadVdp2ColorOffset(regs, info, 0x10, 0x10);
   info->specialprimode = (regs->SFPRMD >> 8) & 0x3;
   LoadLinePriority(info, sinfo, regs->PRIR & 0x7);
}

//////////////////////////////////////////////////////////////////////////////

#ifdef YAB_PROFILE
void Vdp2DrawRBG0Body(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data);
void Vdp2DrawRBG0(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data) { YAB_PROF_TBEGIN(PROF_L_RBG0); Vdp2DrawRBG0Body(lines, regs, ram, color_ram, cell_data); YAB_PROF_TEND(PROF_L_RBG0); }
#define Vdp2DrawRBG0 Vdp2DrawRBG0Body
#endif
void Vdp2DrawRBG0(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data)
#ifdef YAB_PROFILE
#undef Vdp2DrawRBG0
#endif
{
   vdp2draw_struct info = { 0 };
   vdp2rotationparameterfp_struct parameter[2];

   info.titan_which_layer = TITAN_RBG0;
   info.titan_shadow_enabled = (regs->SDCTL >> 4) & 1;

   parameter[0].PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2ParameterAPlaneAddr;
   parameter[1].PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2ParameterBPlaneAddr;

   info.enable = regs->BGON & 0x10;
   info.priority = regs->PRIR & 0x7;
   if (!(info.enable & Vdp2External.disptoggle))
      return;
   info.transparencyenable = !(regs->BGON & 0x1000);
   info.specialprimode = (regs->SFPRMD >> 8) & 0x3;

   info.colornumber = (regs->CHCTLB & 0x7000) >> 12;

   // Figure out which Rotation Parameter we're using
   switch (regs->RPMD & 0x3)
   {
      case 0:
         // Parameter A
         info.rotatenum = 0;
         info.rotatemode = 0;
         info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2ParameterAPlaneAddr;
         break;
      case 1:
         // Parameter B
         info.rotatenum = 1;
         info.rotatemode = 0;
         info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2ParameterBPlaneAddr;
         break;
      case 2:
         // Parameter A+B switched via coefficients
      case 3:
         // Parameter A+B switched via rotation parameter window
      default:
         info.rotatenum = 0;
         info.rotatemode = 1 + (regs->RPMD & 0x1);
         info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2ParameterAPlaneAddr;
         break;
   }

   Vdp2ReadRotationTableFP(info.rotatenum, &parameter[info.rotatenum], regs, ram);

   if((info.isbitmap = regs->CHCTLB & 0x200) != 0)
   {
      // Bitmap Mode
      ReadBitmapSize(&info, regs->CHCTLB >> 10, 0x1);

      /* each rotation parameter has its own bitmap; where RPMD switches to
         the other parameter, the drawer takes the other's */
      info.bmcharaddr[0] = (regs->MPOFR & 0x7) * 0x20000;
      info.bmcharaddr[1] = (regs->MPOFR & 0x70) * 0x2000;
      info.charaddr = info.bmcharaddr[info.rotatenum];

      info.paladdr = (regs->BMPNB & 0x7) << 8;
      info.flipfunction = 0;
      info.specialfunction = 0;
      info.specialcolorfunction = (regs->BMPNB & 0x10) >> 4;
   }
   else
   {
      // Tile Mode
      info.mapwh = 4;

      if (info.rotatenum == 0)
         // Parameter A
         ReadPlaneSize(&info, regs->PLSZ >> 8);
      else
         // Parameter B
         ReadPlaneSize(&info, regs->PLSZ >> 12);

      ReadPatternData(&info, regs->PNCR, regs->CHCTLB & 0x100);
   }

   info.alpha = VidsoftLayerAlpha(regs, 0x10, regs->CCRR);
   info.specialcolormode = (regs->SFCCMD >> 8) & 0x3;
   if (regs->SFSEL & 0x10)
      info.specialcode = regs->SFCODE >> 8;
   else
      info.specialcode = regs->SFCODE & 0xFF;
   info.linescreen = 0;
   if (regs->LNCLEN & 0x10)
      info.linescreen = 1;

   info.coloroffset = (regs->CRAOFB & 0x7) << 8;

   ReadVdp2ColorOffset(regs, &info, 0x10, 0x10);
   info.coordincx = info.coordincy = 1;

   ReadMosaicData(&info, 0x10, regs);
   info.islinescroll = 0;
   info.isverticalscroll = 0;
   info.wctl = regs->WCTLC;

   info.LoadLineParams = (void(*)(void *, void*, int, Vdp2*)) LoadLineParamsRBG0;

   Vdp2DrawRotationFP(&info, parameter, lines, regs, ram, color_ram, cell_data);
   /* in band-major order, once every band is drawn: it records every row */
   if (vidsoft_band_y0 < 0)
      VidsoftKeepRotDrawn(&info, ram);
   else if (vidsoft_band_y1 >= (vdp2height > rbg0height ? vdp2height : rbg0height))
      VidsoftKeepRotDrawnLater(&info, ram);
}

//////////////////////////////////////////////////////////////////////////////

/* The sprite priority numbers (PRISA-PRISD) and colour calculation ratios
   (CCRSA-CCRSD) by the sprite data's priority and ratio fields */
void VidsoftSpriteTables(const Vdp2 *regs, u8 *prioritytable, u8 *colorcalctable)
{
   prioritytable[0] = regs->PRISA & 0x7;
   prioritytable[1] = (regs->PRISA >> 8) & 0x7;
   prioritytable[2] = regs->PRISB & 0x7;
   prioritytable[3] = (regs->PRISB >> 8) & 0x7;
   prioritytable[4] = regs->PRISC & 0x7;
   prioritytable[5] = (regs->PRISC >> 8) & 0x7;
   prioritytable[6] = regs->PRISD & 0x7;
   prioritytable[7] = (regs->PRISD >> 8) & 0x7;
   colorcalctable[0] = ((~regs->CCRSA & 0x1F) << 1) + 1;
   colorcalctable[1] = ((~regs->CCRSA >> 7) & 0x3E) + 1;
   colorcalctable[2] = ((~regs->CCRSB & 0x1F) << 1) + 1;
   colorcalctable[3] = ((~regs->CCRSB >> 7) & 0x3E) + 1;
   colorcalctable[4] = ((~regs->CCRSC & 0x1F) << 1) + 1;
   colorcalctable[5] = ((~regs->CCRSC >> 7) & 0x3E) + 1;
   colorcalctable[6] = ((~regs->CCRSD & 0x1F) << 1) + 1;
   colorcalctable[7] = ((~regs->CCRSD >> 7) & 0x3E) + 1;
}

/* A line's colour offset, priorities and colour calculation ratios: games
   change them in the HBlank (Resident Evil's title menu raises the sprite
   priority of its text's lines) */
static void LoadLineParamsSprite(vdp2draw_struct * info, int line, Vdp2* lines, u8 *prioritytable, u8 *colorcalctable)
{
   Vdp2 * regs;

   regs = Vdp2RestoreRegs(line, lines);
   if (regs == NULL) return;
   ReadVdp2ColorOffset(regs, info, 0x40, 0x40);
   VidsoftSpriteTables(regs, prioritytable, colorcalctable);
}

//////////////////////////////////////////////////////////////////////////////

struct VidsoftThreadContext vidsoft_thread_context;

#define DECLARE_THREAD(NAME, LAYER, FUNC) \
void NAME(void * data) \
{ \
   while (!YabThreadQuitting()) \
   { \
      if (YabFlagGet(vidsoft_thread_context.need_draw[LAYER])) \
      { \
         vidsoft_thread_context.need_draw[LAYER] = 0; \
         YAB_PROF_TBEGIN(PROF_T_LAYERS); \
         FUNC(vidsoft_thread_context.lines, &vidsoft_thread_context.regs, vidsoft_thread_context.ram, vidsoft_thread_context.color_ram, vidsoft_thread_context.cell_scroll_data); \
         YAB_PROF_TEND(PROF_T_LAYERS); \
         YabFlagSet(vidsoft_thread_context.draw_finished[LAYER], 1); \
         YabFlagNotify(); \
      } \
      YabThreadSleep(); \
   } \
}

DECLARE_THREAD(VidsoftRbg0Thread, TITAN_RBG0, Vdp2DrawRBG0)
DECLARE_THREAD(VidsoftNbg0Thread, TITAN_NBG0, Vdp2DrawNBG0)
DECLARE_THREAD(VidsoftNbg1Thread, TITAN_NBG1, Vdp2DrawNBG1)
DECLARE_THREAD(VidsoftNbg2Thread, TITAN_NBG2, Vdp2DrawNBG2)
DECLARE_THREAD(VidsoftNbg3Thread, TITAN_NBG3, Vdp2DrawNBG3)

//////////////////////////////////////////////////////////////////////////////

void VIDSoftSetNumLayerThreads(int num)
{
   vidsoft_num_layer_threads = num;
}

//////////////////////////////////////////////////////////////////////////////

void VidsoftSpriteThread(void * data)
{
   while (!YabThreadQuitting())
   {
      if (YabFlagGet(vidsoft_thread_context.need_draw[TITAN_SPRITE]))
      {
         vidsoft_thread_context.need_draw[TITAN_SPRITE] = 0;
         YAB_PROF_TBEGIN(PROF_T_SPRITE);
         if (!(vdp1pixelsize == 1 && VidsoftDrawSprite8(&vidsoft_thread_context.regs, vdp1frontframebuffer, &vidsoft_thread_context.vdp1regs, vidsoft_thread_context.lines, vidsoft_thread_context.color_ram, vdp1width)))
            VidsoftDrawSprite(&vidsoft_thread_context.regs, sprite_window_mask, vdp1frontframebuffer, vidsoft_thread_context.ram, &vidsoft_thread_context.vdp1regs, vidsoft_thread_context.lines, vidsoft_thread_context.color_ram);
         YAB_PROF_TEND(PROF_T_SPRITE);
         YabFlagSet(vidsoft_thread_context.draw_finished[TITAN_SPRITE], 1);
         YabFlagNotify();
      }
      YabThreadSleep();
   }
}

//////////////////////////////////////////////////////////////////////////////

int VIDSoftInit(void)
{
   VidsoftInitMosaicTable();
   int i;

   /* the render threads' copies of VDP1/VDP2 RAM start out stale */
   VDP1_RAM_MARK_ALL();
   VDP2_RAM_MARK_ALL();

   if (TitanInit() == -1)
      return -1;

   if ((dispbuffer = (pixel_t *)calloc(sizeof(pixel_t), 704 * 512)) == NULL)
      return -1;

   // Initialize VDP1 framebuffer 1
   if ((vdp1framebuffer[0] = (u8 *)calloc(sizeof(u8), 0x40000)) == NULL)
      return -1;

   // Initialize VDP1 framebuffer 2
   if ((vdp1framebuffer[1] = (u8 *)calloc(sizeof(u8), 0x40000)) == NULL)
      return -1;

   vdp1backframebuffer = vdp1framebuffer[0];
   vdp1frontframebuffer = vdp1framebuffer[1];
   vidsoft_vdp1_front_gen++;
   {
      int i;
      for (i = 0; i < 2; i++)
      {
         if (!vdp1_job[i].ram && (vdp1_job[i].ram = (u8 *)malloc(0x80000)) == NULL)
            return -1;
         vdp1_job[i].pending = 0;
         memset(vdp1_job[i].stale, 0xFF, sizeof(vdp1_job[i].stale));
      }
      memset(vdp1_ctx_stale, 0xFF, sizeof(vdp1_ctx_stale));
      vidsoft_vdp1_thread_context.ramp = vidsoft_vdp1_thread_context.ram;
   }
   rbg0width = vdp2width = 320;
   vdp2height = 224;

   for (i = 0; i < 6; i++)
   {
      vidsoft_thread_context.draw_finished[i] = 1;
      vidsoft_thread_context.need_draw[i] = 0;
   }

   vidsoft_vdp1_thread_context.need_draw = 0;
   vidsoft_vdp1_thread_context.draw_finished = 1;
   YabThreadStart(YAB_THREAD_VIDSOFT_VDP1, VidsoftVdp1Thread, 0);
   vidsoft_vdp1b_context.need_draw = 0;
   vidsoft_vdp1b_context.draw_finished = 1;
   YabThreadStart(YAB_THREAD_VIDSOFT_VDP1B, VidsoftVdp1SplitThread, 0);

   YabThreadStart(YAB_THREAD_VIDSOFT_LAYER_RBG0, VidsoftRbg0Thread, 0);
   YabThreadStart(YAB_THREAD_VIDSOFT_LAYER_NBG0, VidsoftNbg0Thread, 0);
   YabThreadStart(YAB_THREAD_VIDSOFT_LAYER_NBG1, VidsoftNbg1Thread, 0);
   YabThreadStart(YAB_THREAD_VIDSOFT_LAYER_NBG2, VidsoftNbg2Thread, 0);
   YabThreadStart(YAB_THREAD_VIDSOFT_LAYER_NBG3, VidsoftNbg3Thread, 0);
   YabThreadStart(YAB_THREAD_VIDSOFT_LAYER_SPRITE, VidsoftSpriteThread, 0);
   if (VidsoftBandWorkers() > 0)
   {
      void VidsoftBandThread0(void *), VidsoftBandThread1(void *), VidsoftBandThread2(void *);
      YabThreadStart(YAB_THREAD_VIDSOFT_BAND_0, VidsoftBandThread0, 0);
      if (VidsoftBandWorkers() > 1)
         YabThreadStart(YAB_THREAD_VIDSOFT_BAND_1, VidsoftBandThread1, 0);
      if (VidsoftBandWorkers() > 2)
         YabThreadStart(YAB_THREAD_VIDSOFT_BAND_2, VidsoftBandThread2, 0);
   }

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftDeInit(void)
{
   // The render threads may still be drawing the last frame into the
   // buffers freed below (e.g. when content is closed right after a frame)
   VIDSoftCompositeFinish();
   VidsoftWaitForVdp1Thread();
   VidsoftWaitForLayerThreads();

   /* the render threads end: a frontend that unloads the core (RetroArch)
      left them asleep in code it unmapped; VIDSoftInit starts them again */
   YabThreadStop(YAB_THREAD_VIDSOFT_VDP1);
   YabThreadStop(YAB_THREAD_VIDSOFT_VDP1B);
   YabThreadStop(YAB_THREAD_VIDSOFT_LAYER_RBG0);
   YabThreadStop(YAB_THREAD_VIDSOFT_LAYER_NBG0);
   YabThreadStop(YAB_THREAD_VIDSOFT_LAYER_NBG1);
   YabThreadStop(YAB_THREAD_VIDSOFT_LAYER_NBG2);
   YabThreadStop(YAB_THREAD_VIDSOFT_LAYER_NBG3);
   YabThreadStop(YAB_THREAD_VIDSOFT_LAYER_SPRITE);
   YabThreadStop(YAB_THREAD_VIDSOFT_BAND_0);
   YabThreadStop(YAB_THREAD_VIDSOFT_BAND_1);
   YabThreadStop(YAB_THREAD_VIDSOFT_BAND_2);
   TitanStopThreads();

   if (getenv("YAB_VDP1_STATS"))
   {
      fprintf(stderr, "VDP1 frames: %lu split, %lu one thread, last split row %d\n",
              vdp1_frames_split, vdp1_frames_single, vdp1_split_row);
      fprintf(stderr, "VDP1 lazy: %lu drawn at once, %lu deferred, %lu deferred drawn (%lu at a shown frame), %lu replaced unseen, %lu backoffs\n",
              vdp1_st_eager, vdp1_st_captured, vdp1_st_run, vdp1_st_sync, vdp1_st_replaced, vdp1_st_backoffs);
   }
   vdp1_job[0].pending = vdp1_job[1].pending = 0;
   TitanReleaseMemory();

   if (dispbuffer)
   {
      free(dispbuffer);
      dispbuffer = NULL;
   }

   if (vdp1framebuffer[0])
      free(vdp1framebuffer[0]);
   vdp1framebuffer[0] = NULL;

   if (vdp1framebuffer[1])
      free(vdp1framebuffer[1]);
   vdp1framebuffer[1] = NULL;
}

//////////////////////////////////////////////////////////////////////////////

int VIDSoftVdp1Reset(void)
{
   Vdp1Regs->userclipX1 = Vdp1Regs->systemclipX1 = 0;
   Vdp1Regs->userclipY1 = Vdp1Regs->systemclipY1 = 0;
   Vdp1Regs->userclipX2 = Vdp1Regs->systemclipX2 = 512;
   Vdp1Regs->userclipY2 = Vdp1Regs->systemclipY2 = 256;
   
   return 0;
}

//////////////////////////////////////////////////////////////////////////////

/* the band workers drawing (VidsoftWaitForLayerThreads waits for them) */
int vidsoft_bands_pending;

/* Sets vidsoft_cc_lines (see there) from the displayed lines of Vdp2Lines and
   gives Titan their CCCTL; returns the CCCTL that selects the blend mode: the
   lines' when colour calculation changes inside the display and the lines agree
   on the mode (bits 8-9), else the register's. A mode that changes inside the
   display is not drawn per line. */
static u16 VidsoftCheckColorCalcLines(void)
{
   const int n = Vdp2DisplayLines(Vdp2Regs->TVMD);
   const Vdp2 *l = Vdp2Lines;
   u16 ctl_or = 0, ctl_and = 0xFFFF, diff = 0;
   int i;

   for (i = 0; i < n; i++)
   {
      ctl_or |= l[i].CCCTL;
      ctl_and &= l[i].CCCTL;
      diff |= (l[i].CCCTL ^ l[0].CCCTL) | (l[i].CCRNA ^ l[0].CCRNA) |
              (l[i].CCRNB ^ l[0].CCRNB) | (l[i].CCRR ^ l[0].CCRR);
   }
   vidsoft_cc_lines = diff != 0;
   TitanSetLineColorCalc(vidsoft_cc_lines ? ctl_or : 0);
   if (vidsoft_cc_lines && (ctl_or & 0x300) == (ctl_and & 0x300))
      return ctl_or;
   return vidsoft_render_regs.CCCTL;
}

/* The registers a picture is drawn with: those of the display it shows, line 0 of the line copies
   the layers are drawn from (Vdp2Lines, a frame behind as VDP1's pictures are), so that frame-wide
   values (priorities, colour calculation, the layers' setup) and per-line ones come from the same
   frame. The live registers at VBlank-OUT already hold the next frame's: a game changing its whole
   setup for one frame (X-Men vs. SF's and Marvel vs. SF's flashes) got one frame's maps and scroll
   under the next frame's priorities. TVMD stays live (the resolution sizes the buffers). */
Vdp2 vidsoft_render_regs;

/* Does NBG2 or NBG3 show each cell's pattern one cell late? It does when the VRAM cycle
   pattern reads the character patterns before the pattern name read of their cell can serve
   them, so that the read uses the name of the cell before:
   - in the normal modes, a character pattern read less than three timings after the pattern
     name read. The cell's reads are those of T4 to T7 and of T0 to T3 of the next cycle;
     table 3.4 of the manual allows the fourth timing after the name's and later. The third
     is not known and counts as in time.
   - in the hi-res modes, a read before the pattern name read in the cycle.
   Only where every character pattern read of the layer is one of these, and for cells of
   1x1: the mixed cases and the 2x2 cells are not known either. */
static int Vdp2CellDelay(const Vdp2 *regs, int nbg)
{
   const int hires = (regs->TVMD & 6) != 0;
   const int slots = hires ? 4 : 8;
   /* a bank not divided in two follows its first half's pattern */
   const u32 bank[4] = {
      ((u32)regs->CYCA0L << 16) | regs->CYCA0U,
      (regs->RAMCTL & 0x100) ? ((u32)regs->CYCA1L << 16) | regs->CYCA1U : 0xFFFFFFFF,
      ((u32)regs->CYCB0L << 16) | regs->CYCB0U,
      (regs->RAMCTL & 0x200) ? ((u32)regs->CYCB1L << 16) | regs->CYCB1U : 0xFFFFFFFF,
   };
   int pn = 0, cg = 0, first, b, t;

   if (!(regs->BGON & (1 << nbg)) || (regs->CHCTLB & (nbg == 2 ? 0x01 : 0x10)))
      return 0;
   for (b = 0; b < 4; b++)
      for (t = 0; t < slots; t++)
      {
         const int access = (bank[b] >> (28 - 4 * t)) & 0xF;
         if (access == nbg)
            pn |= 1 << t;
         else if (access == nbg + 4)
            cg |= 1 << t;
      }
   if (!pn || !cg)
      return 0;
   first = __builtin_ctz(pn);
   for (t = 0; t < slots; t++)
      if (cg & (1 << t))
      {
         if (hires ? t >= first : (t >= 4 ? t : t + 8) - first > 2)
            return 0;
      }
   return 1;
}

void VIDSoftVdp2DrawStart(void)
{
   int titanblendmode = TITAN_BLEND_TOP;
   u16 ccctl;
   memcpy(&vidsoft_render_regs, &Vdp2Lines[0], sizeof(Vdp2));
   vidsoft_render_regs.TVMD = Vdp2Regs->TVMD;
   TitanSetRenderRegs(&vidsoft_render_regs);
   if (vdp2_skip_draw) return;
   ccctl = VidsoftCheckColorCalcLines();
   vidsoft_ofs_late = TitanOffsetAfterCalc(Vdp2Lines, Vdp2DisplayLines(Vdp2Regs->TVMD));
   if (ccctl & 0x100) titanblendmode = TITAN_BLEND_ADD;
   else if (ccctl & 0x200) titanblendmode = TITAN_BLEND_BOTTOM;
   TitanSetBlendingMode(titanblendmode);

   Vdp2DrawBackScreen();
   Vdp2DrawLineScreen();

   bad_cycle_setting[TITAN_NBG2] = Vdp2CellDelay(&vidsoft_render_regs, 2);
   bad_cycle_setting[TITAN_NBG3] = Vdp2CellDelay(&vidsoft_render_regs, 3);
}

//////////////////////////////////////////////////////////////////////////////

/* TitanPutPixel() for the sprite layer, writing through a per-line pointer
 * that is claimed (and cleared if stale) on the first pixel of the line */
static INLINE void VidsoftSpritePut(struct PixelData **line, int priority, s32 x, s32 y, u32 color, int linescreen, vdp2draw_struct *info)
{
   if (priority == 0)
      return;

   if (!*line)
   {
      *line = TitanGetLayerLine(TITAN_SPRITE, y);
      if (TitanClaimLayerLine(TITAN_SPRITE, y))
         memset(*line, 0, sizeof(struct PixelData) * vdp2width);
   }

   (*line)[x].pixel = color;
   (*line)[x].meta = TitanPackMeta(priority, linescreen, info->titan_shadow_type, info->titan_shadow_enabled);
}

/* The sprite layer's display lines [band_y0, band_y1); the earlier lines are
 * walked for what they carry (the line window addresses, the line's colour
 * offset, which a line without registers of its own keeps from the line
 * before, the framebuffer row in interlace and the Titan row). The sprite
 * window mask is cleared by the caller: it is indexed by framebuffer
 * position, any row of which a rotated framebuffer can reach from any line. */
static void VidsoftDrawSpriteBand(Vdp2 * vdp2_regs, u8 * spr_window_mask, u8* vdp1_front_framebuffer, u8 * vdp2_ram, Vdp1* vdp1_regs, Vdp2* vdp2_lines, u8*color_ram,
                                  int band_y0, int band_y1)
{
   int i, i2;
   u16 pixel;
   u8 prioritytable[8];
   u32 vdp1coloroffset;
   int colormode = vdp2_regs->SPCTL & 0x20;
   vdp2draw_struct info = { 0 };
   int islinewindow;
   clipping_struct clip[2];
   u32 linewnd0addr, linewnd1addr;
   int wctl;
   clipping_struct colorcalcwindow[2];
   int framebuffer_readout_y = 0;
   int start_line = 0, line_increment = 0;
   int sprite_window_enabled = vdp2_regs->SPCTL & 0x10;
   int vdp1spritetype = 0;
   int post_calc = 0, clof_on = 0;
   int fast = 0, xmode = 0, ccwin_on = 0;
   u8 winline[704], ccwin[704], ccline[704];
#define SPRITE_POST(v) (post_calc == 0 ? (v) : post_calc == 1 ? DoColorOffset(&info, (v)) : info.PostPixelFetchCalc(&info, (v)))

   // Figure out whether to draw vdp1 framebuffer or vdp2 framebuffer pixels
   // based on priority
   if (Vdp1External.disptoggle && (vdp2_regs->TVMD & 0x8000))
   {
      int SPCCCS = (vdp2_regs->SPCTL >> 12) & 0x3;
      int SPCCN = (vdp2_regs->SPCTL >> 8) & 0x7;
      /* A shadow dot darkens the screens SDCTL enables it on. With none enabled it shows nothing,
         and a transparent dot with its top bit set is a shadow only when TPSDSL says so. */
      const int shadow_any = (vdp2_regs->SDCTL & 0x3F) != 0;
      const int shadow_tp = shadow_any && (vdp2_regs->SDCTL & 0x100);
      /* the line being drawn holds a dot that shadows itself (TitanSetSpriteLineShadow) */
      int self_shadow = 0;
      u8 colorcalctable[8];
      vdp2rotationparameterfp_struct p;
      int x, y;
      /* the ratios are the second screen's (CCRTMD): every dot carries its own */
      const int ratio_second = (vdp2_regs->CCCTL & 0x200) != 0;
      int output_y = 0;

      VidsoftSpriteTables(vdp2_regs, prioritytable, colorcalctable);

      vdp1coloroffset = (vdp2_regs->CRAOFB & 0x70) << 4;
      vdp1spritetype = vdp2_regs->SPCTL & 0xF;

      ReadVdp2ColorOffset(vdp2_regs, &info, 0x40, 0x40);
      /* the offset is on for the frame if enabled now; its value can change
       * per line (LoadLineParamsSprite), so a zero is skipped line by line */
      clof_on = !vidsoft_ofs_late && (vdp2_regs->CLOFEN & 0x40) != 0;

      wctl = vdp2_regs->WCTLC >> 8;
      clip[0].xstart = clip[0].ystart = clip[0].xend = clip[0].yend = 0;
      clip[1].xstart = clip[1].ystart = clip[1].xend = clip[1].yend = 0;
      ReadWindowData(wctl, clip, vdp2_regs);
      linewnd0addr = linewnd1addr = 0;
      ReadLineWindowData(&islinewindow, wctl, &linewnd0addr, &linewnd1addr, vdp2_regs);

      /* color calculation window: in => no color calc, out => color calc */
      ReadWindowData(vdp2_regs->WCTLD >> 8, colorcalcwindow, vdp2_regs);

      if (vdp1_regs->TVMR & 2)
         Vdp2ReadRotationTableFP(0, &p, vdp2_regs, vdp2_ram);

      info.titan_which_layer = TITAN_SPRITE;

      info.linescreen = (vdp2_regs->LNCLEN >> 5) & 1;

      Vdp2GetInterlaceInfo(&start_line, &line_increment);

      /* The common case gets a lean loop (identical output): 16-bit
       * framebuffer, not rotated, no sprite window anywhere. The window
       * tests become per-line tables, the framebuffer readout step is fixed
       * per frame, and empty pixels cost a load and a compare. */
      fast = vdp1pixelsize == 2 && !(vdp1_regs->TVMR & 2) && !sprite_window_enabled &&
             !(wctl & 0x20) && !((vdp2_regs->WCTLD >> 8) & 0x20) && vdp2width <= 704;
      if (fast)
      {
         if (vdp1width == 512 && vdp2_x_hires)
            xmode = 1;                  /* x = i / 2 */
         else if (vdp1width == 1024 && !vdp2_x_hires)
            xmode = 2;                  /* x = i * 2 */
         else
            xmode = 0;                  /* x = i */
         /* except for a 512-wide framebuffer on a low-res screen (x = i),
            the generic loop advances its readout position only for pixels
            that pass the window test: with a window that isn't the same */
         if (!(vdp1width == 512 && !vdp2_x_hires) && (wctl & 0x2a))
            fast = 0;
         ccwin_on = (vdp2_regs->CCCTL & 0x40) != 0;
         VidsoftWindowLine(vdp2_regs->WCTLD >> 8, colorcalcwindow, 0, vdp2width, ccwin);
      }

      for (i2 = start_line; i2 < vdp2height && i2 < band_y1; i2 += line_increment)
      {
         float framebuffer_readout_pos = 0;
         struct PixelData *sprite_line = NULL; // claimed on the first pixel written

         ReadLineWindowClip(islinewindow, clip, &linewnd0addr, &linewnd1addr, vdp2_ram, vdp2_regs);

         if (vdp2_interlace)
            LoadLineParamsSprite(&info, i2 / 2, vdp2_lines, prioritytable, colorcalctable);
         else
            LoadLineParamsSprite(&info, i2, vdp2_lines, prioritytable, colorcalctable);
         post_calc = clof_on && (info.cor | info.cog | info.cob);

         if (vdp2_interlace)
         {
            y = framebuffer_readout_y;
            framebuffer_readout_y += 1;
         }
         else
         {
            y = i2;
         }

         /* another band's line */
         if (i2 < band_y0)
         {
            output_y++;
            continue;
         }

         /* a line with no framebuffer row behind it has no sprite dots: the
            row is read only below the framebuffer's height (a rotated
            framebuffer finds its rows per dot, masked) */
         if (!(vdp1_regs->TVMR & 2) && (unsigned)y >= (unsigned)vdp1height)
         {
            output_y++;
            continue;
         }

         if (fast)
         {
            const u16 *row = (const u16 *)vdp1_front_framebuffer + y * vdp1width;
            const u8 *cc = ccwin;
            int wall = (wctl & 0x2a) == 0, wval = !((wctl & 0x80) == 0x80);
            if (!wall)
               VidsoftWindowLine(wctl, clip, i2, vdp2width, winline);
            /* the colour calc window: rectangles only (no line window), but its
               y range matters, so it is per line too when enabled */
            if ((vdp2_regs->WCTLD >> 8) & 0x0a)
            {
               VidsoftWindowLine(vdp2_regs->WCTLD >> 8, colorcalcwindow, i2, vdp2width, ccline);
               cc = ccline;
            }
            if (wall && !wval)
            {
               output_y++;
               continue;
            }
            for (i = 0; i < vdp2width; i++)
            {
               x = xmode == 0 ? i : xmode == 1 ? i >> 1 : i << 1;
               pixel = row[x];
               if (pixel == 0 || (!wall && !winline[i]))
                  continue;
               info.titan_shadow_type = 0;
               if (pixel & 0x8000 && colormode)
               {
                  u8 alpha = ratio_second ? colorcalctable[0] : 0x3F;
                  if (cc[i] && ccwin_on)
                  {
                     switch (SPCCCS) {
                     case 0: if (prioritytable[0] <= SPCCN) { alpha = colorcalctable[0]; if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80; } break;
                     case 1: if (prioritytable[0] == SPCCN) { alpha = colorcalctable[0]; if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80; } break;
                     case 2: if (prioritytable[0] >= SPCCN) { alpha = colorcalctable[0]; if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80; } break;
                     case 3: alpha = colorcalctable[0]; if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80; break;
                     }
                  }
                  /* (sprite window off: 0x8000 is drawn for sprite types below 8) */
                  if (pixel != 0x8000 || vdp1spritetype < 8)
                     VidsoftSpritePut(&sprite_line, prioritytable[0], i, output_y, SPRITE_POST(COLSAT2YAB16(alpha, pixel)), info.linescreen, &info);
               }
               else
               {
                  spritepixelinfo_struct spi;
                  u8 alpha = 0x3F;
                  u32 dot;
                  const u16 raw = pixel;

                  Vdp1GetSpritePixelInfo(vdp1spritetype, &pixel, &spi);
                  /* with the ratios the second screen's, the dot carries its own whether or not it
                     takes part in colour calculation itself */
                  if (ratio_second)
                     alpha = colorcalctable[spi.colorcalc];
                  if (spi.normalshadow)
                  {
                     if (!shadow_any)
                        continue;
                     info.titan_shadow_type = TITAN_NORMAL_SHADOW;
                     VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, COLSAT2YAB16(0x3f, 0), info.linescreen, &info);
                     continue;
                  }
                  dot = Vdp2ColorRamGetColor(vdp1coloroffset + pixel, color_ram);
                  if (cc[i] && ccwin_on)
                  {
                     int transparent = 0;
                     switch (SPCCCS) {
                     case 0: if (prioritytable[spi.priority] <= SPCCN) transparent = 1; break;
                     case 1: if (prioritytable[spi.priority] == SPCCN) transparent = 1; break;
                     case 2: if (prioritytable[spi.priority] >= SPCCN) transparent = 1; break;
                     case 3: if (dot & 0x80000000) transparent = 1; break;
                     }
                     if (vdp2_regs->CCCTL & 0x200) {
                        alpha = colorcalctable[spi.colorcalc];
                        if (transparent) alpha |= 0x80;
                     }
                     else if (transparent) {
                        alpha = colorcalctable[spi.colorcalc];
                        if (vdp2_regs->CCCTL & 0x100) alpha |= 0x80;
                     }
                  }
                  if (spi.msbshadow)
                  {
                     /* the top bit alone: a transparent shadow, where TPSDSL has those */
                     if (!(raw & 0x7FFF))
                     {
                        info.titan_shadow_type = TITAN_NORMAL_SHADOW;
                        if (shadow_tp)
                           VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, COLSAT2YAB16(0x3f, 0), info.linescreen, &info);
                        continue;
                     }
                     info.titan_shadow_type = TITAN_MSB_SHADOW;
                     self_shadow = 1;
                  }
                  VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, SPRITE_POST(COLSAT2YAB32(alpha, dot)), info.linescreen, &info);
               }
            }
            /* (after the line's dots: its first dot is what resets the mark) */
            if (self_shadow && sprite_line)
               TitanSetSpriteLineShadow(output_y);
            self_shadow = 0;
            output_y++;
            continue;
         }

         for (i = 0; i < vdp2width; i++)
         {

            info.titan_shadow_type = 0;

            // See if screen position is clipped, if it isn't, continue
            if (!(vdp2_regs->SPCTL & 0x10))
            {
               if (!TestBothWindow(wctl, clip, i, i2))
               {
                  continue;
               }
            }

            if (vdp1_regs->TVMR & 2) {
               x = (touint(p.Xst + i * p.deltaX + i2 * p.deltaXst)) & (vdp1width - 1);
               y = (touint(p.Yst + i * p.deltaY + i2 * p.deltaYst)) & (vdp1height - 1);
            }
            else
            {
               if (vdp1width == 1024 && vdp2_x_hires)
               {
                  //hi res vdp1 and hi res vdp2
                  //pixels 1:1
                  x = (int)framebuffer_readout_pos;
                  framebuffer_readout_pos += 1;
               }
               else if (vdp1width == 512 && vdp2_x_hires)
               {
                  //low res vdp1,hi res vdp2
                  //vdp1 pixel doubling
                  x = (int)framebuffer_readout_pos;
                  framebuffer_readout_pos += .5;
               }
               else if (vdp1width == 1024 && (!vdp2_x_hires))
               {
                  //hi res vdp1, low res vdp2
                  //the vdp1 framebuffer is read out at half-res
                  x = (int)framebuffer_readout_pos;
                  framebuffer_readout_pos += 2;
               }
               else
                  x = i;
            }

            if (vdp1pixelsize == 2)
            {
               // 16-bit pixel size
               pixel = ((u16 *)vdp1_front_framebuffer)[(y * vdp1width) + x];

               if (pixel == 0)
                  ;
               else if (pixel & 0x8000 && colormode)
               {
                  // 16 BPP               
                  u8 alpha = ratio_second ? colorcalctable[0] : 0x3F;
                  if (TestBothWindow(vdp2_regs->WCTLD >> 8, colorcalcwindow, i, i2) && (vdp2_regs->CCCTL & 0x40))
                  {
                     switch (SPCCCS) {
                     case 0:
                        if (prioritytable[0] <= SPCCN)
                        {
                           alpha = colorcalctable[0];
                           if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80;
                        }
                        break;
                     case 1:
                        if (prioritytable[0] == SPCCN)
                        {
                           alpha = colorcalctable[0];
                           if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80;
                        }
                        break;
                     case 2:
                        if (prioritytable[0] >= SPCCN)
                        {
                           alpha = colorcalctable[0];
                           if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80;
                        }
                        break;
                     case 3:
                        alpha = colorcalctable[0];
                        if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80;
                        break;
                     }
                  }

                  // if pixel is 0x8000, only draw pixel if sprite window
                  // is disabled/sprite type 2-7. sprite types 0 and 1 are
                  // -always- drawn and sprite types 8-F are always
                  // transparent.
                  if (pixel != 0x8000 || vdp1spritetype < 2 || (vdp1spritetype < 8 && !(vdp2_regs->SPCTL & 0x10)))
                     VidsoftSpritePut(&sprite_line, prioritytable[0], i, output_y, SPRITE_POST(COLSAT2YAB16(alpha, pixel)), info.linescreen, &info);
               }
               else
               {
                  // Color bank
                  spritepixelinfo_struct spi;
                  u8 alpha = 0x3F;
                  u32 dot;
                  const u16 raw = pixel;

                  Vdp1GetSpritePixelInfo(vdp1spritetype, &pixel, &spi);
                  /* with the ratios the second screen's, the dot carries its own whether or not it
                     takes part in colour calculation itself */
                  if (ratio_second)
                     alpha = colorcalctable[spi.colorcalc];
                  if (spi.normalshadow)
                  {
                     if (!shadow_any)
                        continue;
                     info.titan_shadow_type = TITAN_NORMAL_SHADOW;
                     VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, COLSAT2YAB16(0x3f, 0), info.linescreen, &info);
                     continue;
                  }

                  dot = Vdp2ColorRamGetColor(vdp1coloroffset + pixel,color_ram);

                  if (TestBothWindow(vdp2_regs->WCTLD >> 8, colorcalcwindow, i, i2) && (vdp2_regs->CCCTL & 0x40))
                  {
                     int transparent = 0;

                     /* Sprite color calculation */
                     switch (SPCCCS) {
                     case 0:
                        if (prioritytable[spi.priority] <= SPCCN)
                           transparent = 1;
                        break;
                     case 1:
                        if (prioritytable[spi.priority] == SPCCN)
                           transparent = 1;
                        break;
                     case 2:
                        if (prioritytable[spi.priority] >= SPCCN)
                           transparent = 1;
                        break;
                     case 3:
                        if (dot & 0x80000000)
                           transparent = 1;
                        break;
                     }

                     if (vdp2_regs->CCCTL & 0x200) {
                        /* "bottom" mode, the alpha channel will be used by another layer,
                        so we set it regardless of whether sprites are transparent or not.
                        The highest priority bit is only set if the sprite is transparent
                        (in this case, it's the alpha channel of the lower priority layer
                        that will be used. */
                        alpha = colorcalctable[spi.colorcalc];
                        if (transparent) alpha |= 0x80;
                     }
                     else if (transparent) {
                        alpha = colorcalctable[spi.colorcalc];
                        if (vdp2_regs->CCCTL & 0x100) alpha |= 0x80;
                     }
                  }
                  if (spi.msbshadow)
                  {
                     /* the top bit is the sprite window's where that is on, and no shadow; alone,
                        it leaves the dot transparent */
                     if (sprite_window_enabled)
                     {
                        spr_window_mask[(y*vdp2width) + x] = 1;
                        if (!(raw & 0x7FFF))
                           continue;
                     }
                     /* the top bit alone: a transparent shadow, where TPSDSL has those */
                     else if (!(raw & 0x7FFF))
                     {
                        info.titan_shadow_type = TITAN_NORMAL_SHADOW;
                        if (shadow_tp)
                           VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, COLSAT2YAB16(0x3f, 0), info.linescreen, &info);
                        continue;
                     }
                     else
                     {
                        info.titan_shadow_type = TITAN_MSB_SHADOW;
                        self_shadow = 1;
                     }
                  }

                  if ((sprite_window_enabled))
                  {
                     if (!TestBothWindow(wctl, clip, i, i2))
                     {
                        continue;
                     }
                  }

                  VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, SPRITE_POST(COLSAT2YAB32(alpha, dot)), info.linescreen, &info);
               }
            }
            else
            {
               // 8-bit pixel size
               pixel = vdp1_front_framebuffer[(y * vdp1width) + x];

               if (pixel != 0)
               {
                  // Color bank(fix me)
                  spritepixelinfo_struct spi;
                  u8 alpha = 0x3F;
                  u32 dot;

                  Vdp1GetSpritePixelInfo(vdp1spritetype, &pixel, &spi);
                  /* with the ratios the second screen's, the dot carries its own whether or not it
                     takes part in colour calculation itself */
                  if (ratio_second)
                     alpha = colorcalctable[spi.colorcalc];
                  if (spi.normalshadow)
                  {
                     if (!shadow_any)
                        continue;
                     info.titan_shadow_type = TITAN_NORMAL_SHADOW;
                     VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, COLSAT2YAB16(0x3f, 0), info.linescreen, &info);
                     continue;
                  }

                  dot = Vdp2ColorRamGetColor(vdp1coloroffset + pixel, color_ram);

                  if (TestBothWindow(vdp2_regs->WCTLD >> 8, colorcalcwindow, i, i2) && (vdp2_regs->CCCTL & 0x40))
                  {
                     int transparent = 0;

                     /* Sprite color calculation */
                     switch (SPCCCS) {
                     case 0:
                        if (prioritytable[spi.priority] <= SPCCN)
                           transparent = 1;
                        break;
                     case 1:
                        if (prioritytable[spi.priority] == SPCCN)
                           transparent = 1;
                        break;
                     case 2:
                        if (prioritytable[spi.priority] >= SPCCN)
                           transparent = 1;
                        break;
                     case 3:
                        if (dot & 0x80000000)
                           transparent = 1;
                        break;
                     }

                     if (vdp2_regs->CCCTL & 0x200) {
                        /* "bottom" mode, the alpha channel will be used by another layer,
                        so we set it regardless of whether sprites are transparent or not.
                        The highest priority bit is only set if the sprite is transparent
                        (in this case, it's the alpha channel of the lower priority layer
                        that will be used. */
                        alpha = colorcalctable[spi.colorcalc];
                        if (transparent) alpha |= 0x80;
                     }
                     else if (transparent) {
                        alpha = colorcalctable[spi.colorcalc];
                        if (vdp2_regs->CCCTL & 0x100) alpha |= 0x80;
                     }
                  }

                  VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, SPRITE_POST(COLSAT2YAB32(alpha, dot)), info.linescreen, &info);
               }
            }
         }

         if (self_shadow && sprite_line)
            TitanSetSpriteLineShadow(output_y);
         self_shadow = 0;
         output_y++;
      }
   }
}
#undef SPRITE_POST

void VidsoftDrawSprite(Vdp2 * vdp2_regs, u8 * spr_window_mask, u8* vdp1_front_framebuffer, u8 * vdp2_ram, Vdp1* vdp1_regs, Vdp2* vdp2_lines, u8*color_ram)
{
   int y0 = -1, y1, last;
   /* in band order, once a frame before the bands */
   if ((vdp2_regs->SPCTL & 0x10) && vidsoft_band_y0 < 0)
      memset(spr_window_mask, 0, 704 * 512);
   if (vidsoft_band_y0 < 0 && VidsoftBandTest() <= 0)
   {
      VidsoftDrawSpriteBand(vdp2_regs, spr_window_mask, vdp1_front_framebuffer, vdp2_ram, vdp1_regs, vdp2_lines, color_ram, 0, INT_MAX);
      return;
   }
   while (VidsoftNextBand(vdp2height, &y0, &y1, &last))
      VidsoftDrawSpriteBand(vdp2_regs, spr_window_mask, vdp1_front_framebuffer, vdp2_ram, vdp1_regs, vdp2_lines, color_ram, y0, y1);
}

struct VidsoftBands vidsoft_bands;
void VidsoftWaitForLayerThreads(void)
{
   YAB_PROF_BEGIN(PROF_WAIT_LAYERS);
   if (vidsoft_bands_pending)
   {
      int k;
      for (k = 0; k < vidsoft_bands_pending; k++)
         YabFlagWait(&vidsoft_bands.done[k]);
      vidsoft_bands_pending = 0;
   }
   VidsoftKeepDrawnPending();   /* the band workers' rows, recorded now */
   if (vidsoft_num_layer_threads > 0)
   {
      int layer;
      for (layer = 0; layer < 6; layer++)
         YabFlagWait(&vidsoft_thread_context.draw_finished[layer]);
   }
   YAB_PROF_END(PROF_WAIT_LAYERS);
}

/* With YAB_ASYNC_COMPOSITE=1 the picture is composited on the priority threads from VBlank-IN on,
   while the main thread emulates the VBlank's lines, and handed to the frontend at VBlank-OUT
   (VIDSoftCompositeFinish), before the next frame's layers are drawn into the buffers it reads.
   Compositing reads the layers' buffers, the registers the picture is drawn with
   (vidsoft_render_regs) and its line tables, none of which change before VBlank-OUT; a resolution
   change finishes it first. By default it is finished at VBlank-IN: in play, a scene over its
   budget (Marvel vs. SF with its sound on the main thread) dropped three times the audio with it */
static int vidsoft_composite_pending;
static int vidsoft_composite_repeat_field;   /* the interlace repeat below, decided at VBlank-IN */
static int vidsoft_composite_async = -1;

void VIDSoftCompositeFinish(void)
{
   if (!vidsoft_composite_pending)
      return;
   vidsoft_composite_pending = 0;
   TitanRenderWait();

   /* An interlaced frame only draws its own field's lines; the other field
    * keeps the previous frame's. When frameskip skipped that frame, those
    * lines are older (with every other frame skipped, they are never drawn
    * again: half the picture was frozen or black). Repeat this field's
    * lines over them instead. */
   {
      if (vidsoft_composite_repeat_field)
      {
         int start_line, line_increment, y;
         Vdp2GetInterlaceInfo(&start_line, &line_increment);
         for (y = start_line; y < vdp2height; y += 2)
         {
            const int other = y ^ 1;
            if (other < vdp2height)
               memcpy(dispbuffer + other * vdp2width, dispbuffer + y * vdp2width,
                      vdp2width * sizeof(pixel_t));
         }
      }
   }

   YuiSwapBuffers();
}

void VIDSoftVdp2DrawEnd(void)
{
   if (vdp2_skip_draw)
   {
      // frameskip: VDP1 still ran this frame, only publish its framebuffer
      VIDSoftVdp1SwapFrameBuffer();
      return;
   }

   if (vidsoft_composite_async < 0)
      vidsoft_composite_async = getenv("YAB_ASYNC_COMPOSITE") && getenv("YAB_ASYNC_COMPOSITE")[0] == '1';

   VidsoftWaitForLayerThreads();

   vidsoft_composite_repeat_field = vdp2_interlace && vdp2_frame_number - vdp2_picture_frame != 1;
   if (vidsoft_band_major_frame)
      vidsoft_band_major_frame = 0;   /* composited band by band (VIDSoftVdp2DrawScreens) */
   else if (vidsoft_composite_async)
      TitanRenderStart(dispbuffer);
   else
      TitanRender(dispbuffer);
   vidsoft_composite_pending = 1;

   /* compositing reads the sprite layer, drawn at VBlank-OUT, not VDP1's framebuffers */
   VIDSoftVdp1SwapFrameBuffer();

   if (!vidsoft_composite_async)
      VIDSoftCompositeFinish();
}

//////////////////////////////////////////////////////////////////////////////

void VidsoftStartLayerThread(int * layer_priority, int * draw_priority_0, int * num_threads_dispatched, int which_layer, void(*layer_func) (Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data))
{
   if (layer_priority[which_layer] > 0 || draw_priority_0[which_layer])
   {
      if (*num_threads_dispatched < vidsoft_num_layer_threads)
      {
         vidsoft_thread_context.draw_finished[which_layer] = 0;
         YabFlagSet(vidsoft_thread_context.need_draw[which_layer], 1);
         YabThreadWake(YAB_THREAD_VIDSOFT_LAYER_NBG3 + which_layer);
         *num_threads_dispatched = *num_threads_dispatched + 1;
      }
      else
      {
        /* the colour RAM snapshot was just taken from Vdp2ColorRam (same
           bytes); drawing from it lets the layer use vidsoft_pal */
        (*layer_func) (Vdp2Lines, &vidsoft_render_regs, Vdp2Ram, vidsoft_thread_context.color_ram, cell_scroll_data);
      }
   }
}

//////////////////////////////////////////////////////////////////////////////

int IsSpriteWindowEnabled(u16 wtcl)
{
   if (((wtcl& (1 << 13)) == 0) &&
      ((wtcl & (1 << 5)) == 0))
      return 0;

   return 1;
}

int CanUseSpriteThread()
{
   //check if sprite window is enabled
   if ((vidsoft_render_regs.SPCTL & (1 << 4)) == 0)
      return 1;

   //check if any layers are using it
   if (IsSpriteWindowEnabled(vidsoft_render_regs.WCTLA) ||
      IsSpriteWindowEnabled(vidsoft_render_regs.WCTLB) ||
      IsSpriteWindowEnabled(vidsoft_render_regs.WCTLC) ||
      IsSpriteWindowEnabled(vidsoft_render_regs.WCTLD))
   {
      //thread cannot be used
      return 0;
   }
   
   return 1;
}

struct VidsoftBandInputs vidsoft_band_in;

/* Every layer of display lines [y0, y1), then the lines composited */
void VidsoftDrawBand(int y0, int y1)
{
   const struct VidsoftBandInputs *in = &vidsoft_band_in;
   vidsoft_band_y0 = y0;
   vidsoft_band_y1 = y1;
   if (!vdp2_sprite_kept && !in->sprite_first &&
       !(vdp1pixelsize == 1 && VidsoftDrawSprite8(in->regs, vdp1frontframebuffer, in->vdp1regs, in->lines, in->cram, vdp1width)))
      VidsoftDrawSprite(in->regs, sprite_window_mask, vdp1frontframebuffer, in->ram, in->vdp1regs, in->lines, in->cram);
   Vdp2DrawNBG0(in->lines, in->regs, in->ram, in->cram, in->cells);
   Vdp2DrawNBG1(in->lines, in->regs, in->ram, in->cram, in->cells);
   Vdp2DrawNBG2(in->lines, in->regs, in->ram, in->cram, in->cells);
   Vdp2DrawNBG3(in->lines, in->regs, in->ram, in->cram, in->cells);
   Vdp2DrawRBG0(in->lines, in->regs, in->ram, in->cram, in->cells);
   TitanRenderBand(dispbuffer, y0, y1);
   vidsoft_band_y0 = -1;
}

#define DECLARE_BAND_THREAD(NAME, W) \
void NAME(void * data) \
{ \
   vidsoft_slot = W + 1; \
   while (!YabThreadQuitting()) \
   { \
      if (YabFlagGet(vidsoft_bands.need[W])) \
      { \
         vidsoft_bands.need[W] = 0; \
         YAB_PROF_TBEGIN(PROF_T_LAYERS); \
         VidsoftDrawBand(vidsoft_bands.y0[W], vidsoft_bands.y1[W]); \
         YAB_PROF_TEND(PROF_T_LAYERS); \
         YabFlagSet(vidsoft_bands.done[W], 1); \
         YabFlagNotify(); \
      } \
      YabThreadSleep(); \
   } \
}
DECLARE_BAND_THREAD(VidsoftBandThread0, 0)
DECLARE_BAND_THREAD(VidsoftBandThread1, 1)
DECLARE_BAND_THREAD(VidsoftBandThread2, 2)

#ifdef YAB_PROFILE
void VIDSoftVdp2DrawScreensBody(void);
void VIDSoftVdp2DrawScreens(void) { YAB_PROF_BEGIN(PROF_DRAWSCREENS); VIDSoftVdp2DrawScreensBody(); YAB_PROF_END(PROF_DRAWSCREENS); }
#define VIDSoftVdp2DrawScreens VIDSoftVdp2DrawScreensBody
#endif
void VIDSoftVdp2DrawScreens(void)
#ifdef YAB_PROFILE
#undef VIDSoftVdp2DrawScreens
#endif
{
   int draw_priority_0[6] = { 0 };
   int layer_priority[6] = { 0 };
   int num_threads_dispatched = 0;

   if (vdp2_skip_draw) return;

   {
      /* The draw start drew the back and line screens before the picture's size is set here:
         in the frame where the size changes they are drawn again, at the new one. The size is
         set here alone, with the display on: while it is off the renderer keeps the last
         picture's size and interlace, on which skipping unchanged fields depends. */
      const int width = vdp2width, height = vdp2height;
      VIDSoftVdp2SetResolution(Vdp2Regs->TVMD);
      if (vdp2width != width || vdp2height != height)
      {
         Vdp2DrawBackScreen();
         Vdp2DrawLineScreen();
      }
   }
   layer_priority[TITAN_NBG0] = vidsoft_render_regs.PRINA & 0x7;
   layer_priority[TITAN_NBG1] = ((vidsoft_render_regs.PRINA >> 8) & 0x7);
   layer_priority[TITAN_NBG2] = (vidsoft_render_regs.PRINB & 0x7);
   layer_priority[TITAN_NBG3] = ((vidsoft_render_regs.PRINB >> 8) & 0x7);
   layer_priority[TITAN_RBG0] = (vidsoft_render_regs.PRIR & 0x7);
   /* a layer is drawn when any displayed line gives it a priority (the lines
      take their own, LoadLinePriority) */
   {
      const int n = vdp2_interlace ? vdp2height / 2 : vdp2height;
      int l;
      for (l = 0; l < n && l < 270; l++)
      {
         const Vdp2 *r = &Vdp2Lines[l];
         if ((r->PRINA & 0x7) > layer_priority[TITAN_NBG0]) layer_priority[TITAN_NBG0] = r->PRINA & 0x7;
         if (((r->PRINA >> 8) & 0x7) > layer_priority[TITAN_NBG1]) layer_priority[TITAN_NBG1] = (r->PRINA >> 8) & 0x7;
         if ((r->PRINB & 0x7) > layer_priority[TITAN_NBG2]) layer_priority[TITAN_NBG2] = r->PRINB & 0x7;
         if (((r->PRINB >> 8) & 0x7) > layer_priority[TITAN_NBG3]) layer_priority[TITAN_NBG3] = (r->PRINB >> 8) & 0x7;
         if ((r->PRIR & 0x7) > layer_priority[TITAN_RBG0]) layer_priority[TITAN_RBG0] = r->PRIR & 0x7;
      }
   }

   TitanErase();

   /* the layers below are drawn from these lines: compositing sorts them by the same priorities */
   {
      const int n = vdp2_interlace ? vdp2height / 2 : vdp2height;
      int prio[5], vary = 0, l;
      prio[TITAN_NBG0] = Vdp2Lines[0].PRINA & 0x7;
      prio[TITAN_NBG1] = (Vdp2Lines[0].PRINA >> 8) & 0x7;
      prio[TITAN_NBG2] = Vdp2Lines[0].PRINB & 0x7;
      prio[TITAN_NBG3] = (Vdp2Lines[0].PRINB >> 8) & 0x7;
      prio[TITAN_RBG0] = Vdp2Lines[0].PRIR & 0x7;
      for (l = 1; l < n && l < 270; l++)
         if (((Vdp2Lines[l].PRINA ^ Vdp2Lines[0].PRINA) & 0x707) || ((Vdp2Lines[l].PRINB ^ Vdp2Lines[0].PRINB) & 0x707) ||
             ((Vdp2Lines[l].PRIR ^ Vdp2Lines[0].PRIR) & 0x7))
         {
            vary = 1;
            break;
         }
      TitanSetLinePriorities(prio, vary);
   }

   if (vidsoft_render_regs.SFPRMD & 0x3FF)
   {
      draw_priority_0[TITAN_NBG0] = (vidsoft_render_regs.SFPRMD >> 0) & 0x3;
      draw_priority_0[TITAN_NBG1] = (vidsoft_render_regs.SFPRMD >> 2) & 0x3;
      draw_priority_0[TITAN_NBG2] = (vidsoft_render_regs.SFPRMD >> 4) & 0x3;
      draw_priority_0[TITAN_NBG3] = (vidsoft_render_regs.SFPRMD >> 6) & 0x3;
      draw_priority_0[TITAN_RBG0] = (vidsoft_render_regs.SFPRMD >> 8) & 0x3;
   }

   if (vidsoft_num_layer_threads > 0)
   {
      YAB_PROF_BEGIN(PROF_SNAPSHOT);
      memcpy(vidsoft_thread_context.lines, Vdp2Lines, sizeof(Vdp2) * 270);
      memcpy(&vidsoft_thread_context.regs, &vidsoft_render_regs, sizeof(Vdp2));
      VidsoftSyncRamCopy(vidsoft_thread_context.ram, Vdp2Ram, Vdp2RamDirty, "VDP2");
      memcpy(vidsoft_thread_context.color_ram, Vdp2ColorRam, 0x1000);
      memcpy(vidsoft_thread_context.cell_scroll_data, cell_scroll_data, sizeof(struct CellScrollData) * 270);
      VidsoftBuildPalette(vidsoft_thread_context.color_ram);
      YAB_PROF_END(PROF_SNAPSHOT);
   }
   else
      VidsoftBuildPalette(Vdp2ColorRam);

   if (VidsoftBandMajor() || (VidsoftBandWorkers() > 0 && vidsoft_num_layer_threads > 0))
   {
      const int h = vdp2height > rbg0height ? vdp2height : rbg0height;
      struct VidsoftBandInputs *in = &vidsoft_band_in;
      /* the inputs the layer threads would draw from (the snapshot, whose
         colour RAM the frame's palette is built from), or the live ones */
      const int snap = vidsoft_num_layer_threads > 0;
      in->lines = snap ? vidsoft_thread_context.lines : Vdp2Lines;
      in->regs = snap ? &vidsoft_thread_context.regs : &vidsoft_render_regs;
      in->ram = snap ? vidsoft_thread_context.ram : Vdp2Ram;
      in->cram = snap ? vidsoft_thread_context.color_ram : Vdp2ColorRam;
      in->cells = snap ? vidsoft_thread_context.cell_scroll_data : cell_scroll_data;
      if (snap)
         vidsoft_thread_context.vdp1regs = *Vdp1Regs;
      in->vdp1regs = snap ? &vidsoft_thread_context.vdp1regs : Vdp1Regs;
      /* a layer whose window uses the sprite window can read its mask at any
         row (a rotated framebuffer reaches any): then the sprite layer is drawn
         first, whole; otherwise each band draws its own rows (the condition
         under which the renderer without bands uses its sprite thread) */
      in->sprite_first = !CanUseSpriteThread();
      if (!vdp2_sprite_kept && in->sprite_first)
         VidsoftDrawSprite(in->regs, sprite_window_mask, vdp1frontframebuffer, in->ram, in->vdp1regs, in->lines, in->cram);
      if (vdp2_sprite_kept)
      {
         void Vdp2SpriteLayerKeepRows(void);
         Vdp2SpriteLayerKeepRows();
      }
      TitanRenderBandsBegin();
      vidsoft_band_major_frame = 1;
      if (!VidsoftBandMajor())
      {
         /* runs of lines a multiple of 16 high (even: an interlaced frame's
            two fields), one per worker */
         const int w = VidsoftBandWorkers(), run = ((h + w - 1) / w + 15) & ~15;
         int k;
         for (k = 0; k < w; k++)
         {
            vidsoft_bands.y0[k] = k * run;
            vidsoft_bands.y1[k] = (k + 1) * run;
            vidsoft_bands.done[k] = 0;
            YabFlagSet(vidsoft_bands.need[k], 1);
            YabThreadWake(YAB_THREAD_VIDSOFT_BAND_0 + k);
         }
         vidsoft_bands_pending = w;
      }
      else
      {
         const int n = VidsoftBandTest();
         int y0;
         for (y0 = 0; y0 < h; y0 += n)
            VidsoftDrawBand(y0, y0 + n);
      }
      return;
   }

   //draw vdp2 sprite layer on a thread if sprite window is not enabled
   if (vdp2_sprite_kept)
      ; /* nothing it reads changed: its lines stay (vdp2.c) */
   else if (CanUseSpriteThread() && vidsoft_num_layer_threads > 0)
   {
      vidsoft_thread_context.vdp1regs = *Vdp1Regs;
      vidsoft_thread_context.draw_finished[TITAN_SPRITE] = 0;
      YabFlagSet(vidsoft_thread_context.need_draw[TITAN_SPRITE], 1);
      YabThreadWake(YAB_THREAD_VIDSOFT_LAYER_SPRITE);
      num_threads_dispatched++;
   }
   /* the common 8-bit framebuffer case has a lean loop (same output) */
   else if (!(vdp1pixelsize == 1 && VidsoftDrawSprite8(&vidsoft_render_regs, vdp1frontframebuffer, Vdp1Regs, Vdp2Lines, Vdp2ColorRam, vdp1width)))
   {
      VidsoftDrawSprite(&vidsoft_render_regs, sprite_window_mask, vdp1frontframebuffer, Vdp2Ram, Vdp1Regs, Vdp2Lines, Vdp2ColorRam);
   }

   if (vidsoft_num_layer_threads > 0)
   {
      VidsoftStartLayerThread(layer_priority, draw_priority_0, &num_threads_dispatched, TITAN_NBG0, Vdp2DrawNBG0);
      VidsoftStartLayerThread(layer_priority, draw_priority_0, &num_threads_dispatched, TITAN_RBG0, Vdp2DrawRBG0);
      VidsoftStartLayerThread(layer_priority, draw_priority_0, &num_threads_dispatched, TITAN_NBG1, Vdp2DrawNBG1);
      VidsoftStartLayerThread(layer_priority, draw_priority_0, &num_threads_dispatched, TITAN_NBG2, Vdp2DrawNBG2);
      VidsoftStartLayerThread(layer_priority, draw_priority_0, &num_threads_dispatched, TITAN_NBG3, Vdp2DrawNBG3);
   }
   else
   {
      Vdp2DrawNBG0(Vdp2Lines, &vidsoft_render_regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
      Vdp2DrawNBG1(Vdp2Lines, &vidsoft_render_regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
      Vdp2DrawNBG2(Vdp2Lines, &vidsoft_render_regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
      Vdp2DrawNBG3(Vdp2Lines, &vidsoft_render_regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
      Vdp2DrawRBG0(Vdp2Lines, &vidsoft_render_regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
   }
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp2SetResolution(u16 TVMD)
{
   if (vidsoft_bands_pending)   /* the band workers draw at the old one */
      VidsoftWaitForLayerThreads();
   /* the picture being composited is the old size's */
   VIDSoftCompositeFinish();
   // This needs some work

   // Horizontal Resolution
   switch (TVMD & 0x7)
   {
      case 0:
         rbg0width = vdp2width = 320;
         break;
      case 1:
         rbg0width = vdp2width = 352;
         break;
      case 2:
         vdp2width = 640;
         rbg0width = 320;
         break;
      case 3:
         vdp2width = 704;
         rbg0width = 352;
         break;
      case 4:
         rbg0width = vdp2width = 320;
         break;
      case 5:
         rbg0width = vdp2width = 352;
         break;
      case 6:
         vdp2width = 640;
         rbg0width = 320;
         break;
      case 7:
         vdp2width = 704;
         rbg0width = 352;
         break;
   }

   if ((vdp2width == 704) || (vdp2width == 640))
      vdp2_x_hires = 1;
   else
      vdp2_x_hires = 0;

   // Vertical Resolution
   rbg0height = vdp2height = Vdp2DisplayLines(TVMD);

   // Check for interlace
   switch ((TVMD >> 6) & 0x3)
   {
      case 3: // Double-density Interlace
         vdp2height *= 2;
         vdp2_interlace=1;
         break;
      case 2: // Single-density Interlace
      case 0: // Non-interlace
      default: 
         vdp2_interlace = 0;
         break;
   }

   TitanSetResolution(vdp2width, vdp2height);
}

//////////////////////////////////////////////////////////////////////////////

//////////////////////////////////////////////////////////////////////////////

void VIDSoftGetGlSize(int *width, int *height)
{
   {
      *width = vdp2width;
      *height = vdp2height;
   }
}

void VIDSoftVdp2DispOff()
{
   if (vdp2_skip_draw) return;
   TitanErase();
}
