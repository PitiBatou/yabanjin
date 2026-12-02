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

/* The picture's colour offsets are added after colour calculation, by the compositor: the layers
   leave their dots without them (TitanOffsetAfterCalc). */
int vidsoft_ofs_late;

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
