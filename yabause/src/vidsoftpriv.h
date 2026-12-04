/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  Copyright 2003-2004 Guillaume Duhamel
    Copyright 2004-2008 Theo Berkau
    Copyright 2006 Fabien Coulon
    Copyright 2015 R. Danbrook
    (vidsoft.c, which this is derived from)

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

/*! \file vidsoftpriv.h
    \brief What the software renderer's files (vidsoft*.c) share with each
    other only. The per-pixel helpers that more than one of them draws with
    are inline here, so that each file's loops keep them inline.
*/

#ifndef VIDSOFTPRIV_H
#define VIDSOFTPRIV_H

#include "vidsoft.h"
#include "vidsoftquad.h"
#include "vidshared.h"
#include "vdp2.h"

/* A per-pixel helper that stays inline in every loop, whatever inlining
   budget the compiler gives the file */
#if defined(__GNUC__) || defined(__clang__)
#define VIDSOFT_INLINE inline __attribute__((always_inline))
#else
#define VIDSOFT_INLINE INLINE
#endif

/* the frame and the picture's size */
extern u8 *vdp1framebuffer[2];
extern u8 *vdp1frontframebuffer;
extern u8 *vdp1backframebuffer;
extern u8 sprite_window_mask[704 * 512];
extern int vdp2width, rbg0width, vdp2height, vdp2_x_hires, vdp2_interlace;
extern int vidsoft_num_layer_threads;
extern int bad_cycle_setting[6];
extern int vidsoft_ofs_late;
extern Vdp2 vidsoft_render_regs;
extern u32 vidsoft_vdp1_front_gen;   /* vdp2.c */
void VIDSoftCompositeFinish(void);
void VIDSoftVdp2SetResolution(u16 TVMD);
void VIDSoftVdp1SwapFrameBuffer(void);
void VIDSoftVdp1EraseFrameBuffer(Vdp1* regs, u8 * back_framebuffer);
void VidsoftDrawSprite(Vdp2 * vdp2_regs, u8 * sprite_window_mask, u8* vdp1_front_framebuffer, u8 * vdp2_ram, Vdp1* vdp1_regs, Vdp2* vdp2_lines, u8*color_ram);
int VidsoftDrawSprite8(Vdp2 *regs, u8 *fb, Vdp1 *vdp1_regs, Vdp2 *lines, u8 *color_ram, int vdp1width); /* vidsoftsprite8.c */

/* VDP1: its drawing threads and their lists */
extern int vidsoft_vdp1_thread_enabled;
extern unsigned long vdp1_st_run;
void VidsoftVdp1Thread(void* data);
void VidsoftVdp1SplitThread(void* data);

struct VidsoftVdp1ThreadContext
{
   volatile int draw_finished;
   volatile int need_draw;
   Vdp1 regs;
   u8 ram[0x80000];
   // What the threads draw from: ram for a draw started at once, a
   // deferred job's own snapshot otherwise (see Vdp1Job)
   u8 *ramp;
   // Drawn in place: every other access to the back framebuffer (CPU
   // reads/writes, swaps) waits for the thread first
   u8 *back_framebuffer;
   // rows this thread draws, and its CPU time for the last frame (ns)
   int row_lo, row_hi;
   u64 cpu_ns;
};

/* The second VDP1 thread draws the same commands, from the first thread's
 * snapshot of VDP1 RAM, into the other rows of the framebuffer */
struct VidsoftVdp1SplitContext
{
   volatile int draw_finished;
   volatile int need_draw;
   Vdp1 regs;
   int row_lo, row_hi;
   u64 cpu_ns;
};

extern struct VidsoftVdp1ThreadContext vidsoft_vdp1_thread_context;
extern struct VidsoftVdp1SplitContext vidsoft_vdp1b_context;

typedef struct
{
   int pending;      /* captured, not drawn */
   int erase;        /* erases before drawing (decided at capture) */
   Vdp1 regs;
   u8 *ram;          /* snapshot of VDP1 RAM at capture */
   u32 stale[4];     /* pages of ram older than Vdp1Ram */
   int clipx, clipy; /* the largest system clip its list draws with */
} Vdp1Job;

/* the VDP2 screens */
int TestSpriteWindow(int wctl, int x, int y);
int WindowLogic(int wctl, int w0, int w1);

/* the VDP2 threads and the bands */
int VidsoftBandTest(void);
int VidsoftNextBand(int h, int *y0, int *y1, int *last);
void VidsoftRbg0Thread(void * data);
void VidsoftNbg0Thread(void * data);
void VidsoftNbg1Thread(void * data);
void VidsoftNbg2Thread(void * data);
void VidsoftNbg3Thread(void * data);
void VidsoftSpriteThread(void * data);
void VidsoftStartLayerThread(int * layer_priority, int * draw_priority_0, int * num_threads_dispatched, int which_layer, void(*layer_func) (Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data));
int CanUseSpriteThread();

