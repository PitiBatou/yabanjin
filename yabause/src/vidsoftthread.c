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

/*! \file vidsoftthread.c
    \brief The software renderer's VDP2 threads: the layer threads, the sprite
    thread and the band workers, and the bands a layer is drawn in.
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
#include "yui.h"
#include "threads.h"
#include "yabause.h"

#include <stdlib.h>
#include <limits.h>

/* YAB_BAND_TEST=N: every scroll and rotation screen drawn in bands of N lines, one after another
   (each must draw what the whole frame at once does) */
static int vidsoft_band_test = -1;
/* YAB_BAND_TEST's N, read once; 0 when it isn't set */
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

/* The bands a frame is cut in, and whether the emulation thread draws the bands no worker has
   begun once it waits for the picture. By default a band a worker and no taking: each worker
   draws its own run. YAB_BANDS=N (up to 8) and YAB_BAND_STEAL=0/1 set both. */
static int vidsoft_band_count = -1, vidsoft_band_steal = -1;
int VidsoftBandCount(void)
{
   if (vidsoft_band_count < 0)
   {
      const char *e = getenv("YAB_BANDS");
      int n = VidsoftBandWorkers();
      if (e)
         n = atoi(e);
      if (n < VidsoftBandWorkers())
         n = VidsoftBandWorkers();
      if (n > VIDSOFT_MAX_BANDS)
         n = VIDSOFT_MAX_BANDS;
      vidsoft_band_count = n;
   }
   return vidsoft_band_count;
}
static int VidsoftBandSteal(void)
{
   if (vidsoft_band_steal < 0)
   {
      const char *e = getenv("YAB_BAND_STEAL");
      vidsoft_band_steal = e ? e[0] == '1' : 0;
   }
   return vidsoft_band_steal;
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

struct VidsoftThreadContext vidsoft_thread_context;

void VIDSoftSetThreads(int on)
{
   vidsoft_threads = on;
}

//////////////////////////////////////////////////////////////////////////////

/* the band workers drawing (VidsoftWaitForLayerThreads waits for them) */
int vidsoft_bands_pending;

struct VidsoftBands vidsoft_bands;
unsigned long vidsoft_bands_drawn, vidsoft_bands_taken;   /* YAB_VDP1_STATS */
void VidsoftWaitForLayerThreads(void)
{
   YAB_PROF_BEGIN(PROF_WAIT_LAYERS);
   if (vidsoft_bands_pending)
   {
      int k;
      /* the bands no worker has begun are drawn here, the last first */
      if (VidsoftBandSteal())
         for (k = vidsoft_bands_pending - 1; k >= 0; k--)
            if (!__atomic_exchange_n(&vidsoft_bands.claim[k], 1, __ATOMIC_SEQ_CST))
            {
               VidsoftDrawBand(vidsoft_bands.y0[k], vidsoft_bands.y1[k]);
               YabFlagSet(vidsoft_bands.done[k], 1);
               vidsoft_bands_taken++;
            }
      vidsoft_bands_drawn += vidsoft_bands_pending;
      for (k = 0; k < vidsoft_bands_pending; k++)
         YabFlagWait(&vidsoft_bands.done[k]);
      vidsoft_bands_pending = 0;
   }
   VidsoftKeepDrawnPending();   /* the band workers' rows, recorded now */
   YAB_PROF_END(PROF_WAIT_LAYERS);
}

int IsSpriteWindowEnabled(u16 wtcl)
{
   if (((wtcl& (1 << 13)) == 0) &&
      ((wtcl & (1 << 5)) == 0))
      return 0;

   return 1;
}

int SpriteWindowUnused()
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
   if (!in->sprite_kept && !in->sprite_first &&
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
         int i; \
         vidsoft_bands.need[W] = 0; \
         YAB_PROF_TBEGIN(PROF_T_LAYERS); \
         /* its own band first, then any other not begun */ \
         for (i = 0; i < vidsoft_bands.n; i++) \
         { \
            const int k = (W + i) % vidsoft_bands.n; \
            if (!__atomic_exchange_n(&vidsoft_bands.claim[k], 1, __ATOMIC_SEQ_CST)) \
            { \
               VidsoftDrawBand(vidsoft_bands.y0[k], vidsoft_bands.y1[k]); \
               YabFlagSet(vidsoft_bands.done[k], 1); \
               YabFlagNotify(); \
            } \
         } \
         YAB_PROF_TEND(PROF_T_LAYERS); \
      } \
      YabThreadSleep(); \
   } \
}
DECLARE_BAND_THREAD(VidsoftBandThread0, 0)
DECLARE_BAND_THREAD(VidsoftBandThread1, 1)
DECLARE_BAND_THREAD(VidsoftBandThread2, 2)
