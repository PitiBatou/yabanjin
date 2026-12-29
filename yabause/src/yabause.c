/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  Copyright 2003-2005 Guillaume Duhamel
    Copyright 2004-2006 Theo Berkau
    Copyright 2006      Anders Montonen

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

/*! \file yabause.c
    \brief Yabause main emulation functions and interface for the ports
*/

#include <sys/types.h>
#ifdef WIN32
#include <windows.h>
#endif
#include <string.h>
#include "yabause.h"
#include "yabprof.h"
#include "cheat.h"
#include "cs0.h"
#include "cs2.h"
#include "debug.h"
#include "error.h"
#include "memory.h"
#include "peripheral.h"
#include "scsp.h"
#include "scspdsp.h"
#include "scu.h"
#include "sh2core.h"
#include "smpc.h"
#include "stv.h"
#include "vidsoft.h"
#include "vdp2.h"
#include "yui.h"

#include "sh2_dynarec/sh2_dynarec.h"

//////////////////////////////////////////////////////////////////////////////

yabsys_struct yabsys;
const char *bupfilename = NULL;

u32 saved_scsp_cycles = 0;//fixed point
u32 saved_m68k_cycles = 0;   // a field of the SCSP's save state
/* The x86 and x86-64 recompilers' frame loops keep their 68K remainder here (linkage_x*.s) */
int saved_centicycles;
//////////////////////////////////////////////////////////////////////////////

void YabauseChangeTiming(int freqtype) {
   // Setup all the variables related to timing

   const double freq_base = yabsys.IsPal ? 28437500.0
      : (39375000.0 / 11.0) * 8.0;  // i.e. 8 * 3.579545... = 28.636363... MHz
   const double freq_mult = (freqtype == CLKTYPE_26MHZ) ? 15.0/16.0 : 1.0;
   const double freq_shifted = (freq_base * freq_mult) * (1 << YABSYS_TIMING_BITS);
   const double usec_shifted = 1.0e6 * (1 << YABSYS_TIMING_BITS);
   const double deciline_time = yabsys.IsPal ? 1.0 /  50        / 313 / 10
                                             : 1.0 / (60/1.001) / 263 / 10;

   yabsys.DecilineCount = 0;
   yabsys.LineCount = 0;
   yabsys.CurSH2FreqType = freqtype;
   yabsys.DecilineStop = (u32) (freq_shifted * deciline_time + 0.5);
   yabsys.SH2CycleFrac = 0;
   yabsys.DecilineUsec = (u32) (usec_shifted * deciline_time + 0.5);
   yabsys.UsecFrac = 0;
}

//////////////////////////////////////////////////////////////////////////////