/* The layer threads' and the sprite thread's inputs */
struct VidsoftThreadContext {
   volatile int need_draw[6];
   volatile int draw_finished[6];
   Vdp2 lines[270];
   Vdp2 regs;
   u8 ram[0x80000];
   u8 color_ram[0x1000];
   struct CellScrollData cell_scroll_data[270];
   Vdp1 vdp1regs; // the sprite thread's copy, taken when it starts
};
extern struct VidsoftThreadContext vidsoft_thread_context;

/* The band workers' runs of lines (YAB_BAND_WORKERS) */
struct VidsoftBands
{
   volatile int need[3], done[3];
   int y0[3], y1[3];
};

/* The layers' inputs for the bands of this frame (VIDSoftVdp2DrawScreens) */
struct VidsoftBandInputs
{
   Vdp2 *lines, *regs;
   u8 *ram, *cram;
   struct CellScrollData *cells;
   Vdp1 *vdp1regs;
   int sprite_first;   /* the sprite layer was drawn whole first */
   int sprite_kept;    /* vdp2_sprite_kept for this frame: the emulation thread
                          clears that flag (Vdp2SpriteLayerStarted) while the
                          bands may still be starting */
};

/* Hidden: what follows stays out of the core's dynamic symbols, so a
   variable is reached without a GOT entry and a function without a PLT call,
   as a static is. */
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC visibility push(hidden)
#endif

/* the frame */
extern int rbg0height;
void VidsoftSyncRamCopy(u8 *dst, const u8 *src, u32 *dirty, const char *what);

/* VDP1: the framebuffer mode, the lists kept for later and their counts */
extern int vdp1width;
extern int vdp1height;
extern int vdp1interlace;
extern int vdp1pixelsize;
extern int vdp1_split_row;
extern unsigned long vdp1_frames_split, vdp1_frames_single;
extern Vdp1Job vdp1_job[2];
extern u32 vdp1_ctx_stale[4];
extern unsigned long vdp1_st_eager, vdp1_st_captured, vdp1_st_replaced, vdp1_st_sync, vdp1_st_backoffs;

/* the VDP2 screens */
extern VDP1_TLS int vidsoft_slot;
extern int vidsoft_cc_lines;
extern int vidsoft_lnclen_lines;
extern u16 vidsoft_lnclen_any;
void VidsoftBuildPalette(u8 *color_ram);
void VidsoftWindowLine(int wctl, clipping_struct *clip, int y, int width, u8 *out);
void VidsoftInitMosaicTable(void);
void Vdp2DrawBackScreen(void);
void Vdp2DrawLineScreen(void);
void Vdp2DrawNBG0(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data);
void Vdp2DrawNBG1(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data);
void Vdp2DrawNBG2(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data);
void Vdp2DrawNBG3(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data);
void Vdp2DrawRBG0(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data);

/* the VDP2 threads and the bands */
extern VDP1_TLS int vidsoft_band_y0, vidsoft_band_y1;
extern int vidsoft_band_major_frame;
extern int vidsoft_bands_pending;
extern struct VidsoftBands vidsoft_bands;
extern struct VidsoftBandInputs vidsoft_band_in;
int VidsoftBandMajor(void);
int VidsoftBandWorkers(void);
void VidsoftDrawBand(int y0, int y1);
void VidsoftWaitForLayerThreads(void);

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC visibility pop
#endif

#if defined WORDS_BIGENDIAN
static INLINE u32 COLSAT2YAB16(int priority,u32 temp)            { return (priority | (temp & 0x7C00) << 1 | (temp & 0x3E0) << 14 | (temp & 0x1F) << 27); }
static INLINE u32 COLSAT2YAB32(int priority,u32 temp)            { return (((temp & 0xFF) << 24) | ((temp & 0xFF00) << 8) | ((temp & 0xFF0000) >> 8) | priority); }
static INLINE u32 COLSAT2YAB32_2(int priority,u32 temp1,u32 temp2)   { return (((temp2 & 0xFF) << 24) | ((temp2 & 0xFF00) << 8) | ((temp1 & 0xFF) << 8) | priority); }
static INLINE u32 COLSATSTRIPPRIORITY(u32 pixel)              { return (pixel | 0xFF); }
#else
static INLINE u32 COLSAT2YAB16(int priority,u32 temp) { return ((u32)priority << 24 | (temp & 0x1F) << 3 | (temp & 0x3E0) << 6 | (temp & 0x7C00) << 9); }
static INLINE u32 COLSAT2YAB32(int priority, u32 temp) { return ((u32)priority << 24 | (temp & 0xFF0000) | (temp & 0xFF00) | (temp & 0xFF)); }
static INLINE u32 COLSAT2YAB32_2(int priority,u32 temp1,u32 temp2)   { return ((u32)priority << 24 | ((temp1 & 0xFF) << 16) | (temp2 & 0xFF00) | (temp2 & 0xFF)); }
static INLINE u32 COLSATSTRIPPRIORITY(u32 pixel) { return (0xFF000000 | pixel); }
#endif

