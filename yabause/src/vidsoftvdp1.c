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

/*! \file vidsoftvdp1.c
    \brief The software renderer's VDP1: the framebuffer mode, the two drawing
    threads and the lists they are given (at once or deferred), the lines and
    quads, the erase and the frame change, and the CPU's framebuffer access.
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
#include <limits.h>
#include <time.h>

#include <stdlib.h>
#include <limits.h>

int vdp1width;
int vdp1height;
int vdp1interlace;
int vdp1pixelsize;
/* VDP1 drawing state. Two threads can draw the same command list into
 * different framebuffer rows (see VIDSoftVdp1DrawStart), so all of it is
 * per thread. The default TLS model for a shared library calls
 * __tls_get_addr() on every access, which the per-pixel code can't afford:
 * the few scalars use the initial-exec model (a read of the thread pointer
 * register; they fit easily in the static TLS space glibc keeps for dlopen),
 * and the arrays are plain statics with one copy per drawing thread,
 * picked by vdp1_tid. */
/* VDP1_TLS: vidsoftquad.h */

/* framebuffer rows this thread draws (all when not split) */
static VDP1_TLS int vdp1_row_lo = INT_MIN, vdp1_row_hi = INT_MAX;
/* which copy of the per-thread arrays this thread uses: 1 for the second
 * VDP1 thread, 0 everywhere else */
static VDP1_TLS int vdp1_tid;

#ifdef YAB_VDP1LOG
/* Renderer log (vdp1.h). Every framebuffer write goes through VDP1W(), which counts it for the
 * entry being drawn; VDP1RLOG_WHY names the rule when a shape is dropped whole, VDP1RLOG_L999
 * counts lines dropped by the 999-pixel guard. YAB_VDP1LOG_CHG=1 also counts the pixels each
 * entry changed (framebuffer compare per entry, slow): changed > written means a write that
 * doesn't go through VDP1W(). */
#include <pthread.h>
#include <stdarg.h>
int vdp1log_on = -1, vdp1log_frame;
static FILE *vdp1log_fp;
static int vdp1log_chg, vdp1log_lo, vdp1log_hi = INT_MAX;
static VDP1_TLS int vdp1log_act;
static pthread_mutex_t vdp1log_mx = PTHREAD_MUTEX_INITIALIZER;
static int vdp1log_seq, vdp1log_start_frame, vdp1log_copydiff = -1, vdp1log_copyram;
static VDP1_TLS int vdp1log_px, vdp1log_l999;
static VDP1_TLS const char *vdp1log_why;
static VDP1_TLS u8 *vdp1log_fbp;
static VDP1_TLS char *vdp1log_buf;
static VDP1_TLS size_t vdp1log_len, vdp1log_cap;
static u8 vdp1log_prev[2][0x40000];
#define VDP1W(l) (*(vdp1log_px++, &(l)))
#define VDP1RLOG_WHY(s) (vdp1log_why = (s))
#define VDP1RLOG_L999() (vdp1log_l999++)

static int Vdp1LogOpen(void)
{
   if (vdp1log_on < 0)
   {
      const char *f = getenv("YAB_VDP1LOG");
      vdp1log_fp = f && *f ? fopen(f, "w") : NULL;
      vdp1log_on = vdp1log_fp != NULL;
      vdp1log_chg = getenv("YAB_VDP1LOG_CHG") && getenv("YAB_VDP1LOG_CHG")[0] == '1';
      if (getenv("YAB_VDP1LOG_FRAMES"))   /* first-last harness frame */
         sscanf(getenv("YAB_VDP1LOG_FRAMES"), "%d-%d", &vdp1log_lo, &vdp1log_hi);
   }
   return vdp1log_on;
}

static void Vdp1LogPrintf(const char *fmt, ...)
{
   va_list ap;
   int n;
   if (vdp1log_cap - vdp1log_len < 512)
   {
      vdp1log_cap = vdp1log_cap ? vdp1log_cap * 2 : 1 << 16;
      vdp1log_buf = (char *)realloc(vdp1log_buf, vdp1log_cap);
   }
   va_start(ap, fmt);
   n = vsnprintf(vdp1log_buf + vdp1log_len, vdp1log_cap - vdp1log_len, fmt, ap);
   va_end(ap);
   if (n > 0)
      vdp1log_len += n;
}

/* main thread, before a draw starts: its number and frame */
static void Vdp1LogStart(const u8 *ram)
{
   vdp1log_seq++;
   vdp1log_start_frame = vdp1log_frame;
   vdp1log_copyram = ram == Vdp1Ram;
}

/* main thread, after the render copy was brought up to date: 4 KB pages that still differ */
static void Vdp1LogCopyCheck(const u8 *copy)
{
   int p, n = 0;
   if (!Vdp1LogOpen())
      return;
   for (p = 0; p < 0x80000; p += 0x1000)
      n += memcmp(copy + p, Vdp1Ram + p, 0x1000) != 0;
   vdp1log_copydiff = n;
}

static void Vdp1LogRows(int *lo, int *hi, int *unit)
{
   int rowbytes = vdp1width * (vdp1pixelsize ? vdp1pixelsize : 2);
   int rows = rowbytes > 0 ? 0x40000 / rowbytes : 0;
   *lo = vdp1_row_lo < 0 ? 0 : vdp1_row_lo;
   *hi = vdp1_row_hi > rows ? rows : vdp1_row_hi;
   *unit = rowbytes;
}

void Vdp1LogDrawBegin(u8 *ram, Vdp1 *regs, u8 *back_framebuffer)
{
   vdp1log_act = Vdp1LogOpen() && vdp1log_start_frame >= vdp1log_lo && vdp1log_start_frame <= vdp1log_hi;
   if (!vdp1log_act)
      return;
   vdp1log_len = 0;
   vdp1log_fbp = back_framebuffer;
   Vdp1LogPrintf("D %d %d t%d rows %d %d pix%d w%d h%d il%d copydiff %d%s sys %d,%d user %d,%d-%d,%d local %d,%d\n",
      vdp1log_start_frame, vdp1log_seq, vdp1_tid, vdp1_row_lo == INT_MIN ? -1 : vdp1_row_lo,
      vdp1_row_hi == INT_MAX ? -1 : vdp1_row_hi, vdp1pixelsize, vdp1width, vdp1height, vdp1interlace,
      vdp1log_copydiff, vdp1log_copyram ? " live" : "", regs->systemclipX2, regs->systemclipY2,
      regs->userclipX1, regs->userclipY1, regs->userclipX2, regs->userclipY2, regs->localX, regs->localY);
}

void Vdp1LogEntryBegin(void)
{
   if (!vdp1log_act)
      return;
   vdp1log_px = 0;
   vdp1log_l999 = 0;
   vdp1log_why = NULL;
   if (vdp1log_chg && vdp1log_fbp)
   {
      int lo, hi, unit;
      Vdp1LogRows(&lo, &hi, &unit);
      if (hi > lo)
         memcpy(vdp1log_prev[vdp1_tid] + lo * unit, vdp1log_fbp + lo * unit, (hi - lo) * unit);
   }
}

void Vdp1LogEntryEnd(u8 *ram, u32 addr, u32 idx)
{
   int i, chg = -1;
   if (!vdp1log_act)
      return;
   if (vdp1log_chg && vdp1log_fbp)
   {
      int lo, hi, unit, k;
      Vdp1LogRows(&lo, &hi, &unit);
      chg = 0;
      if (vdp1pixelsize == 2)
      {
         const u16 *a = (const u16 *)(vdp1log_prev[vdp1_tid] + lo * unit), *b = (const u16 *)(vdp1log_fbp + lo * unit);
         for (k = 0; k < (hi - lo) * unit / 2; k++)
            chg += a[k] != b[k];
      }
      else
      {
         const u8 *a = vdp1log_prev[vdp1_tid] + lo * unit, *b = vdp1log_fbp + lo * unit;
         for (k = 0; k < (hi - lo) * unit; k++)
            chg += a[k] != b[k];
      }
   }
   Vdp1LogPrintf("E %u %05x", idx, addr);
   for (i = 0; i < 32; i += 2)
      Vdp1LogPrintf(" %04x", T1ReadWord(ram, (addr + i) & 0x7FFFF));
   Vdp1LogPrintf(" px %d why %s l999 %d chg %d\n", vdp1log_px, vdp1log_why ? vdp1log_why : "-", vdp1log_l999, chg);
}

void Vdp1LogDrawEnd(const char *end, u32 visits)
{
   if (!vdp1log_act)
      return;
   Vdp1LogPrintf("X %s %u\n", end, visits);
   pthread_mutex_lock(&vdp1log_mx);
   fwrite(vdp1log_buf, 1, vdp1log_len, vdp1log_fp);
   fflush(vdp1log_fp);
   pthread_mutex_unlock(&vdp1log_mx);
   vdp1log_len = 0;
}

#else
#define VDP1W(l) l
#define VDP1RLOG_WHY(s) ((void)0)
#define VDP1RLOG_L999() ((void)0)
#endif
/* framebuffer row of VDP1 y coordinate y, as putpixel() computes it */
#define VDP1_ROW(y) (vdp1interlace == 2 ? (y) / 2 : (y))

struct VidsoftVdp1ThreadContext vidsoft_vdp1_thread_context;
struct VidsoftVdp1SplitContext vidsoft_vdp1b_context;
int vidsoft_vdp1_thread_enabled = 0;
static int vdp1_split_enabled = -1;  // YAB_VDP1_SPLIT: 0 off, 2 every frame (for tests), else when worth it
int vdp1_split_row = 112;     // first row of the second thread, for the list being drawn
/* What the threads did with the last list of each kind, a kind being its draw mode (PTMR) and
 * whether it erases. A game can alternate lists of very different sizes: Burning Rangers draws a
 * small list, then its scene, every frame. Each kind is split and balanced on its own history. */
typedef struct { u64 a_ns, b_ns; int split, row; } Vdp1ListKind;
static Vdp1ListKind vdp1_kinds[8] = {
   { 0, 0, 0, 112 }, { 0, 0, 0, 112 }, { 0, 0, 0, 112 }, { 0, 0, 0, 112 },
   { 0, 0, 0, 112 }, { 0, 0, 0, 112 }, { 0, 0, 0, 112 }, { 0, 0, 0, 112 } };
static int vdp1_last_kind = -1;      // the kind of the list the threads drew last
unsigned long vdp1_frames_split, vdp1_frames_single;
static void VidsoftVdp1Erase(const Vdp1* regs, u8 * back_framebuffer);

Vdp1Job vdp1_job[2];               /* per vdp1framebuffer[] index */
u32 vdp1_ctx_stale[4];             /* the same for vidsoft_vdp1_thread_context.ram */
static int vdp1_lazy = -1;                /* YAB_VDP1_LAZY */
static int vdp1_lazy_active;              /* this frame: skipping with exact VDP1 */
static int vdp1_lazy_defer;               /* this frame's draws are deferred */
static int vdp1_lazy_next_shown;          /* the next frame is shown */
static int vdp1_swap_gap = 1, vdp1_since_swap; /* frames between frame changes */
unsigned long vdp1_st_eager, vdp1_st_captured, vdp1_st_replaced, vdp1_st_sync, vdp1_st_backoffs;
unsigned long vdp1_st_run;   /* also read by vdp2.c (exact skip) */
static int vdp1_lazy_shown, vdp1_lazy_misses, vdp1_lazy_backoff;

/* With less VDP1 work than this per frame a second thread costs more than
 * it saves (Princess Crown's sprites take about 3.5 ms on the Miyoo Mini) */
#define VDP1_SPLIT_MIN_NS 5000000ull

typedef struct { s16 x; s16 y; } vdp1vertex;

static u64 VidsoftThreadCpuNs(void)
{
#ifdef CLOCK_THREAD_CPUTIME_ID
   struct timespec ts;
   if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0)
      return (u64)ts.tv_sec * 1000000000ull + ts.tv_nsec;
#endif
   return 0;
}

void VidsoftVdp1Thread(void* data)
{
   while (!YabThreadQuitting())
   {
      if (YabFlagGet(vidsoft_vdp1_thread_context.need_draw))
      {
         u64 t0 = VidsoftThreadCpuNs();
         vidsoft_vdp1_thread_context.need_draw = 0;
         vdp1_row_lo = vidsoft_vdp1_thread_context.row_lo;
         vdp1_row_hi = vidsoft_vdp1_thread_context.row_hi;
         YAB_PROF_TBEGIN(PROF_T_VDP1);
         Vdp1DrawCommands(vidsoft_vdp1_thread_context.ramp, &vidsoft_vdp1_thread_context.regs, vidsoft_vdp1_thread_context.back_framebuffer);
         YAB_PROF_TEND(PROF_T_VDP1);
         vidsoft_vdp1_thread_context.cpu_ns = VidsoftThreadCpuNs() - t0;
         YabFlagSet(vidsoft_vdp1_thread_context.draw_finished, 1);
         YabFlagNotify();
      }

      YabThreadSleep();
   }
}

void VidsoftVdp1SplitThread(void* data)
{
   while (!YabThreadQuitting())
   {
      if (YabFlagGet(vidsoft_vdp1b_context.need_draw))
      {
         u64 t0 = VidsoftThreadCpuNs();
         vidsoft_vdp1b_context.need_draw = 0;
         vdp1_tid = 1;
         vdp1_row_lo = vidsoft_vdp1b_context.row_lo;
         vdp1_row_hi = vidsoft_vdp1b_context.row_hi;
         YAB_PROF_TBEGIN(PROF_T_VDP1);
         Vdp1DrawCommands(vidsoft_vdp1_thread_context.ramp, &vidsoft_vdp1b_context.regs, vidsoft_vdp1_thread_context.back_framebuffer);
         YAB_PROF_TEND(PROF_T_VDP1);
         vidsoft_vdp1b_context.cpu_ns = VidsoftThreadCpuNs() - t0;
         YabFlagSet(vidsoft_vdp1b_context.draw_finished, 1);
         YabFlagNotify();
      }

      YabThreadSleep();
   }
}

//////////////////////////////////////////////////////////////////////////////