int YabauseInit(yabauseinit_struct *init)
{

   // Need to set this first, so init routines see it
   yabsys.UseThreads = init->usethreads;
   yabsys.NumThreads = init->numthreads;
   yabsys.use_sh2_dma_timing = init->use_sh2_dma_timing;
   yabsys.use_scu_dma_timing = init->use_scu_dma_timing;
   yabsys.sh2_cache_enabled = init->sh2_cache_enabled;

   // Initialize both cpu's
   if (SH2Init() != 0)
   {
      YabSetError(YAB_ERR_CANNOTINIT, _("SH2"));
      return -1;
   }

   if ((BiosRom = T2MemoryInit(0x80000)) == NULL)
      return -1;

   if ((HighWram = T2MemoryInit(0x100000)) == NULL)
      return -1;

   if ((LowWram = T2MemoryInit(0x100000)) == NULL)
      return -1;

   if ((BupRam = T1MemoryInit(0x10000)) == NULL)
      return -1;

   if (LoadBackupRam(init->buppath) != 0)
      FormatBackupRam(BupRam, 0x10000);

   BupRamWritten = 0;

   bupfilename = init->buppath;

   if (CartInit(init->cartpath, init->carttype) != 0)
   {
      YabSetError(YAB_ERR_CANNOTINIT, _("Cartridge"));
      return -1;
   }

   if (VideoInit() != 0)
   {
      YabSetError(YAB_ERR_CANNOTINIT, _("Video"));
      return -1;
   }

   // Start the controllers (the port's)
   if (YuiInputInit() != 0)
   {
      YabSetError(YAB_ERR_CANNOTINIT, _("Peripheral"));
      return -1;
   }

   if (Cs2Init(init->carttype, init->cdcoretype, init->cdpath) != 0)
   {
      YabSetError(YAB_ERR_CANNOTINIT, _("CS2"));
      return -1;
   }

   if (ScuInit() != 0)
   {
      YabSetError(YAB_ERR_CANNOTINIT, _("SCU"));
      return -1;
   }

   if (ScspInit() != 0)
   {
      YabSetError(YAB_ERR_CANNOTINIT, _("SCSP/M68K"));
      return -1;
   }

   if (Vdp1Init() != 0)
   {
      YabSetError(YAB_ERR_CANNOTINIT, _("VDP1"));
      return -1;
   }

   if (Vdp2Init() != 0)
   {
      YabSetError(YAB_ERR_CANNOTINIT, _("VDP2"));
      return -1;
   }

   if (SmpcInit(init->regionid) != 0)
   {
      YabSetError(YAB_ERR_CANNOTINIT, _("SMPC"));
      return -1;
   }

   if (CheatInit() != 0)
   {
      YabSetError(YAB_ERR_CANNOTINIT, _("Cheat System"));
      return -1;
   }

   MappedMemoryInit(MSH2, SSH2);
   YabauseSetVideoFormat(init->videoformattype);
   YabauseChangeTiming(CLKTYPE_26MHZ);

   if (init->biospath != NULL && strlen(init->biospath) && init->biospath_for_region)
   {
      const char *p;
      SmpcRecheckRegion(); /* the disc's region (SmpcReset reads it again) */
      p = init->biospath_for_region(SmpcInternalVars->regionid);
      if (p != NULL && strlen(p))
         init->biospath = p;
   }

   // The games run on a real BIOS only
   if (init->biospath == NULL || LoadBios(init->biospath) != 0)
   {
      YabSetError(YAB_ERR_FILENOTFOUND, (void *)(init->biospath ? init->biospath : "BIOS"));
      return -2;
   }

   sh2_dynarec_init();

   YabauseResetNoLoad();

   if (yabsys.UseThreads)
   {
      int num = yabsys.NumThreads < 1 ? 1 : yabsys.NumThreads;
      VIDSoftSetVdp1ThreadEnable(num == 1 ? 0 : 1);
      VIDSoftSetThreads(1);
   }
   else
   {
      VIDSoftSetVdp1ThreadEnable(0);
      VIDSoftSetThreads(0);
   }

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void YabFlushBackups(void)
{
   if (BupRam)
   {
      if (T123Save(BupRam, 0x10000, 1, bupfilename) != 0)
         YabSetError(YAB_ERR_FILEWRITE, (void *)bupfilename);
   }

   CartFlush();
   StvEepFlush();
}

//////////////////////////////////////////////////////////////////////////////

void YabauseDeInit(void) {
   YabProfReport();
   SH2DeInit();

   if (BiosRom)
      T2MemoryDeInit(BiosRom);
   BiosRom = NULL;

   if (HighWram)
      T2MemoryDeInit(HighWram);
   HighWram = NULL;

   if (LowWram)
      T2MemoryDeInit(LowWram);
   LowWram = NULL;

   if (BupRam)
   {
      if (T123Save(BupRam, 0x10000, 1, bupfilename) != 0)
         YabSetError(YAB_ERR_FILEWRITE, (void *)bupfilename);

      T1MemoryDeInit(BupRam);
   }
   BupRam = NULL;
   StvEepFlush();

   CartDeInit();
   Cs2DeInit();
   ScuDeInit();
   ScspDeInit();
   /* before the VDP memory goes: the renderer's DeInit waits for its render
      threads, and the sprite layer thread can still be drawing the last frame
      from Vdp1Regs/Vdp2Ram (a segfault when closing content) */
   VideoDeInit();
   Vdp1DeInit();
   Vdp2DeInit();
   SmpcDeInit();
   YuiInputDeInit();
   CheatDeInit();
}

//////////////////////////////////////////////////////////////////////////////

void YabauseResetNoLoad(void) {
   SH2Reset(MSH2);
   YabauseStopSlave();
   memset(HighWram, 0, 0x100000);
   memset(LowWram, 0, 0x100000);

   // Reset CS0 area here
   // Reset CS1 area here
   Cs2Reset();
   ScuReset();
   ScspReset();
   Vdp1Reset();
   Vdp2Reset();
   SmpcReset();

   SH2PowerOn(MSH2);
}

//////////////////////////////////////////////////////////////////////////////

/* The SMPC's SYSRES: as YabauseResetNoLoad, the work RAMs kept */
static void YabauseSystemReset(void) {
   SH2Reset(MSH2);
   YabauseStopSlave();
   Cs2Reset();
   ScuReset();
   ScspReset();
   Vdp1Reset();
   Vdp2Reset();
   SmpcReset();
   SmpcSysresDone();
   if (stv_game)
      StvReset();
   SH2PowerOn(MSH2);
}

//////////////////////////////////////////////////////////////////////////////

void YabauseReset(void) {

   YabauseResetNoLoad();
}

//////////////////////////////////////////////////////////////////////////////

int YabauseExec(void) {

	YabauseEmulate();
	return 0;
}

//////////////////////////////////////////////////////////////////////////////

#ifdef YAB_PROFILE
int YabauseEmulateBody(void);
int YabauseEmulate(void) { int r; YAB_PROF_BEGIN(PROF_FRAME); r = YabauseEmulateBody(); YAB_PROF_END(PROF_FRAME); return r; }
#define YabauseEmulate YabauseEmulateBody
#endif
int YabauseEmulate(void) {
#ifdef YAB_PROFILE
#undef YabauseEmulate
#endif
   if (SmpcTakeSysres())
      YabauseSystemReset();

   DynarecMapDataArrays();
   // The 68000's cycles a line, and their hundredths
   if (yabsys.IsPal)
      YabauseDynarecOneFrameExecC(722,0);
   else
      YabauseDynarecOneFrameExecC(716,20);
   ScspFrameEnd();

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void YabauseStartSlave(void) {
   SH2PowerOn(SSH2);
   SSH2InputCaptureStart();

   yabsys.IsSSH2Running = 1;
}

//////////////////////////////////////////////////////////////////////////////

void YabauseStopSlave(void) {
   SH2Reset(SSH2);
   yabsys.IsSSH2Running = 0;
}

//////////////////////////////////////////////////////////////////////////////

void YabauseSetVideoFormat(int type) {
   yabsys.IsPal = type;
   yabsys.MaxLineCount = type ? 313 : 263;
   Vdp2Regs->TVSTAT = (Vdp2Regs->TVSTAT & ~0x1) | (type & 0x1);
   /* the lines a TVMD displays follow the standard */
   yabsys.VBlankLineCount = Vdp2DisplayLines(Vdp2Regs->TVMD) + 1;
   ScspChangeVideoFormat(type);
   YabauseChangeTiming(yabsys.CurSH2FreqType);
}

//////////////////////////////////////////////////////////////////////////////

#ifdef YAB_PROFILE
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "threads.h"
u64 yab_prof_ticks[PROF_COUNT];
u32 yab_prof_calls[PROF_COUNT];
u64 yab_prof_thread_ns[PROF_COUNT];
u64 yab_prof_cpu_ns[PROF_COUNT];
static u32 yab_prof_frames, yab_prof_skip = (u32)-1;
static u64 yab_prof_t0;
static double yab_prof_wall0;

/* CPU event counters for the sections in PROF_PMU_MASK (yabprof.h).
   YAB_PMU = ipc | mem | stall | tlb, or up to 4 raw ARMv7 event numbers
   ("0x08,0x03"); cycles are always counted. Each thread opens its own
   counter group (user space only, so perf_event_paranoid 2 allows it) the
   first time it enters such a section. */
volatile int yab_pmu_on;
static int yab_pmu_n;                       /* events after cycles */
static unsigned yab_pmu_ev[YAB_PMU_MAX - 1];
static char yab_pmu_desc[96];
static u64 yab_pmu_acc[PROF_COUNT][YAB_PMU_MAX];
static u32 yab_pmu_calls[PROF_COUNT];
#ifdef __linux__
#include <unistd.h>
#include <sys/syscall.h>
#include <sys/ioctl.h>
#include <linux/perf_event.h>
#ifndef __NR_perf_event_open
#define __NR_perf_event_open 364            /* 32-bit ARM EABI */
#endif
static __thread int yab_pmu_fd = -2;        /* -2: not opened yet, -1: failed */
static int YabPmuOpen1(unsigned type, unsigned long long config, int group)
{
   struct perf_event_attr a;
   memset(&a, 0, sizeof(a));
   a.size = sizeof(a);
   a.type = type;
   a.config = config;
   a.exclude_kernel = 1;
   a.exclude_hv = 1;
   a.read_format = PERF_FORMAT_GROUP;
   return (int)syscall(__NR_perf_event_open, &a, 0, -1, group, 0);
}
static int YabPmuOpen(void)
{
   int lead = YabPmuOpen1(PERF_TYPE_HARDWARE, PERF_COUNT_HW_CPU_CYCLES, -1), i;
   if (lead < 0)
   {
      fprintf(stderr, "pmu: perf_event_open failed in a thread; its sections go uncounted\n");
      return -1;
   }
   for (i = 0; i < yab_pmu_n; i++)
      if (YabPmuOpen1(PERF_TYPE_RAW, yab_pmu_ev[i], lead) < 0)
      {
         fprintf(stderr, "pmu: event 0x%x not available\n", yab_pmu_ev[i]);
         close(lead);
         return -1;
      }
   return lead;
}
int YabPmuRead(u64 *v)
{
   u64 buf[1 + YAB_PMU_MAX];
   int i;
   if (yab_pmu_fd == -2)
      yab_pmu_fd = YabPmuOpen();
   if (yab_pmu_fd < 0 || read(yab_pmu_fd, buf, sizeof(u64) * (2 + yab_pmu_n)) != (ssize_t)(sizeof(u64) * (2 + yab_pmu_n)))
      return 0;
   for (i = 0; i <= yab_pmu_n; i++)
      v[i] = buf[1 + i];
   return 1;
}
#else
int YabPmuRead(u64 *v) { (void)v; return 0; }
#endif
void YabPmuAdd(int id, const u64 *v0)
{
   u64 v[YAB_PMU_MAX];
   int i;
   if (!YabPmuRead(v))
      return;
   for (i = 0; i <= yab_pmu_n; i++)
      __atomic_add_fetch(&yab_pmu_acc[id][i], v[i] - v0[i], __ATOMIC_RELAXED);
   __atomic_add_fetch(&yab_pmu_calls[id], 1, __ATOMIC_RELAXED);
}
static void YabPmuSetup(void)
{
   static const struct { const char *name; unsigned ev[4]; const char *desc; } presets[] = {
      { "ipc",   { 0x08, 0x03, 0x17, 0x13 }, "inst L1D_refill L2D_refill mem_access" },
      { "mem",   { 0x04, 0x16, 0xC0, 0xC2 }, "L1D_access L2D_access ext_mem_req prefetch_linefill" },
      { "stall", { 0xC9, 0x01, 0x10, 0x12 }, "storebuf_full_stall L1I_refill br_mispred br_pred" },
      { "tlb",   { 0x05, 0x02, 0x06, 0x07 }, "DTLB_refill ITLB_refill loads stores" },
   };
   const char *e = getenv("YAB_PMU");
   int i;
   if (!e || !*e)
      return;
   for (i = 0; i < (int)(sizeof(presets) / sizeof(presets[0])); i++)
      if (!strcmp(e, presets[i].name))
      {
         memcpy(yab_pmu_ev, presets[i].ev, sizeof(yab_pmu_ev));
         yab_pmu_n = 4;
         snprintf(yab_pmu_desc, sizeof(yab_pmu_desc), "cycles %s", presets[i].desc);
         break;
      }
   if (!yab_pmu_n)
   {
      char *p = (char *)e;
      int len = snprintf(yab_pmu_desc, sizeof(yab_pmu_desc), "cycles");
      while (*p && yab_pmu_n < YAB_PMU_MAX - 1)
      {
         yab_pmu_ev[yab_pmu_n] = (unsigned)strtoul(p, &p, 0);
         len += snprintf(yab_pmu_desc + len, sizeof(yab_pmu_desc) - len, " 0x%02x", yab_pmu_ev[yab_pmu_n]);
         yab_pmu_n++;
         while (*p == ',' || *p == ' ')
            p++;
      }
   }
   yab_pmu_on = 1;
}

static double YabProfWall(void)
{
   struct timespec ts;
   clock_gettime(CLOCK_MONOTONIC, &ts);
   return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* YAB_PROF_TRACE=file:first:count -- timeline of frames [first, first+count):
   every traced section with its thread, written as Chrome trace JSON */
volatile int yab_prof_tracing;
typedef struct { u64 t0, t1; s16 id, thread; } YabProfTraceEv;
#define PROF_TRACE_MAX (1 << 18)
static YabProfTraceEv *yab_trace;
static u32 yab_trace_n;
static u32 yab_trace_first, yab_trace_count;
static char yab_trace_path[512];
static u64 yab_trace_t0;
static double yab_trace_wall0;

void YabProfTraceEvent(int id, u64 t0, u64 t1)
{
   u32 i = __atomic_fetch_add(&yab_trace_n, 1, __ATOMIC_RELAXED);
   if (i < PROF_TRACE_MAX)
   {
      yab_trace[i].t0 = t0;
      yab_trace[i].t1 = t1;
      yab_trace[i].id = id;
      yab_trace[i].thread = YabThreadSelfId();
   }
}

static const char *yab_prof_names[PROF_COUNT];

static void YabProfTraceWrite(void)
{
   static const char *threads[YAB_NUM_THREADS] = {
      [YAB_THREAD_SCSP] = "sound (68K)", [YAB_THREAD_VIDSOFT_VDP1] = "VDP1",
      [YAB_THREAD_VIDSOFT_VDP1B] = "VDP1 (2nd half)",
   };
   double us_per_tick = (YabProfWall() - yab_trace_wall0) * 1e6 / (double)(YabProfNow() - yab_trace_t0);
   u32 n = yab_trace_n < PROF_TRACE_MAX ? yab_trace_n : PROF_TRACE_MAX, i;
   FILE *f = fopen(yab_trace_path, "w");
   int t;
   if (!f)
      return;
   fprintf(f, "{\"displayTimeUnit\":\"ms\",\"traceEvents\":[\n");
   fprintf(f, "{\"name\":\"thread_name\",\"ph\":\"M\",\"pid\":1,\"tid\":0,\"args\":{\"name\":\"emulation\"}}");
   for (t = 0; t < YAB_NUM_THREADS; t++)
      if (threads[t])
         fprintf(f, ",\n{\"name\":\"thread_name\",\"ph\":\"M\",\"pid\":1,\"tid\":%d,\"args\":{\"name\":\"%s\"}}", t + 1, threads[t]);
   {
      /* pieces of the same section on the same thread less than 20 us apart
         (the sound worker runs thousands per frame) are merged into one */
      static double pend_ts[YAB_NUM_THREADS + 1][PROF_COUNT], pend_end[YAB_NUM_THREADS + 1][PROF_COUNT];
      int id;
      memset(pend_end, 0, sizeof(pend_end));
      for (i = 0; i < n; i++)
      {
         const YabProfTraceEv *e = &yab_trace[i];
         double ts = (double)(s64)(e->t0 - yab_trace_t0) * us_per_tick;
         double end = (double)(s64)(e->t1 - yab_trace_t0) * us_per_tick;
         t = e->thread + 1;
         id = e->id;
         if (ts < 0 || t < 0 || t > YAB_NUM_THREADS)
            continue;   /* section started before the window */
         if (pend_end[t][id] > 0 && ts - pend_end[t][id] < 20)
         {
            if (end > pend_end[t][id])
               pend_end[t][id] = end;
            continue;
         }
         if (pend_end[t][id] > 0)
            fprintf(f, ",\n{\"name\":\"%s\",\"ph\":\"X\",\"pid\":1,\"tid\":%d,\"ts\":%.1f,\"dur\":%.1f}",
                    yab_prof_names[id], t, pend_ts[t][id], pend_end[t][id] - pend_ts[t][id]);
         pend_ts[t][id] = ts;
         pend_end[t][id] = end > ts ? end : ts + 0.1;
      }
      for (t = 0; t <= YAB_NUM_THREADS; t++)
         for (id = 0; id < PROF_COUNT; id++)
            if (pend_end[t][id] > 0)
               fprintf(f, ",\n{\"name\":\"%s\",\"ph\":\"X\",\"pid\":1,\"tid\":%d,\"ts\":%.1f,\"dur\":%.1f}",
                       yab_prof_names[id], t, pend_ts[t][id], pend_end[t][id] - pend_ts[t][id]);
   }
   fprintf(f, "\n]}\n");
   fclose(f);
   fprintf(stderr, "trace: %u events%s -> %s\n", n, yab_trace_n > PROF_TRACE_MAX ? " (buffer full)" : "", yab_trace_path);
}

static void YabProfTraceFrame(u32 frame)
{
   static int checked;
   if (!checked)
   {
      const char *e = getenv("YAB_PROF_TRACE");
      checked = 1;
      if (e)
      {
         const char *c1 = strchr(e, ':'), *c2 = c1 ? strchr(c1 + 1, ':') : NULL;
         size_t len = c1 ? (size_t)(c1 - e) : strlen(e);
         if (len >= sizeof(yab_trace_path))
            len = sizeof(yab_trace_path) - 1;
         memcpy(yab_trace_path, e, len);
         yab_trace_path[len] = 0;
         yab_trace_first = c1 ? (u32)atoi(c1 + 1) : 300;
         yab_trace_count = c2 ? (u32)atoi(c2 + 1) : 10;
         yab_trace = calloc(PROF_TRACE_MAX, sizeof(*yab_trace));
      }
   }
   if (!yab_trace)
      return;
   if (frame == yab_trace_first)
   {
      yab_trace_n = 0;
      yab_trace_t0 = YabProfNow();
      yab_trace_wall0 = YabProfWall();
      yab_prof_tracing = 1;
   }
   else if (frame == yab_trace_first + yab_trace_count && yab_prof_tracing)
   {
      yab_prof_tracing = 0;
      YabProfTraceWrite();
   }
}

void YabProfFrame(void)
{
   YabProfTraceFrame(yab_prof_frames);
   if (yab_prof_skip == (u32)-1)
   {
      yab_prof_skip = getenv("YAB_PROF_SKIP") ? (u32)atoi(getenv("YAB_PROF_SKIP")) : 0;
      YabPmuSetup();
   }
   if (yab_prof_frames == yab_prof_skip)
   {
      // start (or restart after warm-up) the measurement window
      memset(yab_prof_ticks, 0, sizeof(yab_prof_ticks));
      memset(yab_prof_calls, 0, sizeof(yab_prof_calls));
      memset(yab_prof_thread_ns, 0, sizeof(yab_prof_thread_ns));
      memset(yab_prof_cpu_ns, 0, sizeof(yab_prof_cpu_ns));
      memset(yab_pmu_acc, 0, sizeof(yab_pmu_acc));
      memset(yab_pmu_calls, 0, sizeof(yab_pmu_calls));
      yab_prof_t0 = YabProfNow();
      yab_prof_wall0 = YabProfWall();
   }
   /* YAB_PROF_FRAMELOG=file: one line per frame with each section's time
      in that frame (ticks, or thread ns for the [thread CPU] sections) and
      calls, "ticks/ms" first */
   {
      static FILE *flog;
      static int flog_checked;
      static u64 prev_ticks[PROF_COUNT], prev_tns[PROF_COUNT];
      static u32 prev_calls[PROF_COUNT];
      static u64 prev_now;
      static double prev_wall;
      int i;
      if (!flog_checked)
      {
         const char *path = getenv("YAB_PROF_FRAMELOG");
         flog_checked = 1;
         if (path)
            flog = fopen(path, "w");
      }
      if (flog && yab_prof_frames > yab_prof_skip)
      {
         u64 now = YabProfNow();
         double wall = YabProfWall();
         if (prev_now)
         {
            fprintf(flog, "%u %.1f", yab_prof_frames, (double)(now - prev_now) / ((wall - prev_wall) * 1000.0));
            for (i = 0; i < PROF_COUNT; i++)
               fprintf(flog, " %llu/%u", (unsigned long long)(i >= PROF_T_VDP1 ? yab_prof_thread_ns[i] - prev_tns[i] : yab_prof_ticks[i] - prev_ticks[i]),
                       yab_prof_calls[i] - prev_calls[i]);
            fprintf(flog, "\n");
         }
         prev_now = now;
         prev_wall = wall;
         memcpy(prev_ticks, yab_prof_ticks, sizeof(prev_ticks));
         memcpy(prev_tns, yab_prof_thread_ns, sizeof(prev_tns));
         memcpy(prev_calls, yab_prof_calls, sizeof(prev_calls));
      }
   }
   yab_prof_frames++;
}

static const char *yab_prof_names[PROF_COUNT] = {
      "frame (YabauseEmulate)", "SCU", "68K", "SCSP", "SMPC", "CD block",
      "HBlank IN/OUT", "VBlank-OUT", "  VDP2 DrawScreens", "  Vdp1Draw", "VBlank-IN",
      "  wait for layer threads", "  Titan compositing", "wait for VDP1 thread", "video output", "VDP2 state/VRAM snapshot", "VDP1 RAM snapshot", "VDP1 erase", "VDP1 list pre-scan",
      "VDP1 timing: walk", "VDP1 timing: list end", "VDP1 timing: writes journaled",
      "SH2 block compile", "SH2 invalidations", "SH2 get_addr lookups",
      "[thread CPU] VDP1", "[thread CPU] VDP2 layers", "[thread CPU] sprite layer", "[thread CPU] compositing", "[layer CPU] NBG0", "[layer CPU] NBG1", "[layer CPU] NBG2", "[layer CPU] NBG3", "[layer CPU] RBG0",
      "[main CPU] sound queue drains", "[any CPU] queued sound work",
   };

void YabProfReport(void)
{
   const char **names = yab_prof_names;
   u32 frames = yab_prof_frames > yab_prof_skip ? yab_prof_frames - yab_prof_skip : 0;
   double wall = YabProfWall() - yab_prof_wall0;
   double ms_per_tick = wall * 1000.0 / (double)(YabProfNow() - yab_prof_t0);
   double frame_ms;
   int i;
   if (!frames)
      return;
   frame_ms = yab_prof_ticks[PROF_FRAME] * ms_per_tick / frames;
   fprintf(stderr, "\n=== yabause profile: %u frames, %.2f ms wall/frame (%.1f fps) ===\n", frames, wall * 1000.0 / frames, frames / wall);
   for (i = 0; i < PROF_COUNT; i++)
   {
      double ms = i >= PROF_T_VDP1 ? yab_prof_thread_ns[i] / 1e6 / frames : yab_prof_ticks[i] * ms_per_tick / frames;
      fprintf(stderr, "%-26s %7.3f ms/frame %5.1f%%  %8.1f calls/frame", names[i], ms,
              frame_ms > 0 ? 100.0 * ms / frame_ms : 0.0, (double)yab_prof_calls[i] / frames);
      if ((1u << i) & PROF_CPU_MASK)
         fprintf(stderr, "  cpu %6.3f off-cpu %6.3f", yab_prof_cpu_ns[i] / 1e6 / frames, ms - yab_prof_cpu_ns[i] / 1e6 / frames);
      fprintf(stderr, "\n");
   }
   if (yab_pmu_on)
   {
      /* one line per counted section: calls, then each event's total per call */
      fprintf(stderr, "pmu events: %s\n", yab_pmu_desc);
      for (i = 0; i < PROF_COUNT; i++)
         if (yab_pmu_calls[i])
         {
            int k;
            fprintf(stderr, "pmu %-26s calls %u per-call", names[i], yab_pmu_calls[i]);
            for (k = 0; k <= yab_pmu_n; k++)
               fprintf(stderr, " %.0f", (double)yab_pmu_acc[i][k] / yab_pmu_calls[i]);
            fprintf(stderr, "\n");
         }
   }
}
#endif