/* A colour calculation ratio (0-31) as a dot's alpha, which Titan reads back as alpha >> 1, the top
   dot's share in 32nds: (31 - ratio) * 2 + 1. Ratio 0 (31 to 1) is 62: 63 (0x3F) marks a dot
   without colour calculation. */
static INLINE int VidsoftRatioAlpha(int ratio)
{
   const int a = ((~ratio & 0x1F) << 1) + 1;
   return a == 0x3F ? 0x3E : a;
}

#define COLOR_ADDt(b)		(b>0xFF?0xFF:(b<0?0:b))
#define COLOR_ADDb(b1,b2)	COLOR_ADDt((signed) (b1) + (b2))
#ifdef WORDS_BIGENDIAN
#define COLOR_ADD(l,r,g,b)      (l & 0xFF) | \
                                (COLOR_ADDb((l >> 8) & 0xFF, b) << 8) | \
                                (COLOR_ADDb((l >> 16) & 0xFF, g) << 16) | \
                                (COLOR_ADDb((l >> 24), r) << 24)
#else
#define COLOR_ADD(l,r,g,b)	COLOR_ADDb((l & 0xFF), r) | \
                                (COLOR_ADDb((l >> 8) & 0xFF, g) << 8) | \
                                (COLOR_ADDb((l >> 16) & 0xFF, b) << 16) | \
				(l & 0xFF000000)
#endif

//////////////////////////////////////////////////////////////////////////////

static VIDSOFT_INLINE u32 FASTCALL Vdp2ColorRamGetColorCM(int colormode, u32 addr, u8* vdp2_color_ram)
{
   switch(colormode)
   {
      case 0:
      {
         u32 tmp;
         addr <<= 1;
         tmp = T2ReadWord(vdp2_color_ram, addr & 0xFFF);
         /* we preserve MSB for special color calculation mode 3 (see Vdp2 user's manual 3.4 and 12.3) */
         return (((tmp & 0x1F) << 3) | ((tmp & 0x03E0) << 6) | ((tmp & 0x7C00) << 9)) | ((tmp & 0x8000) << 16);
      }
      case 1:
      {
         u32 tmp;
         addr <<= 1;
         tmp = T2ReadWord(vdp2_color_ram, addr & 0xFFF);
         /* we preserve MSB for special color calculation mode 3 (see Vdp2 user's manual 3.4 and 12.3) */
         return (((tmp & 0x1F) << 3) | ((tmp & 0x03E0) << 6) | ((tmp & 0x7C00) << 9)) | ((tmp & 0x8000) << 16);
      }
      case 2:
      {
         addr <<= 2;   
         return T2ReadLong(vdp2_color_ram, addr & 0xFFF);
      }
      default: break;
   }

   return 0;
}

static INLINE u32 FASTCALL Vdp2ColorRamGetColor(u32 addr, u8* vdp2_color_ram)
{
   return Vdp2ColorRamGetColorCM(vidsoft_color_mode, addr, vdp2_color_ram);
}

/* DoNothing and DoColorOffset are one function each: a PostPixelFetchCalc
   set in one file compares equal to them in any other. Their bodies are here
   for the loops to inline (C99 inline), and vidsoftlayer.c emits the
   functions. A compiler without C99 inline has them as plain functions,
   compiled in vidsoftlayer.c (VIDSOFT_EMIT_ONCE). */
#ifdef __GNUC_STDC_INLINE__
#pragma GCC visibility push(hidden)
#define VIDSOFT_ONCE VIDSOFT_INLINE
#elif defined(VIDSOFT_EMIT_ONCE)
#define VIDSOFT_ONCE
#endif

#ifdef VIDSOFT_ONCE
//////////////////////////////////////////////////////////////////////////////

VIDSOFT_ONCE u32 FASTCALL DoNothing(UNUSED void *info, u32 pixel)
{
   return pixel;
}

//////////////////////////////////////////////////////////////////////////////