#ifdef YAB_PROFILE
void VidsoftWaitForVdp1ThreadBody(void);
void VidsoftWaitForVdp1Thread(void) { YAB_PROF_BEGIN(PROF_WAIT_VDP1); VidsoftWaitForVdp1ThreadBody(); YAB_PROF_END(PROF_WAIT_VDP1); }
#define VidsoftWaitForVdp1Thread VidsoftWaitForVdp1ThreadBody
#endif
void VidsoftWaitForVdp1Thread()
#ifdef YAB_PROFILE
#undef VidsoftWaitForVdp1Thread
#endif
{
   if (vidsoft_vdp1_thread_enabled)
   {
      YabFlagWait(&vidsoft_vdp1_thread_context.draw_finished);
      YabFlagWait(&vidsoft_vdp1b_context.draw_finished);
   }
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftSetVdp1ThreadEnable(int b)
{
   vidsoft_vdp1_thread_enabled = b;

}

/* The framebuffer mode a draw sets up (TVMR/FBCR): interlace, size, pixel
 * size. Also read by the sprite layer and the CPU framebuffer access. */
static void VidsoftVdp1SetMode(const Vdp1 *regs)
{
   int interlace = (regs->FBCR & 8) ? 2 : 1;
   int width, height, pixelsize;
   if (regs->TVMR & 0x1)
   {
      if (regs->TVMR & 0x2)
      {
         // Rotation 8-bit
         width = 512;
         height = 512;
      }
      else
      {
         // Normal 8-bit
         width = 1024;
         height = 256;
      }

      pixelsize = 1;
   }
   else
   {
      // Rotation/Normal 16-bit
      width = 512;
      height = 256;
      pixelsize = 2;
   }
   if (interlace == vdp1interlace && width == vdp1width && height == vdp1height && pixelsize == vdp1pixelsize)
      return;
   /* The band workers read the mode while they draw the sprite layer's
      rows, as VIDSoftVdp2SetResolution has them finish first */
   if (vidsoft_bands_pending)
      VidsoftWaitForLayerThreads();
   /* The sprite layer thread (started at VBlank-OUT) reads the mode while
      it composes the frame's sprites: let it finish first, so it sees what
      the single-thread path sees */
   YabFlagWait(&vidsoft_thread_context.draw_finished[TITAN_SPRITE]);
   vidsoft_vdp1_front_gen++;
   vdp1interlace = interlace;
   vdp1width = width;
   vdp1height = height;
   vdp1pixelsize = pixelsize;
}

void VIDSoftVdp1DrawStartBody(Vdp1* regs, u8 * back_framebuffer)
{
   VidsoftVdp1SetMode(regs);
   VIDSoftVdp1EraseFrameBuffer(regs, back_framebuffer);

   //night warriors doesn't set clipping most frames and uses
   //the last part of the vdp1 framebuffer as scratch ram
   //the previously set clipping values need to be reused
}
//////////////////////////////////////////////////////////////////////////////

/* Does the command list use colour mode 7? Its getpixel() keeps the
 * previous pixel's value, which depends on lines the other thread draws,
 * so such a frame isn't split. Walks the list like Vdp1DrawCommands(). */
static int Vdp1ListNeedsOneThread(u8 *ram, u32 addr)
{
   u16 command = T1ReadWord(ram, addr);
   u32 commandCounter = 0;
   u32 returnAddr = 0xffffffff;

   while (!(command & 0x8000) && commandCounter < 2000) {
      if (!(command & 0x4000)) {
         switch (command & 0x000F) {
         case 0: case 1: case 2: case 3: case 4: case 5: case 6: case 7:
            if (((T1ReadWord(ram, addr + 4) >> 3) & 0x7) == 7)
               return 1;
            break;
         case 8: case 9: case 10: case 11:
            break;
         default:
            return 0;
         }
      }
      switch ((command & 0x3000) >> 12) {
      case 0:
         addr += 0x20;
         break;
      case 1:
         addr = (T1ReadWord(ram, addr + 2) & 0xFFFC) * 8;
         break;
      case 2:
         if (returnAddr == 0xFFFFFFFF)
            returnAddr = addr + 0x20;
         addr = (T1ReadWord(ram, addr + 2) & 0xFFFC) * 8;
         break;
      case 3:
         if (returnAddr != 0xFFFFFFFF) {
            addr = returnAddr;
            returnAddr = 0xFFFFFFFF;
         }
         else
            addr += 0x20;
         break;
      }
      addr &= 0x7FFFF;
      command = T1ReadWord(ram, addr);
      commandCounter++;
   }
   return 0;
}

/* Deferred VDP1 drawing under frameskip (YAB_VDP1_LAZY=0 draws every skipped
 * frame's VDP1 at once instead, for tests). Without it every skipped frame
 * draws VDP1 so the shown frames are exact, at the cost of drawing lists
 * that are never shown. Here a draw in a frame that isn't shown is only
 * captured: its command list (a snapshot of VDP1 RAM and registers) and
 * whether it erases are kept per framebuffer, and drawn only when that
 * buffer is about to be shown or another draw needs it as its base. The
 * emulation side (Vdp1FakeDrawCommands, swaps, draw-end timing) runs as
 * before. */
static int VidsoftFbIndex(const u8 *fb) { return fb == vdp1framebuffer[1]; }

/* Pages written since the last sync go stale in every copy */
static void VidsoftVdp1FoldDirty(void)
{
   int w;
   for (w = 0; w < 4; w++)
   {
      vdp1_ctx_stale[w] |= Vdp1RamDirty[w];
      vdp1_job[0].stale[w] |= Vdp1RamDirty[w];
      vdp1_job[1].stale[w] |= Vdp1RamDirty[w];
      Vdp1RamDirty[w] = 0;
   }
}

/* Start the VDP1 threads on a list (worker idle, caller waited): erase if
 * asked, pick the split, wake them. */
static void VidsoftVdp1Start(u8 *ram, const Vdp1 *regs, int erase, u8 *fb)
{
   int split;
   Vdp1ListKind *kind;

   vidsoft_vdp1_thread_context.ramp = ram;
   memcpy(&vidsoft_vdp1_thread_context.regs, regs, sizeof(Vdp1));
   vidsoft_vdp1_thread_context.back_framebuffer = fb;
   VDP1RLOG(Vdp1LogStart(ram));

   {
   YAB_PROF_BEGIN(PROF_VDP1_ERASE);
   VidsoftVdp1SetMode(&vidsoft_vdp1_thread_context.regs);
   if (erase)
      VidsoftVdp1Erase(&vidsoft_vdp1_thread_context.regs, fb);
   YAB_PROF_END(PROF_VDP1_ERASE);
   }

   if (vdp1_split_enabled < 0)
   {
      const char *env = getenv("YAB_VDP1_SPLIT");
      vdp1_split_enabled = !env ? 1 : env[0] == '0' ? 0 : env[0] == '2' ? 2 : 1;
   }
   /* The threads are idle (the caller waited): the last list's times are final */
   if (vdp1_last_kind >= 0)
   {
      Vdp1ListKind *last = &vdp1_kinds[vdp1_last_kind];
      last->a_ns = vidsoft_vdp1_thread_context.cpu_ns;
      last->b_ns = last->split ? vidsoft_vdp1b_context.cpu_ns : 0;
   }
   kind = &vdp1_kinds[((regs->PTMR & 3) << 1) | (erase ? 1 : 0)];
   vdp1_last_kind = (int)(kind - vdp1_kinds);
   {
      u64 last_ns = kind->a_ns + kind->b_ns;
      YAB_PROF_BEGIN(PROF_VDP1_SCAN);
      split = vdp1_split_enabled && (vdp1_split_enabled == 2 || last_ns >= VDP1_SPLIT_MIN_NS) &&
              !Vdp1ListNeedsOneThread(ram, vidsoft_vdp1_thread_context.regs.addr);
      YAB_PROF_END(PROF_VDP1_SCAN);
   }

   if (split)
   {
      /* Move the boundary towards the thread that had less work the last
       * time a list of this kind was split. Where it lies doesn't change
       * the picture. */
      u64 a = kind->a_ns, b = kind->b_ns;
      int rows = vdp1height > 0 ? vdp1height : 256;
      if (kind->split)
      {
         if (a > b + b / 8)
            kind->row -= 4;
         else if (b > a + a / 8)
            kind->row += 4;
      }
      if (kind->row < 8) kind->row = 8;
      if (kind->row > rows - 8) kind->row = rows - 8;
      vdp1_split_row = kind->row;

      vidsoft_vdp1_thread_context.row_lo = INT_MIN;
      vidsoft_vdp1_thread_context.row_hi = vdp1_split_row;
      memcpy(&vidsoft_vdp1b_context.regs, &vidsoft_vdp1_thread_context.regs, sizeof(Vdp1));
      vidsoft_vdp1b_context.row_lo = vdp1_split_row;
      vidsoft_vdp1b_context.row_hi = INT_MAX;
      vdp1_frames_split++;
   }
   else
   {
      vidsoft_vdp1_thread_context.row_lo = INT_MIN;
      vidsoft_vdp1_thread_context.row_hi = INT_MAX;
      vdp1_frames_single++;
   }
   kind->split = split;

   //start thread
   vidsoft_vdp1_thread_context.draw_finished = 0;
   YabFlagSet(vidsoft_vdp1_thread_context.need_draw, 1);
   YabThreadWake(YAB_THREAD_VIDSOFT_VDP1);
   if (split)
   {
      vidsoft_vdp1b_context.draw_finished = 0;
      YabFlagSet(vidsoft_vdp1b_context.need_draw, 1);
      YabThreadWake(YAB_THREAD_VIDSOFT_VDP1B);
   }
}

/* Draw a framebuffer's deferred job (asynchronously, like any draw) */
static void VidsoftVdp1RunJob(int idx)
{
   Vdp1Job *j = &vdp1_job[idx];
   if (!j->pending)
      return;
   VidsoftWaitForVdp1Thread();
   j->pending = 0;
   VidsoftVdp1Start(j->ram, &j->regs, j->erase, vdp1framebuffer[idx]);
   vdp1_st_run++;
}

static int VidsoftModeKey(const Vdp1 *regs)
{
   return (regs->TVMR & 3) | ((regs->FBCR & 8) << 4);
}

/* May a new erasing job replace the pending one without drawing it? Only
 * if its erase window covers everything the old job could have changed:
 * the old erase window and the framebuffer rows and columns inside the
 * largest system clip its list draws with. */
/* One past the last column VidsoftVdp1Erase clears: 8-bit framebuffers
 * count the right edge in units of 16 pixels. */
static int VidsoftEraseRight(const Vdp1 *r)
{
   int x0 = (r->EWLR >> 6) & 0x1F8, x1 = (r->EWRR >> 6) & 0x3F8;
   if (r->TVMR & 1)
      return (r->EWRR >> 9) * 16;
   /* X3 is the first column not erased; at least one 8-pixel group is */
   return x1 > x0 ? x1 : x0 + 8;
}

static int VidsoftEraseCovers(const Vdp1 *nw, const Vdp1Job *old)
{
   int nx0 = (nw->EWLR >> 6) & 0x1F8, ny0 = nw->EWLR & 0x1FF;
   int nx1 = VidsoftEraseRight(nw), ny1 = (nw->EWRR & 0x1FF) + 1;
   /* double interlace draws VDP1 line y into framebuffer row y / 2 */
   int rows = ((old->regs.FBCR & 8) ? old->clipy / 2 : old->clipy) + 1;
   if (nx0 > 0 || ny0 > 0)
      return 0;
   if (nx1 < old->clipx + 1 || ny1 < rows)
      return 0;
   if (old->erase && (nx1 < VidsoftEraseRight(&old->regs) || ny1 < (old->regs.EWRR & 0x1FF) + 1))
      return 0;
   return 1;
}

static void VidsoftVdp1Capture(int erase)
{
   int idx = VidsoftFbIndex(vdp1backframebuffer), other = !idx;
   Vdp1Job *j = &vdp1_job[idx];

   /* A mode change: everything pending draws in the old mode first */
   if ((vdp1_job[other].pending && VidsoftModeKey(&vdp1_job[other].regs) != VidsoftModeKey(Vdp1Regs)))
      VidsoftVdp1RunJob(other);
   if (j->pending && (VidsoftModeKey(&j->regs) != VidsoftModeKey(Vdp1Regs) ||
                      !erase || !VidsoftEraseCovers(Vdp1Regs, j)))
      VidsoftVdp1RunJob(idx);   /* the new draw goes on top of it */
   else if (j->pending)
      vdp1_st_replaced++;

   /* the job's snapshot may be what the threads are drawing from */
   if (vidsoft_vdp1_thread_context.ramp == j->ram)
      VidsoftWaitForVdp1Thread();

   YAB_PROF_BEGIN(PROF_VDP1_SNAPSHOT);
   VidsoftVdp1FoldDirty();
   VidsoftSyncRamCopy(j->ram, Vdp1Ram, j->stale, "VDP1 job");
   VDP1RLOG(Vdp1LogCopyCheck(j->ram));
   memcpy(&j->regs, Vdp1Regs, sizeof(Vdp1));
   YAB_PROF_END(PROF_VDP1_SNAPSHOT);
   j->erase = erase;
   j->pending = 1;
   VidsoftVdp1SetMode(Vdp1Regs);
   vdp1_st_captured++;
}

/* Called at every VBlank-OUT before the screens are drawn (vdp2.c): shown,
 * is this frame shown; next_shown, the next one; active, skipping with
 * exact VDP1 (lazy drawing applies). */
void VIDSoftVdp1LazyFrame(int active, int shown, int next_shown, int draw_due)
{
   int front = VidsoftFbIndex(vdp1frontframebuffer), back = !front;

   if (vdp1_lazy < 0)
      vdp1_lazy = !(getenv("YAB_VDP1_LAZY") && getenv("YAB_VDP1_LAZY")[0] == '0');
   active = active && vdp1_lazy && vidsoft_vdp1_thread_enabled;

   /* Where the frame-change prediction keeps missing (Panzer Dragoon's
    * changes come one or two frames after a draw, irregularly), each miss
    * makes a shown frame wait for a whole VDP1 draw: drawing everything at
    * once (exact mode) is cheaper there. More than 4 misses in 64 shown
    * frames turns deferring off for 600 frames, then it is tried again. */
   if (vdp1_lazy_backoff > 0)
   {
      vdp1_lazy_backoff--;
      active = 0;
   }
   if (active && shown && ++vdp1_lazy_shown >= 64)
   {
      if (vdp1_lazy_misses > 4)
      {
         vdp1_lazy_backoff = 600;
         vdp1_st_backoffs++;
      }
      vdp1_lazy_shown = vdp1_lazy_misses = 0;
   }
   vdp1_lazy_active = active;
   vdp1_lazy_next_shown = next_shown;

   if (!active)
   {
      VidsoftVdp1RunJob(back);
      VidsoftVdp1RunJob(front);
      vdp1_lazy_defer = 0;
   }
   else if (shown && vdp1_job[front].pending)
   {
      /* Safety net: the front buffer is about to be composited */
      VidsoftVdp1RunJob(front);
      vdp1_st_sync++;
      vdp1_lazy_misses++;
   }

   /* A job drawn into the front buffer has no frame change after it to
    * wait for it: the sprite layer reads that buffer from now on */
   if (shown && vidsoft_vdp1_thread_context.back_framebuffer == vdp1frontframebuffer)
      VidsoftWaitForVdp1Thread();

   if (!active)
      return;

   if (next_shown)
   {
      /* The frame before a shown one. Will its end change frames? Then
       * the shown frame gets the back buffer (this frame's draw, or what
       * is pending there), else the front. */
      int predict_swap = vdp1_since_swap + 1 >= vdp1_swap_gap;
      if (!predict_swap)
         VidsoftVdp1RunJob(front);
      else if (!draw_due)
         VidsoftVdp1RunJob(back);
      vdp1_lazy_defer = !predict_swap;
   }
   else
      vdp1_lazy_defer = 1;
}

/* A picture found to be shown only after VIDSoftVdp1LazyFrame was told it
 * isn't (vdp2.c, a frontend's hidden frames): what the call would have done
 * for a shown one. The list kept for the front buffer is drawn, and a list
 * being drawn into that buffer is finished, before the sprite layer reads
 * it. No miss is counted: nothing was predicted. */
void VIDSoftVdp1LazyShown(void)
{
   int front = VidsoftFbIndex(vdp1frontframebuffer);
   if (vdp1_job[front].pending)
   {
      VidsoftVdp1RunJob(front);
      vdp1_st_sync++;
   }
   if (vidsoft_vdp1_thread_context.back_framebuffer == vdp1frontframebuffer)
      VidsoftWaitForVdp1Thread();
}

/* Would a list drawn with the registers as they are change the framebuffer
 * mode (VidsoftVdp1SetMode)? The sprite layer of the picture started at the
 * same VBlank-OUT reads the old mode. */
int VIDSoftVdp1ModeChanges(void)
{
   const int interlace = (Vdp1Regs->FBCR & 8) ? 2 : 1;
   const int pixelsize = (Vdp1Regs->TVMR & 0x1) ? 1 : 2;
   const int width = (Vdp1Regs->TVMR & 0x1) && !(Vdp1Regs->TVMR & 0x2) ? 1024 : 512;
   const int height = (Vdp1Regs->TVMR & 0x1) && (Vdp1Regs->TVMR & 0x2) ? 512 : 256;
   return interlace != vdp1interlace || width != vdp1width || height != vdp1height || pixelsize != vdp1pixelsize;
}

/* At every frame change (VBlank-IN): keeps the change cadence for the
 * prediction above */
static void VidsoftVdp1NoteSwap(int swapped)
{
   if (swapped)
   {
      vdp1_swap_gap = vdp1_since_swap + 1;
      vdp1_since_swap = 0;
   }
   else
      vdp1_since_swap++;
}

/* A frame change asked for during the VBlank, taken at VBlank-OUT (vdp2.c):
 * it belongs to the VBlank-IN before it, which counted no change */
void VIDSoftVdp1SwapAtVBlankOut(void)
{
   if (vdp1_since_swap > 0)
      vdp1_since_swap--;
   VIDSoftVdp1SwapFrameBuffer();
}

void VIDSoftVdp1DrawStart()
{
   if (vidsoft_vdp1_thread_enabled)
   {
      int erase = ((Vdp1Regs->FBCR & 2) == 0) || Vdp1External.manualerase;

      /* Only a draw that erases first can later be dropped unseen (by the
       * next erasing draw): one that draws over the buffer's old contents
       * (Shining Force III) is needed by the next, so it is drawn now */
      if (vdp1_lazy_active && vdp1_lazy_defer && erase)
      {
         VidsoftVdp1Capture(erase);
      }
      else
      {
         int idx = VidsoftFbIndex(vdp1backframebuffer);
         /* a deferred draw the new one goes on top of */
         if (vdp1_job[idx].pending)
         {
            if (erase && VidsoftModeKey(&vdp1_job[idx].regs) == VidsoftModeKey(Vdp1Regs) &&
                VidsoftEraseCovers(Vdp1Regs, &vdp1_job[idx]))
            {
               vdp1_job[idx].pending = 0;
               vdp1_st_replaced++;
            }
            else
               VidsoftVdp1RunJob(idx);
         }
         if (vdp1_job[!idx].pending && VidsoftModeKey(&vdp1_job[!idx].regs) != VidsoftModeKey(Vdp1Regs))
            VidsoftVdp1RunJob(!idx);

         VidsoftWaitForVdp1Thread();

         //take a snapshot of the vdp1 state, to be used by the thread
         {
         YAB_PROF_BEGIN(PROF_VDP1_SNAPSHOT);
         VidsoftVdp1FoldDirty();
         VidsoftSyncRamCopy(vidsoft_vdp1_thread_context.ram, Vdp1Ram, vdp1_ctx_stale, "VDP1");
         VDP1RLOG(Vdp1LogCopyCheck(vidsoft_vdp1_thread_context.ram));
         YAB_PROF_END(PROF_VDP1_SNAPSHOT);
         }
         VidsoftVdp1Start(vidsoft_vdp1_thread_context.ram, Vdp1Regs, erase, vdp1backframebuffer);
         vdp1_st_eager++;
      }
      if (erase)
         Vdp1External.manualerase = 0;   /* as the erase itself does */

      Vdp1FakeDrawCommands(Vdp1Ram, Vdp1Regs);
      {
         Vdp1Job *j = &vdp1_job[VidsoftFbIndex(vdp1backframebuffer)];
         j->clipx = Vdp1FakeClipX2;   /* read only while the job is pending */
         j->clipy = Vdp1FakeClipY2;
      }
   }
   else
   {
      VIDSoftVdp1DrawStartBody(Vdp1Regs, vdp1backframebuffer);
      VDP1RLOG(Vdp1LogStart(Vdp1Ram));
      Vdp1DrawCommands(Vdp1Ram, Vdp1Regs, vdp1backframebuffer);
   }
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp1DrawEnd(void)
{
}

//////////////////////////////////////////////////////////////////////////////

static INLINE u16  Vdp1ReadPattern16( u32 base, u32 offset , u8 * ram) {

   u16 dot = T1ReadByte(ram, (base + (offset >> 1)) & 0x7FFFF);
  if ((offset & 0x1) == 0) dot >>= 4; // Even pixel
  else dot &= 0xF; // Odd pixel
  return dot;
}

static INLINE u16  Vdp1ReadPattern256(u32 base, u32 offset, u8 * ram) {

   return T1ReadByte(ram, (base + offset) & 0x7FFFF) & 0xFF;
}

static INLINE u16  Vdp1ReadPattern64k(u32 base, u32 offset, u8 * ram) {

  return T1ReadWord(ram, ( base + 2*offset) & 0x7FFFF);
}

////////////////////////////////////////////////////////////////////////////////

static INLINE u32 alphablend16(u32 d, u32 s, u32 level)
{
	int r,g,b,sr,sg,sb,dr,dg,db;

	int invlevel = 256-level;
	sr = s & 0x001f; dr = d & 0x001f; 
	r = (sr*level + dr*invlevel)>>8; r&= 0x1f;
	sg = s & 0x03e0; dg = d & 0x03e0;
	g = (sg*level + dg*invlevel)>>8; g&= 0x03e0;
	sb = s & 0x7c00; db = d & 0x7c00;
	b = (sb*level + db*invlevel)>>8; b&= 0x7c00;
	return r|g|b;
}

/* COLOR_PARAMS: vidsoftquad.h */

VDP1_TLS COLOR_PARAMS leftColumnColor;

VDP1_TLS int currentPixel;
VDP1_TLS int currentPixelIsVisible;
VDP1_TLS int characterWidth;
VDP1_TLS int characterHeight;

static int getpixel(int linenumber, int currentlineindex, vdp1cmd_struct *cmd, u8 * ram) {

	u32 characterAddress;
	u32 colorlut;
	u16 colorbank;
	u8 SPD;
	int endcode;
	int endcodesEnabled;
	int untexturedColor = 0;
	int isTextured = 1;
	int currentShape = cmd->CMDCTRL & 0x7;
	int flip;

   characterAddress = cmd->CMDSRCA << 3;
   colorbank = cmd->CMDCOLR;
   /* a colour lookup table sits on a 32-byte boundary: the address's two low bits are not used */
	colorlut = (u32)(colorbank & 0xFFFC) << 3;
   SPD = ((cmd->CMDPMOD & 0x40) != 0);//show the actual color of transparent pixels if 1 (they won't be drawn transparent)
   endcodesEnabled = ((cmd->CMDPMOD & 0x80) == 0) ? 1 : 0;
   flip = (cmd->CMDCTRL & 0x30) >> 4;

	/* 4 polygon, 5 polyline, 6 line, and 7, a polyline too: one colour, no texture */
	if(currentShape >= 4) {
		isTextured = 0;
      untexturedColor = cmd->CMDCOLR;
	}

	switch( flip ) {
		case 1:
			// Horizontal flipping
			currentlineindex = characterWidth - currentlineindex-1;
			break;
		case 2:
			// Vertical flipping
			linenumber = characterHeight - linenumber-1;

			break;
		case 3:
			// Horizontal/Vertical flipping
			linenumber = characterHeight - linenumber-1;
			currentlineindex = characterWidth - currentlineindex-1;
			break;
	}

   switch ((cmd->CMDPMOD >> 3) & 0x7)
	{
		case 0x0: //4bpp bank
			endcode = 0xf;
			currentPixel = Vdp1ReadPattern16( characterAddress + (linenumber*(characterWidth>>1)), currentlineindex , ram);
			if(isTextured && endcodesEnabled && currentPixel == endcode)
				return 1;
			if (!((currentPixel == 0) && !SPD)) 
				currentPixel = (colorbank &0xfff0)| currentPixel;
			currentPixelIsVisible = 0xf;
			break;

		case 0x1://4bpp lut
			endcode = 0xf;
         currentPixel = Vdp1ReadPattern16(characterAddress + (linenumber*(characterWidth >> 1)), currentlineindex, ram);
			if(isTextured && endcodesEnabled && currentPixel == endcode)
				return 1;
			if (!(currentPixel == 0 && !SPD))
				currentPixel = T1ReadWord(ram, (currentPixel * 2 + colorlut) & 0x7FFFF);
			currentPixelIsVisible = 0xffff;
			break;
		case 0x2://8pp bank (64 color)
		case 0x3://128 color
			{
				/* The byte is tested whole: 0 is transparent and 0xFF the end code. The colour is
				   its low 6 or 7 bits under the colour bank's high bits, so 0x40, 0x80 and 0xC0
				   are colour 0, drawn, and 0x3F, 0x7F and 0xBF colour 63, not end codes. */
				const int mask = ((cmd->CMDPMOD >> 3) & 0x7) == 2 ? 0x3f : 0x7f;
				endcode = 0xff;
				currentPixel = Vdp1ReadPattern256(characterAddress + (linenumber*characterWidth), currentlineindex, ram);
				if(isTextured && endcodesEnabled && currentPixel == endcode)
					return 1;
				currentPixelIsVisible = mask;
				if (currentPixel != 0 || SPD)
				{
					currentPixel = (colorbank & ~mask) | (currentPixel & mask);//dead or alive needs colorbank to be masked
					currentPixelIsVisible = 0xffff;
				}
			}
			break;
		case 0x4://256 color
			endcode = 0xff;
         currentPixel = Vdp1ReadPattern256(characterAddress + (linenumber*characterWidth), currentlineindex, ram);
			if(isTextured && endcodesEnabled && currentPixel == endcode)
				return 1;
			currentPixelIsVisible = 0xff;
			if (!((currentPixel == 0) && !SPD)) 
				currentPixel = (colorbank&0xff00) | currentPixel;
			break;
		case 0x5://16bpp bank
		case 0x6://prohibited, used by (at least) Beach de Reach and seems to behave like 0x5
			endcode = 0x7fff;
         currentPixel = Vdp1ReadPattern64k((characterAddress & ~0xFu) + (linenumber*characterWidth * 2), currentlineindex, ram);
			if(isTextured && endcodesEnabled && currentPixel == endcode)
				return 1;

			/* the transparent pixel in 16bpp is supposed to be 0x0000
			but some games use pixels with invalid values and expect
			them to be transparent (see vdp1 doc p. 92) */
			if (!(currentPixel & 0x8000) && !SPD)
				currentPixel = 0;

			currentPixelIsVisible = 0xffff;
			break;
	}

	if(!isTextured)
		currentPixel = untexturedColor;

	return 0;
}

static int gouraudAdjust( int color, int tableValue )
{
	color += (tableValue - 0x10);

	if ( color < 0 ) color = 0;
	if ( color > 0x1f ) color = 0x1f;

	return color;
}

static int CheckDil(int y, Vdp1 * regs)
{
   int dil = (regs->FBCR >> 2) & 1;

   if (vdp1interlace == 2)
   {
      if (dil)
      {
         if ((y & 1) == 0)
            return 1;
      }
      else
      {
         if ((y & 1))
            return 1;
      }
   }

   return 0;
}

static INLINE int IsUserClipped(int x, int y, Vdp1* regs)
{
   return !(x >= regs->userclipX1 &&
      x <= regs->userclipX2 &&
      y >= regs->userclipY1 &&
      y <= regs->userclipY2);
}

static INLINE int IsSystemClipped(int x, int y, Vdp1* regs)
{
   return !(x >= 0 &&
      x <= regs->systemclipX2 &&
      y >= 0 &&
      y <= regs->systemclipY2);
}

int IsClipped(int x, int y, Vdp1* regs, vdp1cmd_struct * cmd)
{
   if (cmd->CMDPMOD & 0x0400)//user clipping enabled
   {
      int is_user_clipped = IsUserClipped(x, y, regs);

      if (((cmd->CMDPMOD >> 9) & 0x3) == 0x3)//outside clipping mode
         is_user_clipped = !is_user_clipped;

      return is_user_clipped || IsSystemClipped(x, y, regs);
   }
   else
   {
      return IsSystemClipped(x, y, regs);
   }
}

static void putpixel8(int x, int y, Vdp1 * regs, vdp1cmd_struct *cmd, u8 * back_framebuffer) {

    int y2 = y / vdp1interlace;
    u8 * iPix = &back_framebuffer[(y2 * vdp1width) + x];
    int mesh = cmd->CMDPMOD & 0x0100;
    int SPD = ((cmd->CMDPMOD & 0x40) != 0);//show the actual color of transparent pixels if 1 (they won't be drawn transparent)

    if (y2 < vdp1_row_lo || y2 >= vdp1_row_hi)
        return;

    if (iPix >= (back_framebuffer + 0x40000))
        return;

    if (CheckDil(y, regs))
       return;

    currentPixel &= 0xFF;

    if (mesh && ((x ^ y2) & 1)) {
       return;
    }

    if (IsClipped(x, y, regs, cmd))
       return;

    if ( SPD || (currentPixel & currentPixelIsVisible))
    {
        switch( cmd->CMDPMOD & 0x7 )//we want bits 0,1,2
        {
        default:
        case 0:	// replace
            if (!((currentPixel == 0) && !SPD))
                VDP1W(*(iPix)) = currentPixel;
            break;
        }
    }
}

static void putpixel(int x, int y, Vdp1* regs, vdp1cmd_struct * cmd, u8 * back_framebuffer) {

	u16* iPix;
	int mesh = cmd->CMDPMOD & 0x0100;
	int SPD = ((cmd->CMDPMOD & 0x40) != 0);//show the actual color of transparent pixels if 1 (they won't be drawn transparent)
   int original_y = y;

   if (CheckDil(y, regs))
      return;

	y /= vdp1interlace;
   if (y < vdp1_row_lo || y >= vdp1_row_hi)
      return;
   iPix = &((u16 *)back_framebuffer)[(y * vdp1width) + x];

   if (iPix >= (u16*)(back_framebuffer + 0x40000))
		return;

	if(mesh && (x^y)&1)
		return;

   if (IsClipped(x, original_y, regs, cmd))
      return;

	if (cmd->CMDPMOD & (1 << 15))
	{
		if (currentPixel) {
			VDP1W(*iPix) |= 0x8000;
			return;
		}
	}

	if ( SPD || (currentPixel & currentPixelIsVisible))
	{
		switch( cmd->CMDPMOD & 0x7 )//we want bits 0,1,2
		{
		case 0:	// replace
			if (!((currentPixel == 0) && !SPD)) 
				VDP1W(*(iPix)) = currentPixel;
			break;
		case 1: // shadow
			if (*(iPix) & (1 << 15)) // only if MSB of framebuffer data is set
				VDP1W(*(iPix)) = ((*iPix & 0x7BDE) >> 1) | 0x8000;
			break;
		case 2: // half luminance
			VDP1W(*(iPix)) = ((currentPixel & ~0x8421) >> 1) | (1 << 15);
			break;
		case 3: // half transparent
			if ( *(iPix) & (1 << 15) )//only if MSB of framebuffer data is set 
				VDP1W(*(iPix)) = (((*iPix & currentPixel & 0x7FFF) + (((*iPix ^ currentPixel) & 0x7BDE) >> 1))) | 0x8000;
			else
				VDP1W(*(iPix)) = currentPixel;
			break;
		case 4: //gouraud
			#define COLOR(r,g,b)    (((r)&0x1F)|(((g)&0x1F)<<5)|(((b)&0x1F)<<10) |0x8000 )

			//handle the special case demonstrated in the sgl chrome demo
			//if we are in a paletted bank mode and the other two colors are unused, adjust the index value instead of rgb
			if(
				(((cmd->CMDPMOD >> 3) & 0x7) != 5) &&
				(((cmd->CMDPMOD >> 3) & 0x7) != 1) && 
				(int)leftColumnColor.g == 16 && 
				(int)leftColumnColor.b == 16) 
			{
				int c = (int)(leftColumnColor.r-0x10);
				if(c < 0) c = 0;
				currentPixel = currentPixel+c;
				VDP1W(*(iPix)) = currentPixel;
				break;
			}
			VDP1W(*(iPix)) = COLOR(
				gouraudAdjust(
				currentPixel&0x001F,
				(int)leftColumnColor.r),

				gouraudAdjust(
				(currentPixel&0x03e0) >> 5,
				(int)leftColumnColor.g),

				gouraudAdjust(
				(currentPixel&0x7c00) >> 10,
				(int)leftColumnColor.b)
				);
			break;
		case 6: // gouraud, then half luminance
		case 7: // gouraud, then half transparent
			{
				/* the dot is shaded first; mode 6 halves it, mode 7 averages it with the
				   framebuffer's dot where that is an RGB one (as modes 2 and 3 do unshaded) */
				const u16 shaded = COLOR(
					gouraudAdjust(currentPixel&0x001F, (int)leftColumnColor.r),
					gouraudAdjust((currentPixel&0x03e0) >> 5, (int)leftColumnColor.g),
					gouraudAdjust((currentPixel&0x7c00) >> 10, (int)leftColumnColor.b));
				if ((cmd->CMDPMOD & 0x7) == 6)
					VDP1W(*(iPix)) = ((shaded & ~0x8421) >> 1) | (1 << 15);
				else if (*(iPix) & (1 << 15))
					VDP1W(*(iPix)) = (((*iPix & shaded & 0x7FFF) + (((*iPix ^ shaded) & 0x7BDE) >> 1))) | 0x8000;
				else
					VDP1W(*(iPix)) = shaded;
			}
			break;
		default: // 5: gouraud with shadow
			VDP1W(*(iPix)) = alphablend16( COLOR((int)leftColumnColor.r,(int)leftColumnColor.g, (int)leftColumnColor.b), currentPixel, (1 << 7) ) | (1 << 15);
			break;
		}
	}
}

static int iterateOverLine(int x1, int y1, int x2, int y2, int greedy, void *data,
   int(*line_callback)(int x, int y, int i, void *data, Vdp1* regs, vdp1cmd_struct * cmd, u8* ram, u8* back_framebuffer), Vdp1* regs, vdp1cmd_struct * cmd, u8 * ram, u8* back_framebuffer) {
	int i, a, ax, ay, dx, dy;

	a = i = 0;
	dx = x2 - x1;
	dy = y2 - y1;
	ax = (dx >= 0) ? 1 : -1;
	ay = (dy >= 0) ? 1 : -1;

	//burning rangers tries to draw huge shapes
	//this will at least let it run
	if(abs(dx) > 999 || abs(dy) > 999)
		return INT_MAX;

	/* The chip's line: the minor axis steps where the line's middle passes, the error term
	   starting half a step in, not after a whole run (kept doubled, less twice the major
	   length: the step is where it reaches 0). A line of 45 degrees is x major. Without the
	   filling points (greedy 0) a line drawn towards lower values of its major axis steps a
	   hair earlier. */
	if (abs(dx) >= abs(dy)) {
		const int inc = 2 * abs(dy), adj = 2 * abs(dx);
		a = -abs(dx) - 1 + ((!greedy && ax < 0) ? 1 : 0);

		for (; x1 != x2; x1 += ax, i++) {
         if (line_callback && line_callback(x1, y1, i, data, regs, cmd, ram, back_framebuffer) != 0) return i + 1;

			a += inc;
			if (a >= 0) {
				a -= adj;
				y1 += ay;

				// Make sure we 'fill holes' the same as the Saturn
				if (greedy) {
					i ++;
					if (ax == ay) {
						if (line_callback &&
                     line_callback(x1 + ax, y1 - ay, i, data, regs, cmd, ram, back_framebuffer) != 0)
							return i + 1;
					} else {
						if (line_callback &&
                     line_callback(x1, y1, i, data, regs, cmd, ram, back_framebuffer) != 0)
							return i + 1;
					}
				}
			}
		}

		// If the line isn't greedy here, we end up with gaps that don't occur on the Saturn
		if (/*(i == 0) || (y1 != y2)*/1) {
         if (line_callback) line_callback(x2, y2, i, data, regs, cmd, ram, back_framebuffer);
			i ++;
		}
	} else {
		const int inc = 2 * abs(dx), adj = 2 * abs(dy);
		a = -abs(dy) - 1 + ((!greedy && ay < 0) ? 1 : 0);

		for (; y1 != y2; y1 += ay, i++) {
         if (line_callback && line_callback(x1, y1, i, data, regs, cmd, ram, back_framebuffer) != 0) return i + 1;

			a += inc;
			if (a >= 0) {
				a -= adj;
				x1 += ax;

				if (greedy) {
					i ++;
					if (ay == ax) {
						if (line_callback &&
                     line_callback(x1, y1, i, data, regs, cmd, ram, back_framebuffer) != 0)
							return i + 1;
					} else {
						if (line_callback &&
                     line_callback(x1 - ax, y1 + ay, i, data, regs, cmd, ram, back_framebuffer) != 0)
							return i + 1;
					}
				}
			}
		}

		if (/*(i == 0) || (y1 != y2)*/1) {
         if (line_callback) line_callback(x2, y2, i, data, regs, cmd, ram, back_framebuffer);
			i ++;
		}
	}

	return i;
}

typedef struct {
	double linenumber;
	const u16 *tix;   /* each point's place in the texture row (QuadWalkTex), or NULL */
	double xredstep;
	double xgreenstep;
	double xbluestep;
	int endcodesdetected;
	int previousStep;
} DrawLineData;

static int DrawLineCallback(int x, int y, int i, void *data, Vdp1* regs, vdp1cmd_struct * cmd, u8* ram, u8* back_framebuffer)
{
	int currentStep;
	DrawLineData *linedata = data;

	leftColumnColor.r += linedata->xredstep;
	leftColumnColor.g += linedata->xgreenstep;
	leftColumnColor.b += linedata->xbluestep;

	currentStep = linedata->tix ? linedata->tix[i] : 0;
	if (getpixel(linedata->linenumber, currentStep, cmd, ram)) {
		if (currentStep != linedata->previousStep) {
			linedata->previousStep = currentStep;
			linedata->endcodesdetected ++;
		}
	} else if (vdp1pixelsize == 2) {
		putpixel(x, y, regs, cmd, back_framebuffer);
	} else {
      putpixel8(x, y, regs, cmd, back_framebuffer);
    }

	if (linedata->endcodesdetected == 2) return -1;

	return 0;
}

/* not inlined: drawQuad() only falls back to it for rare modes */
static __attribute__((noinline)) int DrawLine(int x1, int y1, int x2, int y2, int greedy, double linenumber, const u16 *tix, double xredstep, double xgreenstep, double xbluestep, Vdp1* regs, vdp1cmd_struct *cmd, u8 * ram, u8* back_framebuffer)
{
	DrawLineData data;

	data.linenumber = linenumber;
	data.tix = tix;
	data.xredstep = xredstep;
	data.xgreenstep = xgreenstep;
	data.xbluestep = xbluestep;
	data.endcodesdetected = 0;
	data.previousStep = 123456789;

#ifdef YAB_VDP1LOG
   {
      int r = iterateOverLine(x1, y1, x2, y2, greedy, &data, DrawLineCallback, regs, cmd, ram, back_framebuffer);
      if (r == INT_MAX)
         VDP1RLOG_L999();
      return r;
   }
#else
   return iterateOverLine(x1, y1, x2, y2, greedy, &data, DrawLineCallback, regs, cmd, ram, back_framebuffer);
#endif
}

/* Quad drawing without the per-pixel overhead of DrawLine(): the command's
 * settings are decoded once (Vdp1QuadSetup), the line walk calls the pixel
 * code directly, and clipping is only tested per pixel when a line is not
 * entirely inside the clip area. Everything else follows getpixel() and
 * putpixel() exactly, including the floating point steps, so the output is
 * the same. For colour modes 0-6, on the 16-bit framebuffer and (since VF2,
 * which draws its polygons there in high resolution) the 8-bit one. */
typedef struct {
   u32 characterAddress;
   u16 colorbank;
   u32 colorlut;
   int SPD, endcodesEnabled, flip, colormode, isTextured, untexturedColor;
   int mesh, drawmode, msbon;
   int dil_skip;     /* y parity that CheckDil() rejects, or -1 */
   int user_clip;    /* user clipping: 0 off, 1 inside, 2 outside */
   int fb8;          /* 8-bit framebuffer (putpixel8() instead of putpixel()) */
   int rev;          /* drawn last line first (vidsoftquad.c) */
   int hss;          /* high speed shrink: the texels it reads, even (0) or odd (1), or -1 without it */
} Vdp1QuadState;

static int Vdp1QuadSetup(Vdp1QuadState *st, Vdp1 *regs, vdp1cmd_struct *cmd)
{
   int shape = cmd->CMDCTRL & 0x7;

   st->colormode = (cmd->CMDPMOD >> 3) & 0x7;
   if (st->colormode == 7)
      return 0;
   st->fb8 = vdp1pixelsize != 2;
   st->characterAddress = cmd->CMDSRCA << 3;
   /* a 16-bit pattern starts on a 16-byte boundary, a colour lookup table on a 32-byte one: the
      addresses' low bits are not used */
   if (st->colormode >= 5)
      st->characterAddress &= ~0xFu;
   st->colorbank = cmd->CMDCOLR;
   st->colorlut = (u32)(st->colorbank & 0xFFFC) << 3;
   st->SPD = ((cmd->CMDPMOD & 0x40) != 0);
   st->endcodesEnabled = ((cmd->CMDPMOD & 0x80) == 0) ? 1 : 0;
   st->flip = (cmd->CMDCTRL & 0x30) >> 4;
   st->isTextured = shape < 4;
   st->hss = (st->isTextured && (cmd->CMDPMOD & 0x1000)) ? (regs->FBCR >> 4) & 1 : -1;
   st->untexturedColor = st->isTextured ? 0 : cmd->CMDCOLR;
   st->mesh = cmd->CMDPMOD & 0x0100;
   st->drawmode = cmd->CMDPMOD & 0x7;
   st->msbon = cmd->CMDPMOD & (1 << 15);
   st->dil_skip = -1;
   if (vdp1interlace == 2)
      st->dil_skip = ((regs->FBCR >> 2) & 1) ? 0 : 1;
   st->user_clip = 0;
   if (cmd->CMDPMOD & 0x0400)
      st->user_clip = (((cmd->CMDPMOD >> 9) & 0x3) == 0x3) ? 2 : 1;
   return 1;
}

/* the drawing modes of putpixel() */
static INLINE __attribute__((always_inline)) int Vdp1QuadPut(const int drawmode, const int colormode, const int SPD,
   u16 *iPix, int cp, double lr, double lg, double lb)
{
   switch (drawmode)
   {
   case 0: // replace
      if (!((cp == 0) && !SPD))
         VDP1W(*iPix) = cp;
      break;
   case 1: // shadow
      if (*iPix & (1 << 15))
         VDP1W(*iPix) = ((*iPix & 0x7BDE) >> 1) | 0x8000;
      break;
   case 2: // half luminance
      VDP1W(*iPix) = ((cp & ~0x8421) >> 1) | (1 << 15);
      break;
   case 3: // half transparent
      if (*iPix & (1 << 15))
         VDP1W(*iPix) = (((*iPix & cp & 0x7FFF) + (((*iPix ^ cp) & 0x7BDE) >> 1))) | 0x8000;
      else
         VDP1W(*iPix) = cp;
      break;
   case 4: // gouraud
      if (colormode != 5 && colormode != 1 && (int)lg == 16 && (int)lb == 16)
      {
         int c = (int)(lr - 0x10);
         if (c < 0) c = 0;
         cp = cp + c;
         VDP1W(*iPix) = cp;
         break;
      }
      VDP1W(*iPix) = COLOR(gouraudAdjust(cp & 0x001F, (int)lr),
                    gouraudAdjust((cp & 0x03e0) >> 5, (int)lg),
                    gouraudAdjust((cp & 0x7c00) >> 10, (int)lb));
      break;
   case 6: // gouraud, then half luminance
   case 7: // gouraud, then half transparent (as putpixel())
      {
         const u16 shaded = COLOR(gouraudAdjust(cp & 0x001F, (int)lr),
                                  gouraudAdjust((cp & 0x03e0) >> 5, (int)lg),
                                  gouraudAdjust((cp & 0x7c00) >> 10, (int)lb));
         if (drawmode == 6)
            VDP1W(*iPix) = ((shaded & ~0x8421) >> 1) | (1 << 15);
         else if (*iPix & (1 << 15))
            VDP1W(*iPix) = (((*iPix & shaded & 0x7FFF) + (((*iPix ^ shaded) & 0x7BDE) >> 1))) | 0x8000;
         else
            VDP1W(*iPix) = shaded;
      }
      break;
   default: // 5: gouraud with shadow
      VDP1W(*iPix) = alphablend16(COLOR((int)lr, (int)lg, (int)lb), cp, (1 << 7)) | (1 << 15);
      break;
   }
   return cp;
}

/* points of the line being drawn, in iterateOverLine() order, packed as
 * (u16)x | y << 16 (both stay within +-2000; QuadWalk() in vidsoftquad.c) */
static u32 quad_pt_buf[2][2048];
/* and, of a textured line, each point's place in the texture row (QuadWalkTex()) */
static u16 quad_tx_buf[2][2048];
/* the quad's lines' texture steps: worked out again when a line's length differs from the
   last one's (drawQuad() empties it for each quad) */
static QuadTexStep quad_tex_step[2];

/* QuadLine and QuadPen: vidsoftquad.h */

/* DrawLineCallback(), i.e. getpixel() then putpixel() (putpixel8() if F8),
 * for each point of a line. CM and DM are a constant colour and drawing mode
 * for a specialised copy, or -1 to read them from the line. */
static INLINE __attribute__((always_inline)) QuadPen QuadPlotPoints(const int CM, const int DM, const int F8, const QuadLine L, QuadPen pen)
{
   const int colormode = CM >= 0 ? CM : L.colormode;
   const int drawmode = DM >= 0 ? DM : L.drawmode;
   int k, cp = pen.cp, vis = pen.vis;
   double lr = pen.lr, lg = pen.lg, lb = pen.lb;
   int endcodesdetected = 0, previousStep = 123456789;

   for (k = 0; k < L.n; k++)
   {
      const int px = (s16)L.pts[k], py = (s32)L.pts[k] >> 16;
      int currentStep, endcode = 0;
      u32 idx;

      lr += L.xredstep; lg += L.xgreenstep; lb += L.xbluestep;
      currentStep = L.tix[k];
      idx = (L.flip & 1) ? (u32)(L.cw - currentStep - 1) : (u32)currentStep;

      /* Without end codes the texel only matters if the point is plotted,
       * so check that first (the same tests as below, IsClipped() inlined) */
      if (!L.endcodes)
      {
         int yy, pos, clipped;
         if ((py & 1) == L.dil_skip)
            continue;
         yy = L.interlace == 2 ? py / 2 : py;
         pos = (yy * L.width) + px;
         if (!(yy >= L.row_lo && yy < L.row_hi && pos < (F8 ? 0x40000 : 0x20000)) || (L.mesh && ((px ^ yy) & 1)))
            continue;
         if (!L.noclip)
         {
            clipped = !(px >= 0 && px <= L.regs->systemclipX2 && py >= 0 && py <= L.regs->systemclipY2);
            if (L.user_clip)
            {
               int uc = !(px >= L.regs->userclipX1 && px <= L.regs->userclipX2 &&
                          py >= L.regs->userclipY1 && py <= L.regs->userclipY2);
               if (L.user_clip == 2)
                  uc = !uc;
               clipped = clipped || uc;
            }
            if (clipped)
               continue;
         }
      }

      switch (colormode)
      {
      case 0:
         cp = Vdp1ReadPattern16(L.rowaddr, idx, L.ram);
         if (L.endcodes && cp == 0xf) { endcode = 1; break; }
         if (!((cp == 0) && !L.SPD)) cp = (L.colorbank & 0xfff0) | cp;
         vis = 0xf;
         break;
      case 1:
         cp = Vdp1ReadPattern16(L.rowaddr, idx, L.ram);
         if (L.endcodes && cp == 0xf) { endcode = 1; break; }
         if (!(cp == 0 && !L.SPD)) cp = T1ReadWord(L.ram, (cp * 2 + L.colorlut) & 0x7FFFF);
         vis = 0xffff;
         break;
      case 2:
      case 3:
         {
            /* as getpixel(): the whole byte for transparency and the end code */
            const int mask = colormode == 2 ? 0x3f : 0x7f;
            cp = Vdp1ReadPattern256(L.rowaddr, idx, L.ram);
            if (L.endcodes && cp == 0xff) { endcode = 1; break; }
            vis = mask;
            if (cp != 0 || L.SPD)
            {
               cp = (L.colorbank & ~mask) | (cp & mask);
               vis = 0xffff;
            }
         }
         break;
      case 4:
         cp = Vdp1ReadPattern256(L.rowaddr, idx, L.ram);
         if (L.endcodes && cp == 0xff) { endcode = 1; break; }
         vis = 0xff;
         if (!((cp == 0) && !L.SPD)) cp = (L.colorbank & 0xff00) | cp;
         break;
      default:
         cp = Vdp1ReadPattern64k(L.rowaddr, idx, L.ram);
         if (L.endcodes && cp == 0x7fff) { endcode = 1; break; }
         if (!(cp & 0x8000) && !L.SPD) cp = 0;
         vis = 0xffff;
         break;
      }

      if (endcode)
      {
         if (currentStep != previousStep)
         {
            previousStep = currentStep;
            endcodesdetected++;
         }
      }
      else
      {
         if (!L.isTextured) cp = L.untexturedColor;
         if (F8)
         {
            /* putpixel8(): rows, buffer end, CheckDil(), then the colour is
             * cut to 8 bits, then mesh and clipping; replace mode only */
            int yy = L.interlace == 2 ? py / 2 : py;
            int pos = (yy * L.width) + px;
            if (yy >= L.row_lo && yy < L.row_hi && pos < 0x40000 && (py & 1) != L.dil_skip)
            {
               cp &= 0xFF;
               if (!(L.mesh && ((px ^ yy) & 1)) && (L.noclip || !IsClipped(px, py, L.regs, L.cmd)) &&
                   (L.SPD || (cp & vis)) && !((cp == 0) && !L.SPD))
                  VDP1W(L.fb8[pos]) = cp;
            }
         }
         else if ((py & 1) != L.dil_skip) /* CheckDil() */
         {
            int yy = L.interlace == 2 ? py / 2 : py; /* py / vdp1interlace without a divide */
            int pos = (yy * L.width) + px;
            if (yy >= L.row_lo && yy < L.row_hi && pos < 0x20000 && !(L.mesh && ((px ^ yy) & 1)) &&
                (L.noclip || !IsClipped(px, py, L.regs, L.cmd)))
            {
               if (L.msbon && cp)
                  VDP1W(L.fb[pos]) |= 0x8000;
               else if (L.SPD || (cp & vis))
                  cp = Vdp1QuadPut(drawmode, colormode, L.SPD, &L.fb[pos], cp, lr, lg, lb);
            }
         }
      }
      /* the last point is plotted after iterateOverLine()'s loop, where
       * DrawLineCallback()'s result no longer matters */
      if (endcodesdetected == 2 && k < L.n - 1)
         break;
   }

   pen.cp = cp;
   pen.vis = vis;
   pen.lr = lr;
   pen.lg = lg;
   pen.lb = lb;
   return pen;
}

/* The common case of 3D games (NiGHTS: 92% of the points drawn): a 16-colour
 * texture through a colour lookup table, Gouraud shaded, the whole line
 * inside the clip window, no mesh, end codes, MSB-on or double interlace.
 * Gives exactly what QuadPlotPoints(1, 4, ...) gives; that copy keeps the
 * tests for all the other cases and runs out of registers (about 15 values
 * reloaded from the stack per point, ~130 cycles a point on the Miyoo). */
static QuadPen QuadPlotCM1Gouraud(const QuadLine *Lp, QuadPen pen)
{
   const u32 *const pts = Lp->pts;
   u16 *const fb = Lp->fb;
   const u8 *const ram = Lp->ram;
   const u32 rowaddr = Lp->rowaddr, colorlut = Lp->colorlut;
   const int SPD = Lp->SPD, width = Lp->width, row_lo = Lp->row_lo, row_hi = Lp->row_hi;
   const int flip = Lp->flip & 1, cwm1 = Lp->cw - 1;
   const u16 *const tix = Lp->tix;
   const int n = Lp->n;
   const double rs = Lp->xredstep, gs = Lp->xgreenstep, bs = Lp->xbluestep;
   double lr = pen.lr, lg = pen.lg, lb = pen.lb;
   int cp = pen.cp, k;

   for (k = 0; k < n; k++)
   {
      const u32 pt = pts[k];
      const int px = (s16)pt, py = (s32)pt >> 16;
      int cs, pos;
      u32 idx, dots;

      lr += rs; lg += gs; lb += bs;
      cs = tix[k];
      pos = py * width + px;
      if (py < row_lo || py >= row_hi || pos >= 0x20000)
         continue;
      idx = flip ? (u32)(cwm1 - cs) : (u32)cs;
      dots = ram[(rowaddr + (idx >> 1)) & 0x7FFFF];
      cp = (idx & 1) ? (dots & 0xF) : (dots >> 4);
      if (cp == 0 && !SPD)
         continue;                                     /* transparent */
      cp = T1ReadWord((u8 *)ram, (cp * 2 + colorlut) & 0x7FFFF);
      if (SPD || cp)
         VDP1W(fb[pos]) = COLOR(gouraudAdjust(cp & 0x001F, (int)lr),
                         gouraudAdjust((cp & 0x03e0) >> 5, (int)lg),
                         gouraudAdjust((cp & 0x7c00) >> 10, (int)lb));
   }

   pen.cp = cp;
   pen.vis = 0xffff;
   pen.lr = lr;
   pen.lg = lg;
   pen.lb = lb;
   return pen;
}

/* The points of a line that the lean loops plot: inside the system clip
 * rectangle, this thread's rows and, with user clipping "inside" (user_clip
 * 1), the user clip rectangle (IsClipped(): clipped if outside either). The
 * intersection is a rectangle and the walk is monotonic in x and y, so they
 * are one run [*k0, *k1] (*k1 < *k0 when there are none). */
static INLINE __attribute__((always_inline)) void QuadLeanRun(const QuadLine *Lp, int *k0p, int *k1p)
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

/* Replace mode (and CM1 Gouraud) without end codes, mesh, MSB-on, double
 * interlace or user clipping "outside", on lines that may cross the clip
 * window: the points to plot are one run [k0, k1] (QuadLeanRun): only those points
 * are plotted. Gives exactly what
 * QuadPlotPoints() gives; Panzer Dragoon's large 256-colour walls are
 * mostly such lines. */
static INLINE __attribute__((always_inline)) QuadPen QuadPlotLeanBody(const int CM, const int DM, const QuadLine *Lp, QuadPen pen)
{
   const u32 *const pts = Lp->pts;
   u16 *const fb = Lp->fb;
   const u8 *const ram = Lp->ram;
   const u32 rowaddr = Lp->rowaddr, colorlut = Lp->colorlut, colorbank = Lp->colorbank;
   const int SPD = Lp->SPD, width = Lp->width, n = Lp->n;
   const int flip = Lp->flip & 1, cwm1 = Lp->cw - 1;
   const u16 *const tix = Lp->tix;
   const double rs = Lp->xredstep, gs = Lp->xgreenstep, bs = Lp->xbluestep;
   double lr = pen.lr, lg = pen.lg, lb = pen.lb;
   int cp = pen.cp, k, k0, k1, read = 0;

   QuadLeanRun(Lp, &k0, &k1);   /* none: k1 < k0; the colours still advance */

   /* Replace mode has no Gouraud steps (they are 0, the colours stay as
    * they are). With Gouraud the colours are summed in one loop over every
    * point, as QuadPlotPoints() does: the core is built with -ffast-math, and
    * split loops get summed in a different order (different low bits, and
    * (int)lr can land on the other side of an integer). */
   for (k = DM == 4 ? 0 : k0; k <= (DM == 4 ? n - 1 : k1); k++)
   {
      u32 pt;
      int px, py;
      int cs, pos;
      u32 idx;

      if (DM == 4)
      {
         lr += rs; lg += gs; lb += bs;
         if (k < k0 || k > k1)
            continue;
      }
      pt = pts[k];
      px = (s16)pt;
      py = (s32)pt >> 16;
      cs = tix[k];
      pos = py * width + px;
      if (pos >= 0x20000)
         continue;
      idx = flip ? (u32)(cwm1 - cs) : (u32)cs;
      read = 1;
      if (CM == 0 || CM == 1)
      {
         u32 dots = ram[(rowaddr + (idx >> 1)) & 0x7FFFF];
         cp = (idx & 1) ? (dots & 0xF) : (dots >> 4);
         if (cp == 0 && !SPD)
            continue;
         if (CM == 0)
            cp = (colorbank & 0xfff0) | cp;
         else
            cp = T1ReadWord((u8 *)ram, (cp * 2 + colorlut) & 0x7FFFF);
         if (!(SPD || (cp & (CM == 0 ? 0xf : 0xffff))))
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
         VDP1W(fb[pos]) = cp;
      else
         VDP1W(fb[pos]) = COLOR(gouraudAdjust(cp & 0x001F, (int)lr),
                         gouraudAdjust((cp & 0x03e0) >> 5, (int)lg),
                         gouraudAdjust((cp & 0x7c00) >> 10, (int)lb));
   }
   pen.cp = cp;
   if (read)  /* as QuadPlotPoints(): set by the texel reads only */
      pen.vis = CM == 0 ? 0xf : CM == 4 ? 0xff : 0xffff;
   pen.lr = lr;
   pen.lg = lg;
   pen.lb = lb;
   return pen;
}

static QuadPen QuadPlotLeanCM0(const QuadLine *Lp, QuadPen pen) { return QuadPlotLeanBody(0, 0, Lp, pen); }
static QuadPen QuadPlotLeanCM1(const QuadLine *Lp, QuadPen pen) { return QuadPlotLeanBody(1, 0, Lp, pen); }
static QuadPen QuadPlotLeanCM4(const QuadLine *Lp, QuadPen pen) { return QuadPlotLeanBody(4, 0, Lp, pen); }
static QuadPen QuadPlotLeanCM1G(const QuadLine *Lp, QuadPen pen) { return QuadPlotLeanBody(1, 4, Lp, pen); }

/* one big-endian VDP1 RAM word: a single REV16 on ARM (T1ReadWord() leaves
 * the compiler a shift/or pair) */
static INLINE __attribute__((always_inline)) u32 QuadRam16(const u8 *ram, u32 addr)
{
   return __builtin_bswap16(*(const u16 *)(ram + addr));
}

/* gouraudAdjust(color, tableValue) for 0 <= color <= 31: one USAT on ARM */
static INLINE __attribute__((always_inline)) int QuadGouraud5(int color, int tableValue)
{
   int v = color + (tableValue - 0x10);
#if defined(__arm__) && defined(__ARM_FEATURE_SAT)
   __asm__("usat %0, #5, %0" : "+r"(v));
   return v;
#else
   return v < 0 ? 0 : v > 0x1f ? 0x1f : v;
#endif
}

/* The lean loop for RGB textures (colour mode 5) without end codes, replace
 * or Gouraud; no mesh, MSB-on, double interlace or user clipping "outside".
 * As QuadPlotLeanBody(): only the run [k0, k1] (QuadLeanRun) is read and
 * plotted. Gives exactly what QuadPlotPoints(5, DM, 0, ...) gives, including
 * the colour and texel left in the pen. (With end codes, Shining Force III's
 * case, QuadPlotLeanRGBEnd() below is used; ENDC is 0 here.) */
static INLINE __attribute__((always_inline)) QuadPen QuadPlotLeanRGBPlain(const int ENDC, const int DM, const QuadLine *Lp, QuadPen pen)
{
   const u32 *const pts = Lp->pts;
   u16 *const fb = Lp->fb;
   const u8 *const ram = Lp->ram;
   const u32 rowaddr = Lp->rowaddr;
   const int SPD = Lp->SPD, width = Lp->width, n = Lp->n;
   const int flip = Lp->flip & 1, cwm1 = Lp->cw - 1;
   const u16 *const tix = Lp->tix;
   const double rs = Lp->xredstep, gs = Lp->xgreenstep, bs = Lp->xbluestep;
   double lr = pen.lr, lg = pen.lg, lb = pen.lb;
   int cp = pen.cp, vis = pen.vis, k, k0, k1, kfirst, klast;
   int endcodes = 0, previousStep = 123456789;

   QuadLeanRun(Lp, &k0, &k1);
   /* without end codes, points outside the run are skipped before anything
    * is read; with Gouraud the colours still advance on every point */
   kfirst = ENDC || DM == 4 ? 0 : k0;
   klast = ENDC || DM == 4 ? n - 1 : k1;

   for (k = kfirst; k <= klast; k++)
   {
      const u32 pt = pts[k];
      const int px = (s16)pt, py = (s32)pt >> 16;
      const int inside = k >= k0 && k <= k1;
      int cs, pos;
      u32 idx;

      if (DM == 4)
      {
         lr += rs; lg += gs; lb += bs;
      }
      cs = tix[k];
      pos = py * width + px;
      if (!ENDC && (!inside || pos >= 0x20000))
         continue;
      idx = flip ? (u32)(cwm1 - cs) : (u32)cs;
      cp = T1ReadWord((u8 *)ram, (rowaddr + 2 * idx) & 0x7FFFF);
      if (ENDC && cp == 0x7fff)
      {
         if (cs != previousStep)
         {
            previousStep = cs;
            endcodes++;
         }
      }
      else
      {
         if (!(cp & 0x8000) && !SPD)
            cp = 0;
         vis = 0xffff;
         if ((!ENDC || (inside && pos < 0x20000)) && (SPD || cp))
         {
            if (DM == 0)
               VDP1W(fb[pos]) = cp;
            else
               VDP1W(fb[pos]) = COLOR(gouraudAdjust(cp & 0x001F, (int)lr),
                               gouraudAdjust((cp & 0x03e0) >> 5, (int)lg),
                               gouraudAdjust((cp & 0x7c00) >> 10, (int)lb));
         }
      }
      if (ENDC && endcodes == 2 && k < n - 1)
         break;
   }
   pen.cp = cp;
   pen.vis = vis;
   pen.lr = lr;
   pen.lg = lg;
   pen.lb = lb;
   return pen;
}

/* The lean loop for RGB textures with end codes (colour mode 5: Shining Force
 * III draws its 3D towns with them), replace or Gouraud; no mesh, MSB-on,
 * double interlace or user clipping "outside". Every point's texel is read
 * first, as QuadPlotPoints() reads it before any test: 0x7fff is an end code
 * (not plotted; the second distinct one ends the line), the others are
 * plotted inside the run [k0, k1] (QuadLeanRun). The walk stops at k1: later
 * points are never plotted, and what they would leave behind (the texel and
 * its visibility; Gouraud colours) is not read again: the next line starts
 * with getpixel(), which sets the texel and visibility, and every Gouraud
 * line (drawmode 4) starts from its own colours (drawQuad()). The same
 * plotted pixels as QuadPlotPoints(5, DM, 0, ...). */
static INLINE __attribute__((always_inline)) QuadPen QuadPlotLeanRGBEnd(const int DM, const QuadLine *Lp, QuadPen pen)
{
   const u32 *const pts = Lp->pts;
   u16 *const fb = Lp->fb;
   const u8 *const ram = Lp->ram;
   const u32 rowaddr = Lp->rowaddr;
   const int SPD = Lp->SPD, width = Lp->width;
   /* cwm1 - cs, or cs: (cs ^ fmask) + fadd */
   const u32 fmask = 0u - (u32)(Lp->flip & 1), fadd = fmask & (u32)Lp->cw;
   const u16 *const tix = Lp->tix;
   const double rs = Lp->xredstep, gs = Lp->xgreenstep, bs = Lp->xbluestep;
   double lr = pen.lr, lg = pen.lg, lb = pen.lb;
   int cp = pen.cp, k, k0, k1;

   QuadLeanRun(Lp, &k0, &k1);
   if (k1 < k0)
      return pen;   /* nothing is plotted */

#define QUAD_RGB_TEXEL(K) \
      cs = tix[(K)]; \
      idx = ((u32)cs ^ fmask) + fadd; \
      cp = QuadRam16(ram, (rowaddr + 2 * idx) & 0x7FFFF);

#define QUAD_RGB_PLOT \
         if (DM == 0) \
            VDP1W(fb[pos]) = cp; \
         else \
            VDP1W(fb[pos]) = COLOR(QuadGouraud5(cp & 0x001F, (int)lr), \
                            QuadGouraud5((cp & 0x03e0) >> 5, (int)lg), \
                            QuadGouraud5((cp & 0x7c00) >> 10, (int)lb));

   int endcodes = 0, previousStep = 123456789;

   /* the points before the run only read and count the end codes */
   for (k = 0; k <= k1; k++)
   {
      const u32 pt = pts[k];
      const int pos = ((s32)pt >> 16) * width + (s16)pt;
      int cs;
      u32 idx;

      if (DM == 4)
      {
         lr += rs; lg += gs; lb += bs;
      }
      QUAD_RGB_TEXEL(k)
      if (cp == 0x7fff)
      {
         if (cs != previousStep)
         {
            previousStep = cs;
            if (++endcodes == 2)
               return pen;
         }
         continue;
      }
      if ((SPD || (cp & 0x8000)) && k >= k0 && pos < 0x20000)
      {
         QUAD_RGB_PLOT
      }
   }
   pen.cp = cp;
   pen.vis = 0xffff;
   pen.lr = lr;
   pen.lg = lg;
   pen.lb = lb;
   return pen;
#undef QUAD_RGB_TEXEL
#undef QUAD_RGB_PLOT
}

static __attribute__((noinline)) QuadPen QuadPlotLeanRGB(const QuadLine *Lp, QuadPen pen) { return QuadPlotLeanRGBPlain(0, 0, Lp, pen); }
static __attribute__((noinline)) QuadPen QuadPlotLeanRGBG(const QuadLine *Lp, QuadPen pen) { return QuadPlotLeanRGBPlain(0, 4, Lp, pen); }
static __attribute__((noinline)) QuadPen QuadPlotLeanRGBE(const QuadLine *Lp, QuadPen pen) { return QuadPlotLeanRGBEnd(0, Lp, pen); }
static __attribute__((noinline)) QuadPen QuadPlotLeanRGBEG(const QuadLine *Lp, QuadPen pen) { return QuadPlotLeanRGBEnd(4, Lp, pen); }

/* Untextured polygons in replace mode (Dragon Force's menu panels): what
 * QuadPlotPoints(-1, 0, 0, ...) gives for them. No end codes (untextured),
 * so the points outside the run (QuadLeanRun) are skipped before anything
 * else; each point of the run reads a texel that is then replaced by the
 * command's colour: the colour, its visibility mask (vis, by colour mode) and
 * whether it is plotted are the same for every point. No mesh, MSB-on,
 * double interlace or user clipping "outside"; no Gouraud steps in replace
 * mode. */
static __attribute__((noinline)) QuadPen QuadPlotFill(const QuadLine *Lp, QuadPen pen)
{
   const u32 *const pts = Lp->pts;
   u16 *const fb = Lp->fb;
   const int width = Lp->width, SPD = Lp->SPD, cp = Lp->untexturedColor;
   const int vis = Lp->colormode == 0 ? 0xf : Lp->colormode == 2 ? 0x3f : Lp->colormode == 3 ? 0x7f :
                   Lp->colormode == 4 ? 0xff : 0xffff;
   const int plot = (SPD || (cp & vis)) && !(cp == 0 && !SPD);
   int k, k0, k1, any = 0;

   QuadLeanRun(Lp, &k0, &k1);
   for (k = k0; k <= k1; k++)
   {
      const u32 pt = Lp->pts[k];
      const int pos = ((s32)pt >> 16) * width + (s16)pt;
      if (pos >= 0x20000)
         continue;
      any = 1;
      if (plot)
         VDP1W(fb[pos]) = cp;
   }
   (void)pts;
   if (any)
   {
      pen.cp = cp;
      pen.vis = vis;
   }
   return pen;
}

/* The lean loop for the 8-bit framebuffer (high resolution: Virtua Fighter 2
 * draws 95% of its polygon area as 128-colour textures this way): no end codes
 * (a 128-colour texel can never equal its end code 0xFF), mesh or Gouraud
 * steps, user clipping only when the whole line is inside it. putpixel8()
 * only replaces, so what is written is the texel's colour cut to 8 bits:
 * for CM0 (bank & 0xf0) | t, CM1 the low byte of the table colour, CM3
 * (bank & 0x80) | t, CM4 t; nothing when t is 0 without SPD (and for CM1
 * when the table colour's low byte is 0). As in QuadPlotLeanBody() the points
 * inside the clip area and this thread's rows are one run [k0, k1]; double
 * interlace (one field) is tested per point. Gives exactly what
 * QuadPlotPoints(CM, -1, 1, ...) gives. */
static INLINE __attribute__((always_inline)) QuadPen QuadPlotLean8Body(const int CM, const QuadLine *Lp, QuadPen pen)
{
   const u32 *const pts = Lp->pts;
   u8 *const fb8 = Lp->fb8;
   const u8 *const ram = Lp->ram;
   const u32 rowaddr = Lp->rowaddr, colorlut = Lp->colorlut, colorbank = Lp->colorbank;
   const int SPD = Lp->SPD, width = Lp->width, n = Lp->n;
   const int flip = Lp->flip & 1, cwm1 = Lp->cw - 1;
   const u16 *const tix = Lp->tix;
   const int il = Lp->interlace == 2, dil = Lp->dil_skip;
   const int xhi = Lp->regs->systemclipX2, yhi = Lp->regs->systemclipY2;
   const int rlo = Lp->row_lo, rhi = Lp->row_hi;
   int cp = pen.cp, k, k0 = 0, k1 = n - 1, read = 0;

#define LEAN8_IN(pt) ((s16)(pt) >= 0 && (s16)(pt) <= xhi && ((s32)(pt) >> 16) >= 0 && ((s32)(pt) >> 16) <= yhi && \
                      (il ? ((s32)(pt) >> 17) : ((s32)(pt) >> 16)) >= rlo && (il ? ((s32)(pt) >> 17) : ((s32)(pt) >> 16)) < rhi)
   while (k0 < n && !LEAN8_IN(pts[k0]))
      k0++;
   while (k1 >= k0 && !LEAN8_IN(pts[k1]))
      k1--;
#undef LEAN8_IN

   for (k = k0; k <= k1; k++)
   {
      const u32 pt = pts[k];
      const int px = (s16)pt, py = (s32)pt >> 16;
      int cs, pos, yy;
      u32 idx, t;

      cs = tix[k];
      if ((py & 1) == dil)
         continue;
      yy = il ? py >> 1 : py;   /* py >= 0 inside [k0, k1] */
      pos = yy * width + px;
      if (pos >= 0x40000)
         continue;
      idx = flip ? (u32)(cwm1 - cs) : (u32)cs;
      read = 1;
      if (CM == 0 || CM == 1)
      {
         u32 dots = ram[(rowaddr + (idx >> 1)) & 0x7FFFF];
         t = (idx & 1) ? (dots & 0xF) : (dots >> 4);
      }
      else if (CM == 3)
         t = ram[(rowaddr + idx) & 0x7FFFF] & 0x7F;
      else /* CM == 4 */
         t = ram[(rowaddr + idx) & 0x7FFFF];
      if (t == 0 && !SPD)
      {
         cp = 0;
         continue;
      }
      if (CM == 0)
         cp = (colorbank & 0xf0) | t;
      else if (CM == 1)
      {
         cp = T1ReadWord((u8 *)ram, (t * 2 + colorlut) & 0x7FFFF) & 0xFF;
         if (cp == 0 && !SPD)
            continue;
      }
      else if (CM == 3)
         cp = (colorbank & 0x80) | t;
      else
         cp = t;
      VDP1W(fb8[pos]) = cp;
   }
   pen.cp = cp;
   if (read)
      pen.vis = CM == 0 ? 0xf : CM == 1 ? 0xffff : CM == 3 ? 0x7f : 0xff;
   return pen;
}

static QuadPen QuadPlotLean8CM0(const QuadLine *Lp, QuadPen pen) { return QuadPlotLean8Body(0, Lp, pen); }
static QuadPen QuadPlotLean8CM1(const QuadLine *Lp, QuadPen pen) { return QuadPlotLean8Body(1, Lp, pen); }
static QuadPen QuadPlotLean8CM3(const QuadLine *Lp, QuadPen pen) { return QuadPlotLean8Body(3, Lp, pen); }
static QuadPen QuadPlotLean8CM4(const QuadLine *Lp, QuadPen pen) { return QuadPlotLean8Body(4, Lp, pen); }

/* Untextured polygons on the 8-bit framebuffer (high resolution: Virtua
 * Fighter's fighters, Die Hard Arcade's large flat shapes): what
 * QuadPlotPoints(CM, -1, 1, ...) gives for them. Untextured means no end codes,
 * so the texel the general loop reads is replaced by the command's colour, cut
 * to 8 bits by putpixel8(): the colour, its visibility mask (by colour mode)
 * and whether it is plotted are the same for every point, so only the point
 * tests are left (clip area, double interlace, this thread's rows, buffer
 * end). No mesh, user clipping (unless the whole line is inside it) or
 * Gouraud steps. Kept small, for GCC's per-file inlining limit. */
static __attribute__((noinline)) QuadPen QuadPlotFill8(const QuadLine *Lp, QuadPen pen)
{
   const u32 *const pts = Lp->pts;
   u8 *const fb8 = Lp->fb8;
   const int width = Lp->width, n = Lp->n, SPD = Lp->SPD, cm = Lp->colormode;
   const int il = Lp->interlace == 2, dil = Lp->dil_skip;
   const int xhi = Lp->regs->systemclipX2, yhi = Lp->regs->systemclipY2;
   const int rlo = Lp->row_lo, rhi = Lp->row_hi;
   const int vis = cm == 0 ? 0xf : cm == 2 ? 0x3f : cm == 3 ? 0x7f : cm == 4 ? 0xff : 0xffff;
   const int cp = Lp->untexturedColor & 0xFF;
   const int plot = (SPD || (cp & vis)) && !(cp == 0 && !SPD);
   int k, any = 0;

   for (k = 0; k < n; k++)
   {
      const u32 pt = pts[k];
      const int px = (s16)pt, py = (s32)pt >> 16;
      int yy, pos;

      if (px < 0 || px > xhi || py < 0 || py > yhi || (py & 1) == dil)
         continue;
      yy = il ? py >> 1 : py;
      pos = yy * width + px;
      if (yy < rlo || yy >= rhi || pos >= 0x40000)
         continue;
      any = 1;
      if (plot)
         VDP1W(fb8[pos]) = cp;
   }
   if (any)
   {
      pen.cp = cp;
      pen.vis = vis;
   }
   return pen;
}

/* The other 16-colour lines on the 8-bit framebuffer: untextured ones take
 * QuadPlotFill8(), the rest the general loop (out of line, like the fill) */
static __attribute__((noinline)) QuadPen QuadPlotOther8CM0(const QuadLine *Lp, QuadPen pen)
{
   if (!Lp->isTextured && !Lp->mesh && (Lp->noclip || !Lp->user_clip) && !(Lp->drawmode & 4))
      return QuadPlotFill8(Lp, pen);
   return QuadPlotPoints(0, -1, 1, *Lp, pen);
}

static void DrawLineQuad(const Vdp1QuadState *st, int x1, int y1, int x2, int y2, double linenumber,
   double xredstep, double xgreenstep, double xbluestep, Vdp1 *regs, vdp1cmd_struct *cmd, u8 *ram, u8 *back_framebuffer)
{
   /* Everything used per pixel is a local: the texture reads go through a
    * u8 pointer, after which the compiler would otherwise have to reload
    * every global and struct field */
   u16 *const fb = (u16 *)back_framebuffer;
   u32 *const quad_pt = quad_pt_buf[vdp1_tid];
   u16 *const quad_tx = quad_tx_buf[vdp1_tid];
   const int colormode = st->colormode, flip = st->flip, SPD = st->SPD;
   const int isTextured = st->isTextured, untexturedColor = st->untexturedColor;
   const int mesh = st->mesh, msbon = st->msbon, dil_skip = st->dil_skip;
   const u32 colorbank = st->colorbank, colorlut = st->colorlut;
   const int cw = characterWidth, interlace = vdp1interlace, width = vdp1width;
   /* High speed shrink acts on a line with fewer dots than its texture row has texels to step
      over; such a line has no end codes. */
   const int major = abs(x2 - x1) > abs(y2 - y1) ? abs(x2 - x1) : abs(y2 - y1);
   const int eos = major < cw - 1 ? st->hss : -1;
   const int endcodes = isTextured && st->endcodesEnabled && eos < 0;
   int line = (int)linenumber;
   u32 rowaddr;
   int n;
   int noclip;

   if (flip & 2)
      line = characterHeight - line - 1;
   switch (colormode)
   {
   case 0: case 1: rowaddr = st->characterAddress + (line * (cw >> 1)); break;
   case 2: case 3: case 4: rowaddr = st->characterAddress + (line * cw); break;
   default: rowaddr = st->characterAddress + (line * cw * 2); break;
   }

   {
      /* every point the walk visits lies within the endpoints' box */
      int minx = x1 < x2 ? x1 : x2, maxx = x1 < x2 ? x2 : x1;
      int miny = y1 < y2 ? y1 : y2, maxy = y1 < y2 ? y2 : y1;
      noclip = minx >= 0 && maxx <= regs->systemclipX2 && miny >= 0 && maxy <= regs->systemclipY2;
      if (st->user_clip == 1)
         noclip = noclip && minx >= regs->userclipX1 && maxx <= regs->userclipX2 &&
                  miny >= regs->userclipY1 && maxy <= regs->userclipY2;
      else if (st->user_clip == 2)
         noclip = 0;
   }

   /* the walk of iterateOverLine() with greedy set; point k is plotted with i == k */
   if (abs(x2 - x1) > 999 || abs(y2 - y1) > 999)
   {
      VDP1RLOG_L999();
      return;
   }
   if (!isTextured)
      n = QuadWalk(quad_pt, x1, y1, x2, y2);
   else
   {
      QuadTexStep *const ts = &quad_tex_step[vdp1_tid];
      if (ts->major != major)
         QuadTexStepSet(ts, major, cw, flip & 1, eos);
      /* (end codes are counted from the line's first point, clipped or not) */
      n = QuadWalkTex(quad_pt, quad_tx, x1, y1, x2, y2, ts, noclip || endcodes ? -1 : regs->systemclipX2, regs->systemclipY2);
   }

   if (st->rev)
   {
      /* drawn last line first (vidsoftquad.c) */
      QuadRevLine(vdp1_tid, n, rowaddr, noclip, xredstep, xgreenstep, xbluestep);
      return;
   }

   {
      QuadLine L;
      QuadPen pen;
      int lean;

      L.pts = quad_pt; L.tix = quad_tx; L.fb = fb; L.fb8 = back_framebuffer; L.ram = ram; L.regs = regs; L.cmd = cmd;
      L.rowaddr = rowaddr; L.colorbank = colorbank; L.colorlut = colorlut;
      L.colormode = colormode; L.drawmode = st->drawmode; L.flip = flip; L.SPD = SPD;
      L.endcodes = endcodes; L.isTextured = isTextured; L.untexturedColor = untexturedColor;
      L.mesh = mesh; L.msbon = msbon; L.dil_skip = dil_skip; L.cw = cw;
      L.interlace = interlace; L.width = width; L.noclip = noclip; L.n = n; L.user_clip = st->user_clip;
      L.row_lo = vdp1_row_lo; L.row_hi = vdp1_row_hi;
      L.xredstep = xredstep; L.xgreenstep = xgreenstep; L.xbluestep = xbluestep;
      pen.cp = currentPixel; pen.vis = currentPixelIsVisible;
      pen.lr = leftColumnColor.r; pen.lg = leftColumnColor.g; pen.lb = leftColumnColor.b;
      if (st->fb8)
      {
         /* 8-bit framebuffer: MSB-on and the drawing mode don't apply
          * (putpixel8() only replaces), a 128-colour texel never matches its
          * end code, and without Gouraud the colour steps are 0 */
         const int lean8 = !(L.endcodes && colormode != 3) && !L.mesh && L.isTextured &&
                           (L.noclip || !L.user_clip) && !(L.drawmode & 4);
         switch (colormode)
         {
         case 0: pen = lean8 ? QuadPlotLean8CM0(&L, pen) : QuadPlotOther8CM0(&L, pen); break;
         case 1: pen = lean8 ? QuadPlotLean8CM1(&L, pen) : QuadPlotPoints(1, -1, 1, L, pen); break;
         case 2: pen = QuadPlotPoints(2, -1, 1, L, pen); break;
         case 3: pen = lean8 ? QuadPlotLean8CM3(&L, pen) : QuadPlotPoints(3, -1, 1, L, pen); break;
         case 4: pen = lean8 ? QuadPlotLean8CM4(&L, pen) : QuadPlotPoints(4, -1, 1, L, pen); break;
         default: pen = QuadPlotPoints(-1, -1, 1, L, pen); break;
         }
         currentPixel = pen.cp;
         currentPixelIsVisible = pen.vis;
         leftColumnColor.r = pen.lr;
         leftColumnColor.g = pen.lg;
         leftColumnColor.b = pen.lb;
         return;
      }

      /* the lean copies: no end codes, mesh, MSB-on or double interlace, and
       * no user clipping "outside" (QuadLeanRun) */
      lean = !L.endcodes && !L.mesh && !L.msbon && L.dil_skip < 0 && L.isTextured &&
             (L.noclip || L.user_clip != 2);

      /* RGB textures (end codes allowed) and untextured replace mode */
      if (!L.mesh && !L.msbon && L.dil_skip < 0 && (L.noclip || L.user_clip != 2) &&
          ((L.isTextured && colormode == 5 && (L.drawmode == 0 || L.drawmode == 4)) ||
           (!L.isTextured && L.drawmode == 0)))
      {
         if (!L.isTextured)
            pen = QuadPlotFill(&L, pen);
         else if (L.endcodes)
            pen = L.drawmode == 4 ? QuadPlotLeanRGBEG(&L, pen) : QuadPlotLeanRGBE(&L, pen);
         else
            pen = L.drawmode == 4 ? QuadPlotLeanRGBG(&L, pen) : QuadPlotLeanRGB(&L, pen);
         currentPixel = pen.cp;
         currentPixelIsVisible = pen.vis;
         leftColumnColor.r = pen.lr;
         leftColumnColor.g = pen.lg;
         leftColumnColor.b = pen.lb;
         return;
      }

      /* specialised copies for the common colour and drawing modes */
      switch (colormode * 8 + L.drawmode)
      {
      case 0 * 8 + 0:
         pen = lean ? QuadPlotLeanCM0(&L, pen) : QuadPlotPoints(0, 0, 0, L, pen);
         break;
      case 0 * 8 + 4: pen = QuadPlotPoints(0, 4, 0, L, pen); break;
      case 1 * 8 + 0:
         pen = lean ? QuadPlotLeanCM1(&L, pen) : QuadPlotPoints(1, 0, 0, L, pen);
         break;
      case 1 * 8 + 4:
         if (lean && L.noclip)
            pen = QuadPlotCM1Gouraud(&L, pen);
         else if (lean)
            pen = QuadPlotLeanCM1G(&L, pen);
         else
            pen = QuadPlotPoints(1, 4, 0, L, pen);
         break;
      /* (64 and 128 colours: Virtua Racing's and Gokujou Parodius's sprites; in the copy
         for any mode below they cost a tenth more) */
      case 2 * 8 + 0: pen = QuadPlotPoints(2, 0, 0, L, pen); break;
      case 3 * 8 + 0: pen = QuadPlotPoints(3, 0, 0, L, pen); break;
      case 4 * 8 + 0:
         pen = lean ? QuadPlotLeanCM4(&L, pen) : QuadPlotPoints(4, 0, 0, L, pen);
         break;
      case 5 * 8 + 0: pen = QuadPlotPoints(5, 0, 0, L, pen); break;
      case 5 * 8 + 4: pen = QuadPlotPoints(5, 4, 0, L, pen); break;
      default:        pen = QuadPlotPoints(-1, -1, 0, L, pen); break;
      }

      currentPixel = pen.cp;
      currentPixelIsVisible = pen.vis;
      leftColumnColor.r = pen.lr;
      leftColumnColor.g = pen.lg;
      leftColumnColor.b = pen.lb;
   }
}

/* 1 / (2 n) for a line's major length n (0 for n = 0: one dot), so that a shaded line divides
   nothing: filled by the first quad that shades */
static double vdp1_half_inv[1024];

/* The chip's shading from level a to level b (5 bits) over `length` dots, as the start and
   step of a sum cut down to whole levels: dot k has (int)(*start + k * *step). The chip counts
   with whole numbers: where the levels are fewer than the dots it puts both ends on their
   levels and changes level at the half-way points (the lower level at a tie); where they are
   as many or more, it spreads the levels over the dots like a shrunk pattern. A hair is added
   so that the sum, in doubles, never falls short of a whole level it should reach. */
static INLINE void Vdp1GouraudRamp(int a, int b, int length, double inv, double *start, double *step)
{
   /* inv: 1 / (2 (length - 1)), shared by a line's three channels (0 for one dot) */
   const int adg = abs(b - a), neg = b < a;
   double slope, off, last;

   if (length <= adg)
   {
      const double i2 = 1.0 / (2.0 * length);
      slope = 2.0 * (adg + 1) * i2;
      off = (adg + 1 - neg) * i2;
      last = 1.0 - i2;
   }
   else
   {
      slope = 2.0 * adg * inv;
      off = (length - 2 + neg) * inv;
      last = 1.0 - inv;
   }
   if (!neg)
   {
      *start = a + off + 1e-7;
      *step = slope;
   }
   else
   {
      /* a - floor(x) as a floor: x is a whole number of the fractions above */
      *start = a - off + last + 1e-7;
      *step = -slope;
   }
}

static INLINE double interpolate(double start, double end, int numberofsteps) {

	double stepvalue = 0;

	if(numberofsteps == 0)
		return 1;

	stepvalue = (end - start) / numberofsteps;

	return stepvalue;
}

typedef union _COLOR { // xbgr x555
	struct {
#ifdef WORDS_BIGENDIAN
	u16 x:1;
	u16 b:5;
	u16 g:5;
	u16 r:5;
#else
     u16 r:5;
     u16 g:5;
     u16 b:5;
     u16 x:1;
#endif
	};
	u16 value;
} COLOR;

VDP1_TLS COLOR gouraudA;
VDP1_TLS COLOR gouraudB;
VDP1_TLS COLOR gouraudC;
VDP1_TLS COLOR gouraudD;

static void gouraudTable(u8* ram, Vdp1* regs, vdp1cmd_struct * cmd)
{
	int gouraudTableAddress;

	gouraudTableAddress = (((unsigned int)cmd->CMDGRDA) << 3);

   gouraudA.value = T1ReadWord(ram, gouraudTableAddress);
   gouraudB.value = T1ReadWord(ram, gouraudTableAddress + 2);
   gouraudC.value = T1ReadWord(ram, gouraudTableAddress + 4);
   gouraudD.value = T1ReadWord(ram, gouraudTableAddress + 6);
}

static int xleft_buf[2][1000], yleft_buf[2][1000], xright_buf[2][1000], yright_buf[2][1000];

static int
storeLineCoords(int x, int y, int i, void *arrays, Vdp1* regs, vdp1cmd_struct * cmd, u8* ram, u8* back_framebuffer) {
	int **intArrays = arrays;

	intArrays[0][i] = x;
	intArrays[1][i] = y;

	return 0;
}

//skip objects that are completely outside of system clipping
int is_pre_clipped(s16 tl_x, s16 tl_y, s16 bl_x, s16 bl_y, s16 tr_x, s16 tr_y, s16 br_x, s16 br_y, Vdp1* regs)
{
   int y_val = regs->systemclipY2;

   if (vdp1interlace)
      y_val *= 2;

   //if all x values are to the left of the screen
   if ((tl_x < 0) &&
      (bl_x < 0) &&
      (tr_x < 0) &&
      (br_x < 0))
      return 1;

   //to the right
   if ((tl_x > regs->systemclipX2) &&
      (bl_x > regs->systemclipX2) &&
      (tr_x > regs->systemclipX2) &&
      (br_x > regs->systemclipX2))
      return 1;

   //above
   if ((tl_y < 0) &&
      (bl_y < 0) &&
      (tr_y < 0) &&
      (br_y < 0))
      return 1;

   //below
   if ((tl_y > y_val) &&
      (bl_y > y_val) &&
      (tr_y > y_val) &&
      (br_y > y_val))
      return 1;

   return 0;
}

//a real vdp1 draws with arbitrary lines
//this is why endcodes are possible
//this is also the reason why half-transparent shading causes moire patterns
//and the reason why gouraud shading can be applied to a single line draw command
static void drawQuad(s16 tl_x, s16 tl_y, s16 bl_x, s16 bl_y, s16 tr_x, s16 tr_y, s16 br_x, s16 br_y, u8 * ram, Vdp1* regs, vdp1cmd_struct * cmd, u8* back_framebuffer){

	int totalleft;
	int totalright;
	int total;
	int i;
	int *intarrays[2];
	int *const xleft = xleft_buf[vdp1_tid], *const yleft = yleft_buf[vdp1_tid];
	int *const xright = xright_buf[vdp1_tid], *const yright = yright_buf[vdp1_tid];

	COLOR_PARAMS topLeftToBottomLeftColorStep = {0,0,0}, topRightToBottomRightColorStep = {0,0,0};
	COLOR_PARAMS leftColumnStart = {0,0,0}, rightColumnStart = {0,0,0};
		
	//how quickly we step through the line arrays
	int leftneg = 0, rightneg = 0, li, ri;

	//a lookup table for the gouraud colors
	COLOR colors[4] = { { 0 } };   /* set and read only for gouraud shading */

	Vdp1QuadState quad_state;
	int quad_fast;
	int miny, maxy, ii;
	int rowa, rowb, rowd;

   if (is_pre_clipped(tl_x, tl_y, bl_x, bl_y, tr_x, tr_y, br_x, br_y, regs))
   {
      VDP1RLOG_WHY("preclip");
      return;
   }

   {
      /* every point drawn lies within the corners' box: nothing to do if
       * that is all in rows another thread draws */
      miny = tl_y; maxy = tl_y;
      if (bl_y < miny) miny = bl_y; if (bl_y > maxy) maxy = bl_y;
      if (tr_y < miny) miny = tr_y; if (tr_y > maxy) maxy = tr_y;
      if (br_y < miny) miny = br_y; if (br_y > maxy) maxy = br_y;
      if (VDP1_ROW(maxy) < vdp1_row_lo || VDP1_ROW(miny) >= vdp1_row_hi)
      {
         /* Line and polyline commands take their first Gouraud colours
          * from the table the previous command loaded (gouraudLineSetup()'s
          * arguments are read before it loads its own). Load it here too, as
          * a thread that draws all rows would, or the colours depend on
          * where the VDP1 split row lies (it moves with timing: Panzer
          * Dragoon's reticle lines changed colour now and then). */
         characterWidth = ((cmd->CMDSIZE >> 8) & 0x3F) * 8;
         characterHeight = cmd->CMDSIZE & 0xFF;
         if ((cmd->CMDPMOD & (1 << 2)) &&   /* drawQuad() returns before it for huge shapes */
             !(abs(bl_x - tl_x) > 999 || abs(bl_y - tl_y) > 999 || abs(br_x - tr_x) > 999 || abs(br_y - tr_y) > 999))
            gouraudTable(ram, regs, cmd);
         VDP1RLOG_WHY("other-thread-rows");
         return;
      }
   }

	characterWidth = ((cmd->CMDSIZE >> 8) & 0x3F) * 8;
   characterHeight = cmd->CMDSIZE & 0xFF;
   quad_fast = Vdp1QuadSetup(&quad_state, regs, cmd);
   quad_state.rev = 0;

	intarrays[0] = xleft; intarrays[1] = yleft;
   totalleft = iterateOverLine(tl_x, tl_y, bl_x, bl_y, 0, intarrays, storeLineCoords, regs, cmd, ram, back_framebuffer);
	intarrays[0] = xright; intarrays[1] = yright;
   totalright = iterateOverLine(tr_x, tr_y, br_x, br_y, 0, intarrays, storeLineCoords, regs, cmd, ram, back_framebuffer);

	//just for now since burning rangers will freeze up trying to draw huge shapes
	if(totalleft == INT_MAX || totalright == INT_MAX)
	{
		VDP1RLOG_WHY("edge>999");
		return;
	}

	total = totalleft > totalright ? totalleft : totalright;

   if (cmd->CMDPMOD & (1 << 2)) {

		gouraudTable(ram, regs, cmd);

		{ colors[0] = gouraudA; colors[1] = gouraudD; colors[2] = gouraudB; colors[3] = gouraudC; }

		if (vdp1_half_inv[1] == 0)
		{
			int n;
			for (n = 1023; n > 0; n--)
				vdp1_half_inv[n] = 0.5 / n;
		}
		/* each side shades over its own points */
		const double leftinv = totalleft > 1 ? 1.0 / (2.0 * (totalleft - 1)) : 0;
		const double rightinv = totalright > 1 ? 1.0 / (2.0 * (totalright - 1)) : 0;
		Vdp1GouraudRamp(colors[0].r, colors[1].r, totalleft, leftinv, &leftColumnStart.r, &topLeftToBottomLeftColorStep.r);
		Vdp1GouraudRamp(colors[0].g, colors[1].g, totalleft, leftinv, &leftColumnStart.g, &topLeftToBottomLeftColorStep.g);
		Vdp1GouraudRamp(colors[0].b, colors[1].b, totalleft, leftinv, &leftColumnStart.b, &topLeftToBottomLeftColorStep.b);

		Vdp1GouraudRamp(colors[2].r, colors[3].r, totalright, rightinv, &rightColumnStart.r, &topRightToBottomRightColorStep.r);
		Vdp1GouraudRamp(colors[2].g, colors[3].g, totalright, rightinv, &rightColumnStart.g, &topRightToBottomRightColorStep.g);
		Vdp1GouraudRamp(colors[2].b, colors[3].b, totalright, rightinv, &rightColumnStart.b, &topRightToBottomRightColorStep.b);
	}

	/* The two sides are stepped together, one line for each point of the longer; the shorter
	   moves on where its own middle passes (the chip's rule, as for its lines), a hair earlier
	   when it runs towards lower values of its major axis. */
	leftneg = (abs(bl_y - tl_y) > abs(bl_x - tl_x) ? bl_y - tl_y : bl_x - tl_x) < 0;
	rightneg = (abs(br_y - tr_y) > abs(br_x - tr_x) ? br_y - tr_y : br_x - tr_x) < 0;

   /* a quad whose mode never reads the framebuffer is drawn last line first,
    * skipping the points a later line wrote (vidsoftquad.c) */
#ifndef YAB_VDP1LOG
   if (quad_fast)
      quad_state.rev = QuadRevStart(vdp1_tid, cmd, regs, ram, back_framebuffer, quad_state.fb8, quad_state.dil_skip,
                                    characterWidth, vdp1interlace, vdp1width, vdp1_row_lo, vdp1_row_hi,
                                    VDP1_ROW(miny), VDP1_ROW(maxy), quad_pt_buf[vdp1_tid], quad_tx_buf[vdp1_tid]);
#endif

   /* the texture's rows over the quad's lines, as the chip steps through them (a flipped
      texture's from its last row: the lines' own code turns the count round) */
   Vdp1TexelRule(total, characterHeight > 0 ? characterHeight - 1 : 0, (cmd->CMDCTRL & 0x20) != 0, &rowa, &rowb, &rowd);
   quad_tex_step[vdp1_tid].major = -1;

	for(ii = 0; ii < total; ii++) {

		int xlinelength, ldx, ldy;

		COLOR_PARAMS leftToRightStep = {0,0,0};

		i = quad_state.rev ? total - 1 - ii : ii;
		li = ri = i;
		if (totalleft != totalright)
		{
			if (totalleft != total)
				li = (2 * (totalleft - 1) * i + total - 2 + leftneg) / (2 * (total - 1));
			else
				ri = (2 * (totalright - 1) * i + total - 2 + rightneg) / (2 * (total - 1));
		}
		{
			/* skip lines that are all in rows another thread draws */
			int ya = yleft[li], yb = yright[ri];
			int miny = ya < yb ? ya : yb, maxy = ya < yb ? yb : ya;
			if (VDP1_ROW(maxy) < vdp1_row_lo || VDP1_ROW(miny) >= vdp1_row_hi)
				continue;
			/* and, on the fast path, lines that lie outside the system
			 * clipping area: every point of the walk is within the
			 * endpoints' box, so none would be plotted, and nothing a line
			 * computes carries over to the next one there */
			if (quad_fast)
			{
				int xa = xleft[li], xb = xright[ri];
				int minx = xa < xb ? xa : xb, maxx = xa < xb ? xb : xa;
				if (maxx < 0 || minx > regs->systemclipX2 || maxy < 0 || miny > regs->systemclipY2)
					continue;
			}
		}

		/* the length of the line: the number of points iterateOverLine()
		 * visits with greedy set, which is |dx| + |dy| + 1 (it steps along
		 * the major axis and adds a point for every minor step) */
		ldx = abs(xright[ri] - xleft[li]);
		ldy = abs(yright[ri] - yleft[li]);
		xlinelength = (ldx > 999 || ldy > 999) ? INT_MAX : ldx + ldy + 1;

		//gouraud interpolation
		if(cmd->CMDPMOD & (1 << 2)) {

			//for each new line we need to step once more through each column
			//and add the orignal color + the number of steps taken times the step value to the bottom of the shape
			//to get the current colors to use to interpolate across the line

			/* the two sides' levels on this line, whole, then the line's own shading between
			   them: over its major length as the chip counts it; the line's loops add a step
			   before each point (the filling points of a slanted line among them, which share
			   out the same span) */
			{
				const int lr = (int)(leftColumnStart.r + topLeftToBottomLeftColorStep.r * li);
				const int lg = (int)(leftColumnStart.g + topLeftToBottomLeftColorStep.g * li);
				const int lb = (int)(leftColumnStart.b + topLeftToBottomLeftColorStep.b * li);
				const int rr = (int)(rightColumnStart.r + topRightToBottomRightColorStep.r * ri);
				const int rg = (int)(rightColumnStart.g + topRightToBottomRightColorStep.g * ri);
				const int rb = (int)(rightColumnStart.b + topRightToBottomRightColorStep.b * ri);
				const int major = ldx > ldy ? ldx : ldy;
				const int len = major + 1, dr = rr - lr, dg = rg - lg, db = rb - lb;
				const double inv = vdp1_half_inv[major < 1024 ? major : 0];

				if (len > 31 || (abs(dr) < len && abs(dg) < len && abs(db) < len))
				{
					/* Vdp1GouraudRamp() where the levels are fewer than the dots, the three
					   channels together: the step is the levels over the major length, the start
					   half a step short of the next level (rising) or just under it (falling) */
					const double inv2 = inv + inv, up = (len - 2) * inv + 1e-7, down = 1.0 - len * inv + 1e-7;
					leftToRightStep.r = dr * inv2; leftColumnColor.r = lr + (dr < 0 ? down : up);
					leftToRightStep.g = dg * inv2; leftColumnColor.g = lg + (dg < 0 ? down : up);
					leftToRightStep.b = db * inv2; leftColumnColor.b = lb + (db < 0 ? down : up);
				}
				else
				{
					Vdp1GouraudRamp(lr, rr, len, inv, &leftColumnColor.r, &leftToRightStep.r);
					Vdp1GouraudRamp(lg, rg, len, inv, &leftColumnColor.g, &leftToRightStep.g);
					Vdp1GouraudRamp(lb, rb, len, inv, &leftColumnColor.b, &leftToRightStep.b);
				}
				if (ldx && ldy && xlinelength != INT_MAX)
				{
					/* a slanted line: each point's share of a major step */
					const double share = (double)major / (xlinelength - 1);
					leftToRightStep.r *= share; leftToRightStep.g *= share; leftToRightStep.b *= share;
				}
				leftColumnColor.r -= leftToRightStep.r;
				leftColumnColor.g -= leftToRightStep.g;
				leftColumnColor.b -= leftToRightStep.b;
			}
		}

		if (quad_fast)
			DrawLineQuad(&quad_state,
				xleft[li],
				yleft[li],
				xright[ri],
				yright[ri],
				(rowa * i + rowb) / rowd,
				leftToRightStep.r,
				leftToRightStep.g,
				leftToRightStep.b,
				regs, cmd, ram, back_framebuffer);
		else
		DrawLine(
			xleft[li],
			yleft[li],
			xright[ri],
			yright[ri],
			1,
			(rowa * i + rowb) / rowd,
			/* (colour mode 7's lines, drawn point by point: no high speed shrink) */
			xlinelength != INT_MAX && (cmd->CMDCTRL & 0x7) < 4 ?
				(QuadTexStepSet(&quad_tex_step[vdp1_tid], ldx > ldy ? ldx : ldy, characterWidth, (cmd->CMDCTRL >> 4) & 1, -1),
				 QuadWalkTex(quad_pt_buf[vdp1_tid], quad_tx_buf[vdp1_tid], xleft[li], yleft[li], xright[ri], yright[ri],
				             &quad_tex_step[vdp1_tid], -1, 0), quad_tx_buf[vdp1_tid]) : NULL,
			leftToRightStep.r,
			leftToRightStep.g,
			leftToRightStep.b,
         regs,
         cmd,
         ram, back_framebuffer
			);
	}
}

void VIDSoftVdp1NormalSpriteDraw(u8 * ram, Vdp1 * regs, u8 * back_framebuffer) {

	s16 topLeftx,topLefty,topRightx,topRighty,bottomRightx,bottomRighty,bottomLeftx,bottomLefty;
	int spriteWidth;
	int spriteHeight;
   vdp1cmd_struct cmd;
	Vdp1ReadCommand(&cmd, regs->addr, ram);

	topLeftx = cmd.CMDXA + regs->localX;
	topLefty = cmd.CMDYA + regs->localY;
	spriteWidth = ((cmd.CMDSIZE >> 8) & 0x3F) * 8;
	spriteHeight = cmd.CMDSIZE & 0xFF;

	topRightx = topLeftx + (spriteWidth - 1);
	topRighty = topLefty;
	bottomRightx = topLeftx + (spriteWidth - 1);
	bottomRighty = topLefty + (spriteHeight - 1);
	bottomLeftx = topLeftx;
	bottomLefty = topLefty + (spriteHeight - 1);

   drawQuad(topLeftx, topLefty, bottomLeftx, bottomLefty, topRightx, topRighty, bottomRightx, bottomRighty, ram, regs, &cmd, back_framebuffer);
}

void VIDSoftVdp1ScaledSpriteDraw(u8* ram, Vdp1*regs, u8 * back_framebuffer){

	s32 topLeftx,topLefty,topRightx,topRighty,bottomRightx,bottomRighty,bottomLeftx,bottomLefty;
	int x0,y0,x1,y1;
   vdp1cmd_struct cmd;
   Vdp1ReadCommand(&cmd, regs->addr, ram);

	x0 = cmd.CMDXA + regs->localX;
	y0 = cmd.CMDYA + regs->localY;

	/* The zoom point, two bits for each axis: 0 the far side is point C's (two corners), 1 point
	   A is the near side and the size (point B) runs from it, 2 A is the middle, 3 the far
	   side. The halves of an odd or negative size are the chip's: size >> 1 before A, the rest
	   after. The values the manual leaves out (1 to 4, 8, 12) mix the two-corner rule on one
	   axis with a zoom point on the other. */
	switch ((cmd.CMDCTRL >> 8) & 0x3)
	{
	case 0:
		x1 = cmd.CMDXC + regs->localX;
		break;
	case 1:
		x1 = x0 + cmd.CMDXB;
		break;
	case 2:
		x1 = x0 + ((cmd.CMDXB + 1) >> 1);
		x0 -= cmd.CMDXB >> 1;
		break;
	default:
		x1 = x0;
		x0 -= cmd.CMDXB;
		break;
	}
	switch ((cmd.CMDCTRL >> 10) & 0x3)
	{
	case 0:
		y1 = cmd.CMDYC + regs->localY;
		break;
	case 1:
		y1 = y0 + cmd.CMDYB;
		break;
	case 2:
		y1 = y0 + ((cmd.CMDYB + 1) >> 1);
		y0 -= cmd.CMDYB >> 1;
		break;
	default:
		y1 = y0;
		y0 -= cmd.CMDYB;
		break;
	}

	topLeftx = x0;
	topLefty = y0;

	topRightx = x1;
	topRighty = topLefty;

	bottomRightx = x1;
	bottomRighty = y1;

	bottomLeftx = topLeftx;
	bottomLefty = y1;

   drawQuad(topLeftx, topLefty, bottomLeftx, bottomLefty, topRightx, topRighty, bottomRightx, bottomRighty, ram, regs, &cmd, back_framebuffer);
}

void VIDSoftVdp1DistortedSpriteDraw(u8* ram, Vdp1*regs, u8 * back_framebuffer) {

	s32 xa,ya,xb,yb,xc,yc,xd,yd;
   vdp1cmd_struct cmd;

   Vdp1ReadCommand(&cmd, regs->addr, ram);

    xa = (s32)(cmd.CMDXA + regs->localX);
    ya = (s32)(cmd.CMDYA + regs->localY);

    xb = (s32)(cmd.CMDXB + regs->localX);
    yb = (s32)(cmd.CMDYB + regs->localY);

    xc = (s32)(cmd.CMDXC + regs->localX);
    yc = (s32)(cmd.CMDYC + regs->localY);

    xd = (s32)(cmd.CMDXD + regs->localX);
    yd = (s32)(cmd.CMDYD + regs->localY);

    drawQuad(xa, ya, xd, yd, xb, yb, xc, yc, ram, regs, &cmd, back_framebuffer);
}

static void gouraudLineSetup(double * redstep, double * greenstep, double * bluestep, int length, COLOR table1, COLOR table2, u8* ram, Vdp1* regs, vdp1cmd_struct * cmd, u8 * back_framebuffer) {

	gouraudTable(ram ,regs, cmd);

	*redstep =interpolate(table1.r,table2.r,length);
	*greenstep =interpolate(table1.g,table2.g,length);
	*bluestep =interpolate(table1.b,table2.b,length);

	leftColumnColor.r = table1.r;
	leftColumnColor.g = table1.g;
	leftColumnColor.b = table1.b;
}

void VIDSoftVdp1PolylineDraw(u8* ram, Vdp1*regs, u8 * back_framebuffer)
{
	int X[4];
	int Y[4];
	double redstep = 0, greenstep = 0, bluestep = 0;
	int length;
   vdp1cmd_struct cmd;

   Vdp1ReadCommand(&cmd, regs->addr, ram);

	X[0] = (int)regs->localX + (int)Vdp1Coord(T1ReadWord(ram, regs->addr + 0x0C));
	Y[0] = (int)regs->localY + (int)Vdp1Coord(T1ReadWord(ram, regs->addr + 0x0E));
	X[1] = (int)regs->localX + (int)Vdp1Coord(T1ReadWord(ram, regs->addr + 0x10));
	Y[1] = (int)regs->localY + (int)Vdp1Coord(T1ReadWord(ram, regs->addr + 0x12));
	X[2] = (int)regs->localX + (int)Vdp1Coord(T1ReadWord(ram, regs->addr + 0x14));
	Y[2] = (int)regs->localY + (int)Vdp1Coord(T1ReadWord(ram, regs->addr + 0x16));
	X[3] = (int)regs->localX + (int)Vdp1Coord(T1ReadWord(ram, regs->addr + 0x18));
	Y[3] = (int)regs->localY + (int)Vdp1Coord(T1ReadWord(ram, regs->addr + 0x1A));

   length = iterateOverLine(X[0], Y[0], X[1], Y[1], 1, NULL, NULL, regs, &cmd, ram, back_framebuffer);
   gouraudLineSetup(&redstep, &greenstep, &bluestep, length, gouraudA, gouraudB, ram, regs, &cmd, back_framebuffer);
   DrawLine(X[0], Y[0], X[1], Y[1], 0, 0, 0, redstep, greenstep, bluestep, regs, &cmd, ram, back_framebuffer);

   length = iterateOverLine(X[1], Y[1], X[2], Y[2], 1, NULL, NULL, regs, &cmd, ram, back_framebuffer);
   gouraudLineSetup(&redstep, &greenstep, &bluestep, length, gouraudB, gouraudC, ram, regs, &cmd, back_framebuffer);
   DrawLine(X[1], Y[1], X[2], Y[2], 0, 0, 0, redstep, greenstep, bluestep, regs, &cmd, ram, back_framebuffer);

   length = iterateOverLine(X[2], Y[2], X[3], Y[3], 1, NULL, NULL, regs, &cmd, ram, back_framebuffer);
   gouraudLineSetup(&redstep, &greenstep, &bluestep, length, gouraudD, gouraudC, ram, regs, &cmd, back_framebuffer);
   DrawLine(X[3], Y[3], X[2], Y[2], 0, 0, 0, redstep, greenstep, bluestep, regs, &cmd, ram, back_framebuffer);

   length = iterateOverLine(X[3], Y[3], X[0], Y[0], 1, NULL, NULL, regs, &cmd, ram, back_framebuffer);
   gouraudLineSetup(&redstep, &greenstep, &bluestep, length, gouraudA, gouraudD, ram, regs, &cmd, back_framebuffer);
   DrawLine(X[0], Y[0], X[3], Y[3], 0, 0, 0, redstep, greenstep, bluestep, regs, &cmd, ram, back_framebuffer);
}

void VIDSoftVdp1LineDraw(u8* ram, Vdp1*regs, u8* back_framebuffer)
{
	int x1, y1, x2, y2;
	double redstep = 0, greenstep = 0, bluestep = 0;
	int length;
   vdp1cmd_struct cmd;

   Vdp1ReadCommand(&cmd, regs->addr, ram);

	x1 = (int)regs->localX + (int)Vdp1Coord(T1ReadWord(ram, regs->addr + 0x0C));
	y1 = (int)regs->localY + (int)Vdp1Coord(T1ReadWord(ram, regs->addr + 0x0E));
	x2 = (int)regs->localX + (int)Vdp1Coord(T1ReadWord(ram, regs->addr + 0x10));
	y2 = (int)regs->localY + (int)Vdp1Coord(T1ReadWord(ram, regs->addr + 0x12));

   length = iterateOverLine(x1, y1, x2, y2, 1, NULL, NULL, regs, &cmd, ram, back_framebuffer);
   gouraudLineSetup(&redstep, &bluestep, &greenstep, length, gouraudA, gouraudB, ram, regs, &cmd, back_framebuffer);
   DrawLine(x1, y1, x2, y2, 0, 0, 0, redstep, greenstep, bluestep, regs, &cmd, ram, back_framebuffer);
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp1UserClipping(u8* ram, Vdp1*regs)
{
   /* clipping coordinates are 13 bits, unsigned; local ones 11, signed */
   regs->userclipX1 = T1ReadWord(ram, regs->addr + 0xC) & 0x1FFF;
   regs->userclipY1 = T1ReadWord(ram, regs->addr + 0xE) & 0x1FFF;
   regs->userclipX2 = T1ReadWord(ram, regs->addr + 0x14) & 0x1FFF;
   regs->userclipY2 = T1ReadWord(ram, regs->addr + 0x16) & 0x1FFF;
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp1SystemClipping(u8* ram, Vdp1*regs)
{
   regs->systemclipX1 = 0;
   regs->systemclipY1 = 0;
   regs->systemclipX2 = T1ReadWord(ram, regs->addr + 0x14) & 0x1FFF;
   regs->systemclipY2 = T1ReadWord(ram, regs->addr + 0x16) & 0x1FFF;
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp1LocalCoordinate(u8* ram, Vdp1*regs)
{
   regs->localX = (s16)(T1ReadWord(ram, regs->addr + 0xC) << 5) >> 5;
   regs->localY = (s16)(T1ReadWord(ram, regs->addr + 0xE) << 5) >> 5;
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp1ReadFrameBuffer(u32 type, u32 addr, void * out)
{
   u32 val;

   VidsoftVdp1RunJob(VidsoftFbIndex(vdp1backframebuffer));
   VidsoftWaitForVdp1Thread();

   switch (type)
   {
   case 0:
#ifndef WORDS_BIGENDIAN
      if (vdp1pixelsize == 2)
         addr ^= 1;
#endif
      val = T1ReadByte(vdp1backframebuffer, addr);
      *(u8*)out = val;
      break;
   case 1:
      val = T1ReadWord(vdp1backframebuffer, addr);
#ifndef WORDS_BIGENDIAN
      val = BSWAP16L(val);
#endif
      *(u16*)out = val;
      break;
   case 2:
      /* two words, as case 1 reads them: Burning Rangers DMAs its fires out
         of the framebuffer this way (a 176x112 picture drawn at half size,
         shown zoomed on NBG1 and added to the scene) */
      val = T1ReadWord(vdp1backframebuffer, addr);
#ifndef WORDS_BIGENDIAN
      val = BSWAP16L(val);
#endif
      {
         u32 lo = T1ReadWord(vdp1backframebuffer, (addr + 2) & 0x3FFFF);
#ifndef WORDS_BIGENDIAN
         lo = BSWAP16L(lo);
#endif
         val = (val << 16) | (lo & 0xFFFF);
      }
      *(u32*)out = val;
      break;
   default:
      break;
   }
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp1WriteFrameBuffer(u32 type, u32 addr, u32 val)
{
   VidsoftVdp1RunJob(VidsoftFbIndex(vdp1backframebuffer));
   VidsoftWaitForVdp1Thread();

   switch (type)
   {
   case 0:
#ifndef WORDS_BIGENDIAN
      /* 16-bit pixels are stored in host order: the SH-2's even byte is
         the pixel's high byte (Need for Speed's loading pictures are
         unpacked into the framebuffer partly a byte at a time) */
      if (vdp1pixelsize == 2)
         addr ^= 1;
#endif
      T1WriteByte(vdp1backframebuffer, addr, val);
      break;
   case 1:
#ifndef WORDS_BIGENDIAN
      val = BSWAP16L(val);
#endif
      T1WriteWord(vdp1backframebuffer, addr, val);
      break;
   case 2:
#ifndef WORDS_BIGENDIAN
      val = BSWAP32(val);
#endif
      val = (val & 0xffff) << 16 | (val & 0xffff0000) >> 16;
      T1WriteLong(vdp1backframebuffer, addr, val);
      break;
   default:
      break;
   }
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp1SwapFrameBuffer(void)
{
   VidsoftVdp1NoteSwap(((Vdp1Regs->FBCR & 2) == 0) || Vdp1External.manualchange);
   if (((Vdp1Regs->FBCR & 2) == 0) || Vdp1External.manualchange)
   {
		u8 *temp;
      if (vidsoft_vdp1_thread_enabled)
      {
         VidsoftWaitForVdp1Thread();
      }

      temp = vdp1frontframebuffer;
      vdp1frontframebuffer = vdp1backframebuffer;
      vdp1backframebuffer = temp;
      vidsoft_vdp1_front_gen++;
      Vdp1External.manualchange = 0;
   }
}

//////////////////////////////////////////////////////////////////////////////

/* A frame changed with no list to draw (PTMR not 2), in the automatic mode:
 * the chip erases the buffer it stops showing all the same (Mednafen). A draw
 * erases the back buffer as it starts; without one, this does. */
void VIDSoftVdp1EraseUndrawn(void)
{
   const int idx = VidsoftFbIndex(vdp1backframebuffer);

   if (vidsoft_vdp1_thread_enabled)
   {
      /* a list kept for this buffer: gone if the erase covers it */
      if (vdp1_job[idx].pending && VidsoftModeKey(&vdp1_job[idx].regs) == VidsoftModeKey(Vdp1Regs) &&
          VidsoftEraseCovers(Vdp1Regs, &vdp1_job[idx]))
      {
         vdp1_job[idx].pending = 0;
         vdp1_st_replaced++;
      }
      VidsoftVdp1RunJob(idx);
      VidsoftWaitForVdp1Thread();
   }
   VidsoftVdp1Erase(Vdp1Regs, vdp1backframebuffer);
}

void VIDSoftVdp1EraseFrameBuffer(Vdp1* regs, u8 * back_framebuffer)
{
   if (((regs->FBCR & 2) == 0) || Vdp1External.manualerase)
   {
      VidsoftVdp1Erase(regs, back_framebuffer);
      Vdp1External.manualerase = 0;
   }
}

static void VidsoftVdp1Erase(const Vdp1* regs, u8 * back_framebuffer)
{
   int i,i2;
   int w,h;
   /* read once: the compiler takes the stores below as able to change it */
   const int width = vdp1width;

   {
      h = (regs->EWRR & 0x1FF) + 1;
      if (h > vdp1height) h = vdp1height;
      /* The erase window's X3 is the first column left alone (Mednafen:
       * x_bound = X3 << 3), and at least one 8-pixel group is erased.
       * Erasing one group more wiped the start of the off-screen area that
       * Gokujou Parodius draws into and checksums at player select. */
      w = VidsoftEraseRight(regs);
      if (w > vdp1width) w = vdp1width;

      if (vdp1pixelsize == 2)
      {
         for (i2 = (regs->EWLR & 0x1FF); i2 < h; i2++)
         {
            for (i = ((regs->EWLR >> 6) & 0x1F8); i < w; i++)
               ((u16 *)back_framebuffer)[(i2 * width) + i] = regs->EWDR;
         }
      }
      else
      {
         w = regs->EWRR >> 9;
         w *= 16;

         for (i2 = (regs->EWLR & 0x1FF); i2 < h; i2++)
         {
            for (i = ((regs->EWLR >> 6) & 0x1F8); i < w; i++)
            {
               int pos = (i2 * width) + i;

               if (pos < 0x3FFFF)
                  back_framebuffer[pos] = regs->EWDR & 0xFF;
            }
         }
      }
   }
}