VIDSOFT_ONCE u32 FASTCALL DoColorOffset(void *info, u32 pixel)
{
    return COLOR_ADD(pixel, ((vdp2draw_struct *)info)->cor,
                     ((vdp2draw_struct *)info)->cog,
                     ((vdp2draw_struct *)info)->cob);
}
#else
u32 FASTCALL DoNothing(void *info, u32 pixel);
u32 FASTCALL DoColorOffset(void *info, u32 pixel);
#endif

#ifdef __GNUC_STDC_INLINE__
#pragma GCC visibility pop
#endif

//////////////////////////////////////////////////////////////////////////////

static INLINE void ReadVdp2ColorOffset(Vdp2 * regs, vdp2draw_struct *info, int clofmask, int ccmask)
{
   if ((regs->CLOFEN & clofmask) && !vidsoft_ofs_late)
   {
      // color offset enable
      if (regs->CLOFSL & clofmask)
      {
         // color offset B
         info->cor = regs->COBR & 0xFF;
         if (regs->COBR & 0x100)
            info->cor |= 0xFFFFFF00;

         info->cog = regs->COBG & 0xFF;
         if (regs->COBG & 0x100)
            info->cog |= 0xFFFFFF00;

         info->cob = regs->COBB & 0xFF;
         if (regs->COBB & 0x100)
            info->cob |= 0xFFFFFF00;
      }
      else
      {
         // color offset A
         info->cor = regs->COAR & 0xFF;
         if (regs->COAR & 0x100)
            info->cor |= 0xFFFFFF00;

         info->cog = regs->COAG & 0xFF;
         if (regs->COAG & 0x100)
            info->cog |= 0xFFFFFF00;

         info->cob = regs->COAB & 0xFF;
         if (regs->COAB & 0x100)
            info->cob |= 0xFFFFFF00;
      }

      /* an offset of 0, 0, 0 leaves every pixel as it is (games often keep
       * the offset enabled at zero, e.g. NiGHTS and Sega Rally in play) */
      info->PostPixelFetchCalc = (info->cor | info->cog | info->cob) ? &DoColorOffset : &DoNothing;
   }
   else // color offset disable
      info->PostPixelFetchCalc = &DoNothing;

}

//////////////////////////////////////////////////////////////////////////////

static INLINE int TestWindow(int wctl, int enablemask, int inoutmask, clipping_struct *clip, int x, int y)
{
   if (wctl & enablemask) 
   {
      if (wctl & inoutmask)
      {
         // Draw inside of window
         if (x < clip->xstart || x > clip->xend ||
             y < clip->ystart || y > clip->yend)
            return 0;
      }
      else
      {
         // Draw outside of window
         if (x >= clip->xstart && x <= clip->xend &&
             y >= clip->ystart && y <= clip->yend)
            return 0;
      }
      return 1; // return inactive;
   }
   return 3; // return disabled | inactive;
}

//////////////////////////////////////////////////////////////////////////////

static INLINE int TestBothWindow(int wctl, clipping_struct *clip, int x, int y)
{
    int w0, w1, spr;

    //all windows disabled
    if ((wctl & 0x2a) == 0)
    {
       if ((wctl & 0x80) == 0x80)
          return 0;
       else
          return 1;
    }

    // Only evaluate the windows that are enabled; a disabled window reports 3
    // (disabled | inactive), same as TestWindow/TestSpriteWindow would.
    w0 = (wctl & 0x2) ? TestWindow(wctl, 0x2, 0x1, &clip[0], x, y) : 3;
    w1 = (wctl & 0x8) ? TestWindow(wctl, 0x8, 0x4, &clip[1], x, y) : 3;
    spr = (wctl & 0x20) ? TestSpriteWindow(wctl, x, y) : 3;

    //if only window 0 is enabled
    if ((w1 & 2) && (spr & 2)) return w0 & 1;
    //if only window 1 is enabled
    if ((w0 & 2) && (spr & 2)) return w1 & 1;

    //window 0 and 1, sprite disabled
    if ((spr & 2))
       return WindowLogic(wctl, w0, w1);

    //if only sprite window is enabled
    if ((w1 & 2) && (w0 & 2)) return spr & 1;

    //window 0 and sprite enabled
    if ((wctl & 0x2a) == 0x22)
       return WindowLogic(wctl, w0, spr);

    //window 1 and sprite enabled
    if ((wctl & 0x2a) == 0x28)
       return WindowLogic(wctl, w1, spr);

    //all three windows enabled
    if ((wctl & 0x2a) == 0x2a)
    {
       if ((wctl & 0x80) == 0x80)
          return w0 || w1 || spr;//and logic
       else
          return w0 && w1 && spr;//or logic
    }

    return 1;

}


#endif
