/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*
 * Copyright 2004 Stephane Dallongeville
 * Copyright 2004-2007 Theo Berkau
 * Copyright 2006 Guillaume Duhamel
 * Copyright 2012 Chris Lord
 *
 * This file is part of Yabause.
 *
 * Yabause is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * Yabause is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Yabause; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301  USA
 */

/*! \file scsp.c
    \brief SCSP emulation functions.
*/

////////////////////////////////////////////////////////////////
// Custom Sound Processor

// note: model2 scsp is mapped to 0x100000~0x100ee4 of the space, but seems to
//       have additional hw ports ($40a~$410)
// note: it seems that the user interrupt is used by the sound driver to reset
//       the subsystem

//--------------------------------------------------------------
//
// Common Control Register (CCR)
//
//      $+00      $+01
// $400 ---- --12 3333 4444 1:MEM4MB memory size 2:DAC18B dac for digital output 3:VER version number 4:MVOL
// $402 ---- ---1 1222 2222 1:RBL ring buffer length 2:RBP lead address
// $404 ---1 2345 6666 6666 1:MOFULL out fifo full 2:MOEMP empty 3:MIOVF overflow 4:MIFULL in 5:MIEMP 6:MIBUF
// $406 ---- ---- 1111 1111 1:MOBUF midi output data buffer
// $408 1111 1222 2334 4444 1:MSLC monitor slot 2:CA call address 3:SGC Slot phase 4:EG Slot envelope
// $40a ---- ---- ---- ----
// $40c ---- ---- ---- ----
// $40e ---- ---- ---- ----
// $410 ---- ---- ---- ----
// $412 1111 1111 1111 111- 1:DMEAL transfer start address (sound)
// $414 1111 2222 2222 222- 1:DMEAH transfer start address hi 2:DRGA start register address (dsp)
// $416 -123 4444 4444 444- 1:DGATE transfer gate 0 clear 2:DDIR direction 3:DEXE start 4:DTLG data count
// $418 ---- -111 2222 2222 1:TACTL timer a prescalar control 2:TIMA timer a count data
// $41a ---- -111 2222 2222 1:TBCTL timer b prescalar control 2:TIMB timer b count data
// $41c ---- -111 2222 2222 2:TCCTL timer c prescalar control 2:TIMC timer c count data
// $41e ---- -111 1111 1111 1:SCIEB allow sound cpu interrupt
// $420 ---- -111 1111 1111 1:SCIPD request sound cpu interrupt
// $422 ---- -111 1111 1111 1:SCIRE reset sound cpu interrupt
// $424 ---- ---- 1111 1111 1:SCILV0 sound cpu interrupt level bit0
// $426 ---- ---- 1111 1111 1:SCILV1 sound cpu interrupt level bit1
// $428 ---- ---- 1111 1111 1:SCILV2 sound cpu interrupt level bit2
// $42a ---- -111 1111 1111 1:MCIEB allow main cpu interrupt
// $42c ---- -111 1111 1111 1:MCIPD request main cpu interrupt
// $42e ---- -111 1111 1111 1:MCIRE reset main cpu interrupt
//
//--------------------------------------------------------------
//
// Individual Slot Register (ISR)
//
//     $+00      $+01
// $00 ---1 2334 4556 7777 1:KYONEX 2:KYONB 3:SBCTL 4:SSCTL 5:LPCTL 6:PCM8B 7:SA start address
// $02 1111 1111 1111 1111 1:SA start address
// $04 1111 1111 1111 1111 1:LSA loop start address
// $06 1111 1111 1111 1111 1:LEA loop end address
// $08 1111 1222 2234 4444 1:D2R decay 2 rate 2:D1R decay 1 rate 3:EGHOLD eg hold mode 4:AR attack rate
// $0a -122 2233 3334 4444 1:LPSLNK loop start link 2:KRS key rate scaling 3:DL decay level 4:RR release rate
// $0c ---- --12 3333 3333 1:STWINH stack write inhibit 2:SDIR sound direct 3:TL total level
// $0e 1111 2222 2233 3333 1:MDL modulation level 2:MDXSL modulation input x 3:MDYSL modulation input y
// $10 -111 1-22 2222 2222 1:OCT octave 2:FNS frequency number switch
// $12 1222 2233 4445 5666 1:LFORE 2:LFOF 3:PLFOWS 4:PLFOS 5:ALFOWS 6:ALFOS
// $14 ---- ---- -111 1222 1:ISEL input select 2:OMXL input mix level
// $16 1112 2222 3334 4444 1:DISDL 2:DIPAN 3:EFSDL 4:EFPAN
//
//--------------------------------------------------------------

#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE /* SCHED_BATCH */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <math.h>
#ifdef __linux__
#include <sched.h>
#endif

#include "yabprof.h"
#include "cs2.h"
#include "debug.h"
#include "error.h"
#include "memory.h"
#include "m68kmusashi.h"
#include "scu.h"
#include "yabause.h"
#include "scsp.h"
#include "yui.h"   /* the sound output: YuiAudio* */
#include "threads.h"
#include "scspdsp.h"

# define WRITE_THROUGH(var)  /*nothing*/
# define FLUSH_SCSP()  /*nothing*/

/* DAC18B (register 0x400 bit 8): the output two bits up, as Mednafen's */
int scsp_dac18b = 0;
/* The sound model: per sample (scspnew.c, YabaSanshiro's brought to Mednafen's) */
#include "scspnew.h"

/* The sound queue (see "Sound queue" below). While it is on, queued work makes the samples
   behind the emulation, from SoundRam and new_scsp; the CPUs read and write a sound RAM and
   slot registers of their own. */
static int scsp_q;
static u8 *scsp_cpu_ram;         // sound RAM as the CPUs see it; SoundRam itself with the queue off
static u8 *scsp_cpu_ram_own;     // the CPUs' copy with the queue on
static u64 scsp_hazard;          // sound RAM the effect DSP may write, a bit for each 8 KB
static struct Scsp scsp_front;   // the slots as the CPUs see them: registers, and the state of scsp_track's
static u32 scsp_front_noise;     // the noise generator's steps, counted with scsp_front.frame
static u32 scsp_track;           // the slots whose state scsp_front steps with the lines, for the monitor
static u16 scsp_mon_count[32];   // each slot's monitor reads in the last SQ_TRACK_FRAMES frames or fewer
#define SQ_TRACK_FRAMES 64
#define SQ_TRACK_READS 256       // the reads in that time from which a slot is stepped
static int scsp_front_dac18b;    // DAC18B as written; scsp_dac18b is the one the samples take
/* The effect DSP's coefficients, addresses and program as the CPUs wrote them: only they write
   these, so they read them back without the samples' side */
static u16 scsp_front_coef[64], scsp_front_madrs[32];
static u64 scsp_front_mpro[128];
static int scsp_mon_valid = 1;   // scsp.ca, sgc and eg hold the monitor
static u32 scsp_mon_entry;       // the queue entry that sets the monitor, while they don't
static u32 scsp_line_entry;      // the last line queued
static int scsp_lines_queued;
enum { SQ_RAMB, SQ_RAMW, SQ_RAML,   /* a sound RAM write: address, value */
       SQ_RAMFILL,                  /* bytes of one value: lowest address, value | count << 8 */
       SQ_RAMRUN,                   /* bytes in a row: lowest address, count; the bytes follow in
                                       the next slots, 8 a slot, in address order */
       SQ_REGB, SQ_REGW,            /* a slot or DSP register write: address, value */
       SQ_MON,                      /* the monitor read from a slot's state: the slot */
       SQ_LINE,                     /* a line's samples */
       SQ_OUT };                    /* the frame's samples handed out: slot of sq_gen */
static u32 ScspQueuePush(u32 type, u32 a, u32 b);
/* A run of byte writes to adjacent addresses, rising or falling, is held back and queued as one
   entry: before anything else is queued or waited for, before each 68K chunk and at the end of
   each queued 68K entry. Its addresses are distinct, so it is the same as its bytes one by one. */
#define SQ_RUN_DATA 64          // the bytes a run of different values holds
static struct
{
  u32 n;                        // its bytes (0: none)
  u32 next;                     // the address that extends it (none while it has one byte)
  u32 dir;                      // 1 rising, -1 falling
  int same;                     // every byte has the first's value (buf holds only the first)
  u32 first;                    // the first byte's address
  u8 buf[SQ_RUN_DATA];          // the bytes as written
} sq_run = { 0, ~0u };
#ifdef __GNUC__
#define SQ_NOINLINE __attribute__((noinline))
#else
#define SQ_NOINLINE
#endif
static SQ_NOINLINE void ScspRunMiss(u32 addr, u8 val);
static void ScspRunFlush(void);
static void ScspQueueSync(void);
static void ScspQueueDrainTo(u32 idx);
static void ScspQueueMonitor(void);
static void scsp_hazard_grow(void);
static void scsp_front_mwt(u32 step, u32 flags);
static void scsp_wait_stat(int which);
static void scsp_queue_resync(void);
static void M68KThreadStop(void);
static void M68KPayOwed(void);
#define SCSP_SLOT_REGS (scsp_q ? &scsp_front : &new_scsp)

/* The sound RAM a CPU reads n bytes at addr from. What the effect DSP may write is read from the
   samples' RAM, once everything queued is done. */
static INLINE u8 *
scsp_ram_r (u32 addr, u32 n)
{
  if (UNLIKELY(scsp_hazard) &&
      (((scsp_hazard >> (addr >> 13)) | (scsp_hazard >> (((addr + n - 1) >> 13) & 63))) & 1))
    {
      scsp_wait_stat (2);
      ScspQueueSync();
      return SoundRam;
    }
  return scsp_cpu_ram;
}

/* A CPU's sound RAM write: its own RAM now, the samples' in order with the lines */
static INLINE void
scsp_ram_w8 (u32 addr, u8 val)
{
  T2WriteByte(scsp_cpu_ram, addr, val);
  if (scsp_q)
    {
      if (addr == sq_run.next)
        {
          if (sq_run.same && val == sq_run.buf[0])
            {
              sq_run.n++;
              sq_run.next += sq_run.dir;
              return;
            }
          if (sq_run.n < SQ_RUN_DATA)
            {
              if (sq_run.same)
                {
                  memset(sq_run.buf + 1, sq_run.buf[0], sq_run.n - 1);
                  sq_run.same = 0;
                }
              sq_run.buf[sq_run.n++] = val;
              sq_run.next += sq_run.dir;
              return;
            }
        }
      ScspRunMiss(addr, val);
    }
}

static INLINE void
scsp_ram_w16 (u32 addr, u16 val)
{
  T2WriteWord(scsp_cpu_ram, addr, val);
  if (scsp_q)
    ScspQueuePush(SQ_RAMW, addr, val);
}

static INLINE void
scsp_ram_w32 (u32 addr, u32 val)
{
  T2WriteLong(scsp_cpu_ram, addr, val);
  if (scsp_q)
    ScspQueuePush(SQ_RAML, addr, val);
}

////////////////////////////////////////////////////////////////

#define SCSP_MIDI_IN_EMP  0x01                                      // MIDI flags
#define SCSP_MIDI_IN_FUL  0x02
#define SCSP_MIDI_IN_OVF  0x04
#define SCSP_MIDI_OUT_EMP 0x08
#define SCSP_MIDI_OUT_FUL 0x10

////////////////////////////////////////////////////////////////

typedef struct scsp_t
{
  u32 mem4b;            // 4mbit memory
  u32 mvol;             // master volume

  u32 rbl;              // ring buffer lenght
  u32 rbp;              // ring buffer address (pointer)

  u32 mslc;             // monitor slot
  u32 ca;               // call address
  u32 sgc;              // phase
  u32 eg;               // envelope

  u32 dmea;             // dma memory address start
  u32 drga;             // dma register address start
  u32 dmfl;             // dma flags (direction / gate 0 ...)
  u32 dmlen;            // dma transfer len

  u8 midinbuf[4];       // midi in buffer
  u8 midoutbuf[4];      // midi out buffer
  u8 midincnt;          // midi in buffer size
  u8 midoutcnt;         // midi out buffer size
  u8 midflag;           // midi flag (empty, full, overflow ...)
  u8 midoutbits;        // bits of the byte being sent still to go
  u8 midoutdiv;         // the sender's clock, in 45ths of a bit

  s32 timacnt;          // timer A counter
  u32 timasd;           // timer A step diviser
  s32 timbcnt;          // timer B counter
  u32 timbsd;           // timer B step diviser
  s32 timccnt;          // timer C counter
  u32 timcsd;           // timer C step diviser

  u32 scieb;            // allow sound cpu interrupt
  u32 scipd;            // pending sound cpu interrupt

  u32 scilv0;           // IL0 M68000 interrupt pin state
  u32 scilv1;           // IL1 M68000 interrupt pin state
  u32 scilv2;           // IL2 M68000 interrupt pin state

  u32 mcieb;            // allow main cpu interrupt
  u32 mcipd;            // pending main cpu interrupt

  u8 *scsp_ram;         // scsp ram pointer
  void (*mintf)(void);  // main cpu interupt function pointer
  void (*sintf)(u32);   // sound cpu interrupt function pointer

} scsp_t;

////////////////////////////////////////////////////////////////

static u8 scsp_reg[0x1000];

static u8 *scsp_ccr;

static scsp_t   scsp;                         // SCSP structure

#define CDDA_NUM_BUFFERS	2*75

static union {
   u8 data[CDDA_NUM_BUFFERS*2352];
} cddabuf;
static unsigned int cdda_next_in=0;               // Next sector buffer offset to receive into
static u32 cdda_out_left;                       // Bytes of CDDA left to output

////////////////////////////////////////////////////////////////

//////////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////
// Misc

////////////////////////////////////////////////////////////////
// Interrupts

/* The 68K chunks the recompiler's frame loop owes: one per deciline since the
   68K last ran (the frame loop, YabauseDynarecOneFrameExecC, counts them in m68k_owed_decilines; their
   lengths follow from the 68K's cycles a line, m68k_line_cycles = cycles and
   hundredths, set at each frame's start, in the order they were owed, so they
   are the same as when they were worked out at each deciline, without a call
   from the recompiler's loop for each). They run, still one Musashi call each (a
   merged call is not the same: an interrupt's cycles are charged at the end of
   the call), before anything touches sound RAM, the SCSP or the 68K
   (M68KCatchUp), before the line's samples (ScspExec) and before the line's
   last chunk (M68KExec): the same as running the 68K after every deciline.
   They run one right after the other, so once
   one is an idle skip the rest are too (M68KMusashiIdleChain). */
#define M68K_IDLE_CHAIN(on) M68KMusashiIdleChain(on)
#define M68K_OWED_MAX 10
u32 m68k_owed_decilines;
/* YAB_SCSP_SAMPLE_STEP=1: the samples placed among the 68K's chunks ("A line's samples among
   the 68K's chunks", below) */
static int sstep_on = -1;
static u32 sstep_chunk;      /* chunks issued since the last ScspExec */
static u32 sstep_n;          /* the coming line's samples placed */
static u32 sstep_done;       /* of them, issued */
static u8 sstep_at[16];      /* the chunk after which each is issued */
u32 m68k_line_cycles[2] = { 716, 20 };
static u32 m68k_deciline_frac;             // 1/1000 cycles
static void M68KPayOwed (void);

/* the length of the next deciline's chunk; inc = the 68K's cycles a
   deciline in 1/1000 */
static INLINE s32
M68KDecilineCycles (u32 inc)
{
  u32 c;
  m68k_deciline_frac += inc;
  c = m68k_deciline_frac / 1000;
  m68k_deciline_frac -= c * 1000;
  return c;
}

/* Set while queued 68K and timer work runs (see "Sound queue"): an interrupt
   it raises for the main CPUs waits until the emulation thread next drains
   that queue */
static __thread int m68k_job_defer;
static __thread int m68k_job_raised;        // the entry that runs raised one
static volatile int m68k_pending_mint;
static volatile u32 m68kq_head, m68kq_tail; // next entry to queue / to run
static u32 m68kq_synced;                    // the head when the queue was last drained
static int m68k_mint_seen;                  // the sound side has interrupted the main CPUs since the reset
static void M68KQueueDrain (void);

/* The 68K and the timers brought up to the SH-2s' time. Called by everything
   on the emulation thread that touches sound RAM, the SCSP or the 68K. */
static INLINE void
M68KCatchUp (void)
{
  if (UNLIKELY(m68k_owed_decilines))
    M68KPayOwed();
  if (UNLIKELY(m68kq_head != m68kq_synced))
    M68KQueueDrain();
}

static INLINE void
scsp_trigger_main_interrupt (u32 id)
{
  SCSPLOG ("scsp main interrupt accepted %.4X\n", id);
  if (m68k_job_defer)
  {
    m68k_job_raised = 1;
    __atomic_store_n(&m68k_pending_mint, 1, __ATOMIC_RELEASE);
    return;
  }
  m68k_mint_seen = 1;
  scsp.mintf ();
}

/* The SCSP holds the sound CPU's interrupt lines at the highest level among
   the pending, enabled interrupts (SCIPD & SCIEB, levels from SCILV0-2; bits
   7-10 share bit 7's level), so this is re-checked whenever one of those
   changes. Raising only the new interrupt's level could replace a higher one
   still waiting, which was then never taken: Virtua Cop 2's sequencer timer
   was lost that way and the game had no sound effects. Kronos does the same. */
static void
scsp_check_sound_interrupt (void)
{
   u32 pend = scsp.scipd & scsp.scieb;
   u32 level = 0;
   int i;

   if (pend & ~0xFF) pend = (pend & 0xFF) | 0x80;

   for (i = 0; i < 8; i++)
      if (pend & (1 << i))
      {
         u32 l = ((scsp.scilv0 >> i) & 1) | (((scsp.scilv1 >> i) & 1) << 1)
               | (((scsp.scilv2 >> i) & 1) << 2);
         if (l > level) level = l;
      }

   scsp.sintf (level);
}

static void
scsp_main_interrupt (u32 id)
{
  scsp.mcipd |= id;
  WRITE_THROUGH (scsp.mcipd);

  if (scsp.mcieb & id)
    scsp_trigger_main_interrupt (id);
}

static void
scsp_sound_interrupt (u32 id)
{
  scsp.scipd |= id;
  WRITE_THROUGH (scsp.scipd);

  if (scsp.scieb & id)
    scsp_check_sound_interrupt ();
}

////////////////////////////////////////////////////////////////
// Direct Memory Access
u16 FASTCALL scsp_r_w (u32 a);
void FASTCALL scsp_w_w (u32 a, u16 d);

static void
scsp_dma (void)
{
  /* DTLG words between sound RAM (DMEA) and the registers (DRGA), as
     Mednafen's: DI (0x20) from the registers to RAM, else RAM to the
     registers, through their write handlers; GA (0x40) moves zeros. It only
     raised its interrupt: the Sega driver clears the DSP's program this way
     before a new driver is loaded, and the program kept running and wrote
     its ring buffer over the new driver (Fighters Megamix's sound never
     started with the DSP on) */
  u32 len = scsp.dmlen >> 1;
  u32 mem = scsp.dmea & 0xFFFFE;
  u32 reg = scsp.drga & 0xFFE;
  const int to_ram = scsp.dmfl & 0x20, gate = scsp.dmfl & 0x40;

  SCSPLOG ("scsp dma: ram %05x %s reg %03x, %u words%s\n", mem, to_ram ? "<-" : "->",
           reg, len, gate ? " (zeros)" : "");
  while (len--)
    {
      if (to_ram)
        {
          u16 v = gate ? 0 : scsp_r_w (reg);
          if (mem < 0x80000)
            scsp_ram_w16 (mem, v);
        }
      else
        scsp_w_w (reg, gate ? 0 : (mem < 0x80000 ? T2ReadWord (scsp_ram_r (mem, 2), mem) : 0));
      reg = (reg + 2) & 0xFFE;
      mem = (mem + 2) & 0xFFFFE;
    }

  scsp_ccr[0x16 ^ 3] &= 0xE0;

  scsp_sound_interrupt (0x10);
  scsp_main_interrupt (0x10);
}

////////////////////////////////////////////////////////////////
// SCSP Access

/* The monitor from the CPUs' copy of the slot, which steps with the lines */
static void
scsp_monitor_front (void)
{
  const struct Slot *m = &scsp_front.slots[scsp.mslc];
  scsp.ca = m->state.read_addr >> 5;
  scsp.sgc = m->state.envelope;
  scsp.eg = m->regs.eg_bypass ? 0 : m->state.attenuation >> 5;
  scsp_mon_valid = 1;
}

/* MSLC written: the chip shows the slot's state as it is. With the queue on that is the CPUs'
   copy of a slot it steps, or else a read queued for the samples' side. */
static void
scsp_mslc_write (u32 slot)
{
  scsp.mslc = slot;
  if (!scsp_q)
    scsp_update_monitor ();
  else if ((scsp_track >> slot) & 1)
    scsp_monitor_front ();
  else
    {
      scsp_mon_entry = ScspQueuePush (SQ_MON, 0, slot);
      scsp_mon_valid = 0;
    }
}

/* Before CA, SGC or EG is read */
static INLINE void
scsp_monitor_read (void)
{
  if (scsp_mon_count[scsp.mslc] < 0xFFFF)
    scsp_mon_count[scsp.mslc]++;
  if (UNLIKELY(!scsp_mon_valid))
    ScspQueueMonitor ();
}

static void
scsp_set_b (u32 a, u8 d)
{
  if ((a != 0x408) && (a != 0x41D))
    {
      SCSPLOG("scsp : reg %.2X = %.2X\n", a & 0x3F, d);
    }

  scsp_ccr[a ^ 3] = d;

  switch (a & 0x3F)
    {
    case 0x00: // MEM4MB/DAC18B
      scsp.mem4b = (d >> 1) & 0x1;
      scsp_front_dac18b = d & 0x1;
      if (!scsp_q)
        scsp_dac18b = scsp_front_dac18b;
      return;

    case 0x01: // VER/MVOL
      scsp.mvol = d & 0xF;
      return;

    case 0x02: // RBL(high bit)
      scsp.rbl = (scsp.rbl & 1) + ((d & 1) << 1);
      scsp_hazard_grow ();
      return;

    case 0x03: // RBL(low bit)/RBP
      scsp.rbl = (scsp.rbl & 2) + ((d >> 7) & 1);
      scsp.rbp = (d & 0x7F);
      scsp_hazard_grow ();
      return;

    case 0x07: // MOBUF
      scsp_midi_out_send(d);
      return;

    case 0x08: // MSLC
      scsp_mslc_write ((d >> 3) & 0x1F);
      return;

    case 0x12: // DMEAL(high byte)
      scsp.dmea = (scsp.dmea & 0x700FE) + (d << 8);
      return;

    case 0x13: // DMEAL(low byte)
      scsp.dmea = (scsp.dmea & 0x7FF00) + (d & 0xFE);
      return;

    case 0x14: // DMEAH(high byte)
      scsp.dmea = (scsp.dmea & 0xFFFE) + ((d & 0x70) << 12);
      scsp.drga = (scsp.drga & 0xFE) + ((d & 0xF) << 8);
      return;

    case 0x15: // DMEAH(low byte)
      scsp.drga = (scsp.drga & 0xF00) + (d & 0xFE);
      return;

    case 0x16: // DGATE/DDIR/DEXE/DTLG(upper 4 bits)
      scsp.dmlen = (scsp.dmlen & 0xFE) + ((d & 0xF) << 8);
      if ((scsp.dmfl = d & 0xF0) & 0x10) scsp_dma ();
      return;

    case 0x17: // DTLG(lower byte)
      scsp.dmlen = (scsp.dmlen & 0xF00) + (d & 0xFE);
      return;

    case 0x18: // TACTL
      scsp.timasd = d & 7;
      return;

    case 0x19: // TIMA
      scsp.timacnt = d << 8;
      return;

    case 0x1A: // TBCTL
      scsp.timbsd = d & 7;
      return;

    case 0x1B: // TIMB
      scsp.timbcnt = d << 8;
      return;

    case 0x1C: // TCCTL
      scsp.timcsd = d & 7;
      return;

    case 0x1D: // TIMC
      scsp.timccnt = d << 8;
      return;

    case 0x1E: // SCIEB(high byte)
      scsp.scieb = (scsp.scieb & 0xFF) + (d << 8);
      scsp_check_sound_interrupt ();
      return;

    case 0x1F: // SCIEB(low byte)
      scsp.scieb = (scsp.scieb & 0x700) + d;
      scsp_check_sound_interrupt ();
      return;

    case 0x21: // SCIPD(low byte)
      if (d & 0x20) scsp_sound_interrupt (0x20);
      return;

    case 0x22: // SCIRE(high byte)
      scsp.scipd &= ~(d << 8);
      scsp_check_sound_interrupt ();
      return;

    case 0x23: // SCIRE(low byte)
      scsp.scipd &= ~(u32)d;
      scsp_check_sound_interrupt ();
      return;

    case 0x25: // SCILV0
      scsp.scilv0 = d;
      scsp_check_sound_interrupt ();
      return;

    case 0x27: // SCILV1
      scsp.scilv1 = d;
      scsp_check_sound_interrupt ();
      return;

    case 0x29: // SCILV2
      scsp.scilv2 = d;
      scsp_check_sound_interrupt ();
      return;

    case 0x2A: // MCIEB(high byte)
      scsp.mcieb = (scsp.mcieb & 0xFF) + (d << 8);
      return;

    case 0x2B: // MCIEB(low byte)
      scsp.mcieb = (scsp.mcieb & 0x700) + d;
      return;

    case 0x2D: // MCIPD(low byte)
      if (d & 0x20)
        scsp_main_interrupt(0x20);
      return;

    case 0x2E: // MCIRE(high byte)
      scsp.mcipd &= ~(d << 8);
      return;

    case 0x2F: // MCIRE(low byte)
      scsp.mcipd &= ~(u32)d;
      return;
    }
}

static void
scsp_set_w (u32 a, u16 d)
{
  if ((a != 0x418) && (a != 0x41A) && (a != 0x422))
    {
      SCSPLOG("scsp : reg %.2X = %.4X\n", a & 0x3E, d);
    }

  *(u16 *)&scsp_ccr[a ^ 2] = d;

  switch (a & 0x3E)
    {
    case 0x00: // MEM4MB/DAC18B/VER/MVOL
      scsp.mem4b = (d >> 9) & 0x1;
      scsp_front_dac18b = (d >> 8) & 0x1;
      if (!scsp_q)
        scsp_dac18b = scsp_front_dac18b;
      scsp.mvol = d & 0xF;
      return;

    case 0x02: // RBL/RBP
      scsp.rbl = (d >> 7) & 3;

      scsp.rbp = (d & 0x7F);
      scsp_hazard_grow ();

      return;

    case 0x06: // MOBUF
      scsp_midi_out_send(d & 0xFF);
      return;

    case 0x08: // MSLC
      scsp_mslc_write ((d >> 11) & 0x1F);
      return;

    case 0x12: // DMEAL
      scsp.dmea = (scsp.dmea & 0x70000) + (d & 0xFFFE);
      return;

    case 0x14: // DMEAH/DRGA
      scsp.dmea = (scsp.dmea & 0xFFFE) + ((d & 0x7000) << 4);
      scsp.drga = d & 0xFFE;
      return;

    case 0x16: // DGATE/DDIR/DEXE/DTLG
      scsp.dmlen = d & 0xFFE;
      if ((scsp.dmfl = ((d >> 8) & 0xF0)) & 0x10) scsp_dma ();
      return;

    case 0x18: // TACTL/TIMA
      scsp.timasd = (d >> 8) & 7;
      scsp.timacnt = (d & 0xFF) << 8;
      return;

    case 0x1A: // TBCTL/TIMB
      scsp.timbsd = (d >> 8) & 7;
      scsp.timbcnt = (d & 0xFF) << 8;
      return;

    case 0x1C: // TCCTL/TIMC
      scsp.timcsd = (d >> 8) & 7;
      scsp.timccnt = (d & 0xFF) << 8;
      return;

    case 0x1E: // SCIEB
      scsp.scieb = d;
      scsp_check_sound_interrupt ();
      return;

    case 0x20: // SCIPD
      if (d & 0x20) scsp_sound_interrupt (0x20);
      return;

    case 0x22: // SCIRE
      scsp.scipd &= ~d;
      scsp_check_sound_interrupt ();
      return;

    case 0x24: // SCILV0
      scsp.scilv0 = d;
      scsp_check_sound_interrupt ();
      return;

    case 0x26: // SCILV1
      scsp.scilv1 = d;
      scsp_check_sound_interrupt ();
      return;

    case 0x28: // SCILV2
      scsp.scilv2 = d;
      scsp_check_sound_interrupt ();
      return;

    case 0x2A: // MCIEB
    {
      int i;
      scsp.mcieb = d;
      for (i = 0; i < 11; i++)
        {
          if (scsp.mcieb & (1 << i) && scsp.mcipd & (1 << i))
            scsp_trigger_main_interrupt ((1 << i));
        }
      return;
    }

    case 0x2C: // MCIPD
      if (d & 0x20) scsp_main_interrupt (0x20);
      return;

    case 0x2E: // MCIRE
      scsp.mcipd &= ~d;
      return;
    }
}

static u8
scsp_get_b (u32 a)
{
  a &= 0x3F;

  if ((a != 0x09) && (a != 0x21))
    {
      SCSPLOG("r_b scsp : reg %.2X\n", a);
    }

  switch (a)
    {
    case 0x01: // VER/MVOL
      scsp_ccr[a ^ 3] &= 0x0F;
      break;

    case 0x04: // Midi flags register
      return scsp.midflag;

    case 0x05: // MIBUF
      return scsp_midi_in_read();

    case 0x07: // MOBUF, write only
      return 0;

    case 0x08: // CA(highest 3 bits)
      scsp_monitor_read ();
      return (scsp.ca >> 8);

    case 0x09: // CA(lowest bit)/SGC/EG
      scsp_monitor_read ();
      return (scsp.ca & 0xE0) | (scsp.sgc << 5) | scsp.eg;

    case 0x1E: // SCIEB(high byte)
      return (scsp.scieb >> 8);

    case 0x1F: // SCIEB(low byte)
      return scsp.scieb;

    case 0x20: // SCIPD(high byte)
      return (scsp.scipd >> 8);

    case 0x21: // SCIPD(low byte)
      return scsp.scipd;

    case 0x2C: // MCIPD(high byte)
      return (scsp.mcipd >> 8);

    case 0x2D: // MCIPD(low byte)
      return scsp.mcipd;
    }

  return scsp_ccr[a ^ 3];
}

static u16
scsp_get_w (u32 a)
{
  a &= 0x3E;

  if ((a != 0x20) && (a != 0x08))
    {
      SCSPLOG("r_w scsp : reg %.2X\n", a * 2);
    }

  switch (a)
    {
    case 0x00: // MEM4MB/DAC18B/VER/MVOL
      *(u16 *)&scsp_ccr[a ^ 2] &= 0xFF0F;
      break;

    case 0x04: // Midi flags/MIBUF
    {
      u16 d = (scsp.midflag << 8); // this needs to be done to keep midfi status before midi in read
      d |= scsp_midi_in_read(); 
      return d;
    }

    case 0x06: // MOBUF, write only
      return 0;

    case 0x08: // CA/SGC/EG
      scsp_monitor_read ();
      return (scsp.ca & 0x780) | (scsp.sgc << 5) | scsp.eg;

    case 0x18: // TACTL
      return (scsp.timasd << 8);

    case 0x1A: // TBCTL
      return (scsp.timbsd << 8);

    case 0x1C: // TCCTL
      return (scsp.timcsd << 8);

    case 0x1E: // SCIEB
      return scsp.scieb;

    case 0x20: // SCIPD
      return scsp.scipd;

    case 0x2C: // MCIPD
      return scsp.mcipd;
    }

  return *(u16 *)&scsp_ccr[a ^ 2];
}

/* CD audio for the next len samples: how many there are and where they
   start in cddabuf; takes them off cdda_out_left (the CD block reads it to
   pace itself) */
static u32
scsp_take_cdda (u32 len, u32 *start)
{
   s32 temp = cdda_next_in - cdda_out_left;
   u32 n = 0;
   *start = (temp < 0) ? temp + sizeof(cddabuf.data) : temp;
   if (cdda_out_left > 0)
   {
      n = len > cdda_out_left / 4 ? cdda_out_left / 4 : len;
      cdda_out_left -= n * 4;
   }
   else if (Cs2Area->isaudio)
   {
      SCSPLOG("WARNING: CDDA buffer underrun\n");
   }
   return n;
}

void
scsp_update_monitor(void)
{
   /* the address the slot's last sample was read at (after the loop's turn, before the step
      to the next) */
   scsp.ca = new_scsp.slots[scsp.mslc].state.read_addr >> 5;
   scsp.sgc = new_scsp.slots[scsp.mslc].state.envelope;
   scsp.eg = new_scsp.slots[scsp.mslc].regs.eg_bypass ? 0 : new_scsp.slots[scsp.mslc].state.attenuation >> 5;
}

/* A sample's time for the MIDI output: 31,250 bits a second, 32 in 45 samples,
   ten bits a byte (Mednafen). A byte leaves the buffer as its first bit goes;
   the last one leaving raises the MIDI output interrupt. Nothing is at the
   other end: programs print their messages there and wait for room. */
static void
scsp_midi_out_run (void)
{
  scsp.midoutdiv += 32;
  if (scsp.midoutdiv < 45)
    return;
  scsp.midoutdiv -= 45;

  if (!scsp.midoutbits && scsp.midoutcnt)
    {
      scsp.midoutbits = 10;
      scsp.midoutcnt--;
      memmove (scsp.midoutbuf, scsp.midoutbuf + 1, 3);
      scsp.midflag &= ~SCSP_MIDI_OUT_FUL;
      if (!scsp.midoutcnt)
        {
          scsp.midflag |= SCSP_MIDI_OUT_EMP;
          scsp_sound_interrupt (0x200);
          scsp_main_interrupt (0x200);
        }
    }

  if (scsp.midoutbits)
    scsp.midoutbits--;
}

void
scsp_update_timer (u32 len)
{
   if (scsp.midoutcnt | scsp.midoutbits)
   {
      u32 k;
      for (k = 0; k < len; k++)
         scsp_midi_out_run ();
   }

   scsp.timacnt += len << (8 - scsp.timasd);

   if (scsp.timacnt >= 0xFF00)
   {
      if (!(scsp.scipd & 0x40))
         scsp_sound_interrupt(0x40);
      if (!(scsp.mcipd & 0x40))
         scsp_main_interrupt(0x40);
      scsp.timacnt -= 0xFF00;
   }

   scsp.timbcnt += len << (8 - scsp.timbsd);

   if (scsp.timbcnt >= 0xFF00)
   {
      if (!(scsp.scipd & 0x80))
         scsp_sound_interrupt(0x80);
      if (!(scsp.mcipd & 0x80))
         scsp_main_interrupt(0x80);
      scsp.timbcnt -= 0xFF00;
   }

   scsp.timccnt += len << (8 - scsp.timcsd);

   if (scsp.timccnt >= 0xFF00)
   {
      if (!(scsp.scipd & 0x100))
         scsp_sound_interrupt(0x100);
      if (!(scsp.mcipd & 0x100))
         scsp_main_interrupt(0x100);
      scsp.timccnt -= 0xFF00;
   }

   // 1F interrupt can't be accurate here...
   if (len)
   {
      if (!(scsp.scipd & 0x400))
         scsp_sound_interrupt(0x400);
      if (!(scsp.mcipd & 0x400))
         scsp_main_interrupt(0x400);
   }
}

////////////////////////////////////////////////////////////////
// MIDI

void
scsp_midi_out_send (u8 data)
{
  if (scsp.midoutcnt > 3) return;

  scsp.midflag &= ~SCSP_MIDI_OUT_EMP;
  /* the write takes the output interrupt's request back (Mednafen) */
  scsp.scipd &= ~0x200u;
  scsp.mcipd &= ~0x200u;
  scsp_check_sound_interrupt ();

  scsp.midoutbuf[scsp.midoutcnt++] = data;

  if (scsp.midoutcnt > 3) scsp.midflag |= SCSP_MIDI_OUT_FUL;
}

u8
scsp_midi_in_read (void)
{
  u8 data;

  scsp.midflag &= ~(SCSP_MIDI_IN_OVF | SCSP_MIDI_IN_FUL);

  if (scsp.midincnt > 0)
    {
      if (scsp.midincnt > 1)
        {
          scsp_sound_interrupt(0x8);
          scsp_main_interrupt(0x8);
        }
      else
        {
          scsp.midflag |= SCSP_MIDI_IN_EMP;
        }

      data = scsp.midinbuf[0];

      switch ((--scsp.midincnt) & 3)
        {
        case 1:
          scsp.midinbuf[0] = scsp.midinbuf[1];
          break;

        case 2:
          scsp.midinbuf[0] = scsp.midinbuf[1];
          scsp.midinbuf[1] = scsp.midinbuf[2];
          break;

        case 3:
          scsp.midinbuf[0] = scsp.midinbuf[1];
          scsp.midinbuf[1] = scsp.midinbuf[2];
          scsp.midinbuf[2] = scsp.midinbuf[3];
          break;
        }

      return data;
    }

  return 0xFF;
}

////////////////////////////////////////////////////////////////
// Access

void FASTCALL scsp_w_w (u32 a, u16 d);
u16 FASTCALL scsp_r_w (u32 a);

/* The DSP's data registers as the CPUs see them (Mednafen's map): TEMP
   (0xC00-0xDFF), MEMS (0xE00-0xE7F) and MIXS (0xE80-0xEBF) in two words a
   register, the low one holding the bottom byte (MIXS: nibble); EFREG
   (0xEC0-0xEDF); EXTS (0xEE0-0xEE3) read only */
static u32 *scsp_dsp_data_reg (u32 a, u32 *mask, u32 *shift)
{
  u32 *reg;
  int mixs = 0;

  if (a < 0xE00)
    reg = (u32 *)&scsp_dsp.temp[(a & 0x1FF) >> 2];
  else if (a < 0xE80)
    reg = (u32 *)&scsp_dsp.mems[(a & 0x7F) >> 2];
  else
    {
      reg = (u32 *)&scsp_dsp.mixs[(a & 0x3F) >> 2];
      mixs = 1;
    }
  if (a & 2)
    {
      *shift = mixs ? 4 : 8;
      *mask = 0xFFFF << *shift;
    }
  else
    {
      *shift = 0;
      *mask = mixs ? 0x0F : 0xFF;
    }
  return reg;
}

static void scsp_dsp_data_w (u32 a, u16 d)
{
  if (a < 0xEC0)
    {
      u32 mask, shift;
      u32 *reg = scsp_dsp_data_reg (a, &mask, &shift);
      *reg = (*reg & ~mask) | ((d << shift) & mask & 0xFFFFFF);
    }
  else if (a < 0xEE0)
    scsp_dsp.efreg[(a & 0x1F) >> 1] = d;
}

static u16 scsp_dsp_data_r (u32 a)
{
  if (a < 0xEC0)
    {
      u32 mask, shift;
      u32 *reg = scsp_dsp_data_reg (a, &mask, &shift);
      return (*reg & mask) >> shift;
    }
  if (a < 0xEE0)
    return scsp_dsp.efreg[(a & 0x1F) >> 1];
  return dsp_inf.get_exts ((a - 0xEE0) / 2);
}

/* The registers the samples' side holds: the slots' (0-0x3FF) and, from 0x600, the slots'
   output stack and the DSP's program, coefficients, addresses and data. The scsp_back functions
   are that side's: called at once with the queue off, by queued work with it on. */
static void
scsp_dsp_w_w (u32 a, u16 d)
{
  if (a < 0x700)
  {
     /* a word of the slots' output stack, kept by a slot that inhibits its own
        write to it (STWINH): a constant to modulate with */
     new_scsp.sound_stack[((a - 0x600) / 2) & 0x3f] = d;
     return;
  }
  else if (a >= 0x700 && a < 0x780)
  {
     u32 address = (a - 0x700) / 2;
     dsp_inf.set_coef(d >> 3, address);//lower 3 bits seem to be discarded
  }
  else if (a >= 0x780 && a < 0x7C0)
  {
     /* 32 ring buffer addresses, one for each value of MASA */
     u32 address = (a - 0x780) / 2;
     dsp_inf.set_madrs(d, address);
  }
  else if (a >= 0x800 && a < 0xC00)
  {
     u32 address = (a - 0x800) / 8;
     u64 current_val = dsp_inf.get_mpro(address);

     switch (a & 0xf)
     {
     case 0:
     case 8:
        current_val = (current_val & 0x0000ffffffffffff) | (u64)d << (u64)48;
        break;
     case 2:
     case 0xa:
        current_val = (current_val & 0xffff0000ffffffff) | (u64)d << (u64)32;
        break;
     case 4:
     case 0xc:
        current_val = (current_val  & 0xffffffff0000ffff) | (u64)d << (u64)16;
        break;
     case 6:
     case 0xe:
        current_val = (current_val & 0xffffffffffff0000) | d;
        break;
     default:
        break;
     }

     dsp_inf.set_mpro(current_val, address);
  }
  else if (a >= 0xC00 && a < 0xee4)
    {
      scsp_dsp_data_w (a, d);
      return;
    }

  SCSPLOG ("WARNING: scsp w_w to %08x w/ %04x\n", a, d);
}

static u16
scsp_dsp_r_w (u32 a)
{
  if (a < 0x700)
    {
      u32 addr = a - 0x600;
      return new_scsp.sound_stack[(addr / 2) & 0x3f];
    }
  else if (a >= 0x700 && a < 0x780)
  {
     u32 address = (a - 0x700) / 2;
     return dsp_inf.get_coef(address) << 3;
  }
  else if (a >= 0x780 && a < 0x7C0)
  {
     u32 address = (a - 0x780) / 2;
     return dsp_inf.get_madrs(address);
  }
  else if (a >= 0x800 && a < 0xC00)
  {
     u32 address = (a - 0x800) / 8;
     u64 value = dsp_inf.get_mpro(address);
     switch (a & 0xf)
     {
     case 0:
     case 8:
        return (value >> (u64)48) & 0xffff;
        break;
     case 2:
     case 0xa:
        return (value >> (u64)32) & 0xffff;
        break;
     case 4:
     case 0xc:
        return (value >> (u64)16) & 0xffff;
        break;
     case 6:
     case 0xe:
        return value & 0xffff;
        break;
     default:
        break;
     }
  }
  else if (a >= 0xC00 && a < 0xEE4)
     return scsp_dsp_data_r (a);

  SCSPLOG ("WARNING: scsp r_w to %08x\n", a);

  return 0;
}

static void
scsp_back_w_w (u32 a, u16 d)
{
  if (a < 0x400)
    scsp_slot_write_word(&new_scsp, a, d);
  else
    scsp_dsp_w_w (a, d);
}

static void
scsp_back_w_b (u32 a, u8 d)
{
  if (a < 0x400)
    scsp_slot_write_byte(&new_scsp, a, d);
  else
    {
      // the DSP's registers: merged into the word (they live in the DSP's
      // state, which only the word path updates)
      u16 w = scsp_dsp_r_w (a & ~1);
      w = (a & 1) ? ((w & 0xFF00) | d) : ((w & 0x00FF) | (d << 8));
      scsp_dsp_w_w (a & ~1, w);
    }
}

/* A CPU's write of a slot register. With the queue on, the CPUs' copy takes it now and the
   samples' side in order with the lines. Both key their slots on and off by it (KEYONEX). */
static void
scsp_slot_w_b (u32 a, u8 d)
{
  if (scsp_q)
    {
      scsp_slot_write_byte(&scsp_front, a, d);
      ScspQueuePush (SQ_REGB, a, d);
    }
  else
    scsp_slot_write_byte(&new_scsp, a, d);
}

static void
scsp_slot_w_w (u32 a, u16 d)
{
  if (scsp_q)
    {
      scsp_slot_write_word(&scsp_front, a, d);
      ScspQueuePush (SQ_REGW, a, d);
    }
  else
    scsp_slot_write_word(&new_scsp, a, d);
}

/* The CPUs' copy of a coefficient, address or program word (0x700-0xBFF) */
static void
scsp_front_dsp_w_w (u32 a, u16 d)
{
  if (a < 0x780)
    scsp_front_coef[(a - 0x700) / 2] = d >> 3;
  else if (a < 0x7C0)
    scsp_front_madrs[(a - 0x780) / 2] = d;
  else if (a >= 0x800)
    {
      const u32 sh = 48 - (a & 6) * 8;
      u64 *m = &scsp_front_mpro[(a - 0x800) / 8];
      *m = (*m & ~((u64)0xFFFF << sh)) | ((u64)d << sh);
    }
}

static u16
scsp_front_dsp_r_w (u32 a)
{
  if (a < 0x780)
    return scsp_front_coef[(a - 0x700) / 2] << 3;
  if (a < 0x7C0)
    return scsp_front_madrs[(a - 0x780) / 2];
  if (a >= 0x800)
    return (scsp_front_mpro[(a - 0x800) / 8] >> (48 - (a & 6) * 8)) & 0xFFFF;
  return 0;
}

/* A word of the output stack written by a CPU waits in the queue */
static int scsp_stack_write_queued;

/* A CPU's write of the output stack or a DSP register (0x600-0xEE3). With the queue on it is
   queued, and the CPUs' copy of the coefficients, addresses and program takes it; a step's MWT and TABLE bits (bits 14
   and 15 of its third word) are kept for the RAM the DSP may write. */
static void
scsp_dsp_cpu_w_w (u32 a, u16 d)
{
  if (!scsp_q)
    {
      scsp_dsp_w_w (a, d);
      return;
    }
  if (a < 0x700)
    scsp_stack_write_queued = 1;
  else if (a < 0xC00)
    scsp_front_dsp_w_w (a, d);
  if (a >= 0x800 && a < 0xC00 && (a & 6) == 4)
    scsp_front_mwt ((a - 0x800) >> 3, ((d >> 14) & 1) | (((d >> 14) & (d >> 15) & 1) << 1));
  ScspQueuePush (SQ_REGW, a, d);
}

static void
scsp_dsp_cpu_w_b (u32 a, u8 d)
{
  if (!scsp_q)
    {
      scsp_back_w_b (a, d);
      return;
    }
  if (a < 0x700)
    scsp_stack_write_queued = 1;
  else if (a < 0xC00)
    {
      u16 w = scsp_front_dsp_r_w (a & ~1);
      w = (a & 1) ? ((w & 0xFF00) | d) : ((w & 0x00FF) | (d << 8));
      scsp_front_dsp_w_w (a & ~1, w);
    }
  if (a >= 0x800 && a < 0xC00 && (a & 7) == 4)
    scsp_front_mwt ((a - 0x800) >> 3, ((d >> 6) & 1) | (((d >> 6) & (d >> 7) & 1) << 1));
  ScspQueuePush (SQ_REGB, a, d);
}

/* A CPU's read from 0x600 on. With the queue on, the coefficients, addresses and program are
   the CPUs' copy; the slots' output stack is read once the last line queued is done, the DSP's
   data registers once everything queued is. */
static u16
scsp_dsp_cpu_r_w (u32 a)
{
  if (scsp_q)
    {
      if (a >= 0x700 && a < 0xC00)
        return scsp_front_dsp_r_w (a);
      if (a >= 0x700)
        {
          scsp_wait_stat (0);
          ScspQueueSync ();
        }
      else if (scsp_stack_write_queued)
        {
          scsp_wait_stat (1);
          ScspQueueSync ();
          scsp_stack_write_queued = 0;
        }
      else if (scsp_lines_queued)
        {
          scsp_wait_stat (1);
          ScspQueueDrainTo (scsp_line_entry);
        }
    }
  return scsp_dsp_r_w (a);
}

void FASTCALL
scsp_w_b (u32 a, u8 d)
{
  a &= 0xFFF;

  if (a < 0x400)
    {
      scsp_slot_w_b (a, d);
      return;
    }
  else if (a < 0x600)
    {
      if (a < 0x440)
        {
          scsp_set_b (a, d);
          return;
        }
    }
  else if (a < 0xee4)
    {
      scsp_dsp_cpu_w_b (a, d);
      return;
    }

  SCSPLOG("WARNING: scsp w_b to %08x w/ %02x\n", a, d);
}

////////////////////////////////////////////////////////////////

void FASTCALL
scsp_w_w (u32 a, u16 d)
{
  if (a & 1)
    {
      SCSPLOG ("ERROR: scsp w_w misaligned : %.8X\n", a);
    }

  a &= 0xFFE;

  if (a < 0x400)
    {
      scsp_slot_w_w (a, d);
      return;
    }
  else if (a < 0x600)
    {
      if (a < 0x440)
        {
          scsp_set_w (a, d);
          return;
        }
    }
  else if (a < 0xee4)
    {
      scsp_dsp_cpu_w_w (a, d);
      return;
    }

  SCSPLOG ("WARNING: scsp w_w to %08x w/ %04x\n", a, d);
}

////////////////////////////////////////////////////////////////

void FASTCALL
scsp_w_d (u32 a, u32 d)
{
  if (a & 3)
    {
      SCSPLOG ("ERROR: scsp w_d misaligned : %.8X\n", a);
    }

  a &= 0xFFC;

  if (a < 0x400)
    {
      scsp_slot_w_w (a + 0, d >> 16);
      scsp_slot_w_w (a + 2, d & 0xffff);
      return;
    }
  else if (a < 0x600)
    {
      if (a < 0x440)
        {
          scsp_set_w (a + 0, d >> 16);
          scsp_set_w (a + 2, d & 0xFFFF);
          return;
        }
    }
  else if (a < 0x700)
    {

    }
  else if (a < 0xee4)
    {
      // the DSP's registers: two word writes
      scsp_w_w (a + 0, d >> 16);
      scsp_w_w (a + 2, d & 0xFFFF);
      return;
    }

  SCSPLOG ("WARNING: scsp w_d to %08x w/ %08x\n", a, d);
}

////////////////////////////////////////////////////////////////

u8 FASTCALL
scsp_r_b (u32 a)
{
  a &= 0xFFF;

  if (a < 0x400)
    {
      return scsp_slot_read_byte(SCSP_SLOT_REGS, a);
    }
  else if (a < 0x600)
    {
      if (a < 0x440) return scsp_get_b(a);
    }
  else if (a < 0x700)
    {

    }
  else if (a < 0xee4)
    {
      // the DSP's registers: from the word
      u16 w = scsp_r_w (a & ~1);
      return (a & 1) ? (w & 0xFF) : (w >> 8);
    }

  SCSPLOG("WARNING: scsp r_b to %08x\n", a);

  return 0;
}

////////////////////////////////////////////////////////////////

u16 FASTCALL
scsp_r_w (u32 a)
{
  if (a & 1)
    {
      SCSPLOG ("ERROR: scsp r_w misaligned : %.8X\n", a);
    }

  a &= 0xFFE;

  if (a < 0x400)
    {
      return scsp_slot_read_word(SCSP_SLOT_REGS, a);
    }
  else if (a < 0x600)
    {
      if (a < 0x440) return scsp_get_w (a);
    }
  else if (a < 0xEE4)
    return scsp_dsp_cpu_r_w (a);

  SCSPLOG ("WARNING: scsp r_w to %08x\n", a);

  return 0;
}

////////////////////////////////////////////////////////////////

u32 FASTCALL
scsp_r_d (u32 a)
{
  if (a & 3)
    {
      SCSPLOG ("ERROR: scsp r_d misaligned : %.8X\n", a);
    }

  a &= 0xFFC;

  if (a < 0x400)
    {
      return (scsp_slot_read_word(SCSP_SLOT_REGS, a + 0) << 16) | scsp_slot_read_word(SCSP_SLOT_REGS, a + 2);
    }
  else if (a < 0x600)
    {
      if (a < 0x440) return (scsp_get_w (a + 0) << 16) | scsp_get_w (a + 2);
    }
  else if (a < 0x700)
    {

    }
  else if (a < 0xee4)
    {
      // the DSP's registers: two words
      return ((u32)scsp_r_w (a) << 16) | scsp_r_w (a + 2);
    }

  SCSPLOG("WARNING: scsp r_d to %08x\n", a);

  return 0;
}

////////////////////////////////////////////////////////////////
// Interface

void
scsp_reset (void)
{
  memset(scsp_reg, 0, 0x1000);

  scsp.mem4b     = 0;
  scsp_dac18b    = 0;
  scsp_front_dac18b = 0;
  scsp.mvol      = 0;
  scsp.rbl       = 0;
  scsp.rbp       = 0;
  scsp.mslc      = 0;
  scsp.ca        = 0;

  scsp.dmea      = 0;
  scsp.drga      = 0;
  scsp.dmfl      = 0;
  scsp.dmlen     = 0;

  scsp.midincnt  = 0;
  scsp.midoutcnt = 0;
  scsp.midflag   = SCSP_MIDI_IN_EMP | SCSP_MIDI_OUT_EMP;
  scsp.midoutbits = 0;
  scsp.midoutdiv = 0;

  scsp.timacnt   = 0xFF00;
  scsp.timbcnt   = 0xFF00;
  scsp.timccnt   = 0xFF00;
  scsp.timasd    = 0;
  scsp.timbsd    = 0;
  scsp.timcsd    = 0;

  scsp.mcieb     = 0;
  scsp.mcipd     = 0;
  scsp.scieb     = 0;
  scsp.scipd     = 0;
  scsp.scilv0    = 0;
  scsp.scilv1    = 0;
  scsp.scilv2    = 0;

  /* the DSP is reset with the chip (its program, coefficients and state): a
     clock change (SMPC CKCHG352/320) resets the SCSP, and a
     program kept from before went on writing its ring buffer (with RBP back
     at 0) over the driver a game loads next (Fighters Megamix, with the DSP
     running in the per-sample model) */
  scsp_dsp_int_init();
  new_scsp_reset(&new_scsp);
}

void
scsp_init (u8 *scsp_ram, void (*sint_hand)(u32), void (*mint_hand)(void))
{
  scsp_ccr = &scsp_reg[0x0400];

  scsp.scsp_ram = scsp_ram;
  scsp.sintf = sint_hand;
  scsp.mintf = mint_hand;

  scsp_reset();
}

//////////////////////////////////////////////////////////////////////////////
// Yabause specific
//////////////////////////////////////////////////////////////////////////////

u8 *SoundRam = NULL;

// One line for the freeze watchdog's log (T6): the sound CPU's interrupt
// state and where the 68K is (a snapshot read from another thread)
int ScspStallInfo(char *buf, int size)
{
   return snprintf(buf, size, "SCSP: SCIEB %03X SCIPD %03X SCILV %02X %02X %02X MCIEB %03X MCIPD %03X; 68K PC %06X SR %04X",
                   (unsigned)scsp.scieb, (unsigned)scsp.scipd, (unsigned)scsp.scilv0, (unsigned)scsp.scilv1,
                   (unsigned)scsp.scilv2, (unsigned)scsp.mcieb, (unsigned)scsp.mcipd,
                   (unsigned)M68KMusashiGetPC(), (unsigned)M68KMusashiGetSR());
}
ScspInternal *ScspInternalVars;

struct sounddata
{
  u32 *data32;
} scspchannel[2];

static u32 scspsoundlen;        // Samples to output per frame
static u32 scsplines;           // Lines per frame
static u32 scspsoundbufs;       // Number of "scspsoundlen"-sample buffers
static u32 scspsoundbufsize;    // scspsoundlen * scspsoundbufs
static u32 scspsoundgenpos;     // Offset of next byte to generate
static u32 scspsoundoutleft;    // Samples not yet sent to host driver

static int
scsp_alloc_bufs (void)
{
  if (scspchannel[0].data32)
    free(scspchannel[0].data32);
  scspchannel[0].data32 = NULL;
  if (scspchannel[1].data32)
    free(scspchannel[1].data32);
  scspchannel[1].data32 = NULL;

  scspchannel[0].data32 = (u32 *)calloc(scspsoundbufsize, sizeof(u32));
  if (scspchannel[0].data32 == NULL)
    return -1;
  scspchannel[1].data32 = (u32 *)calloc(scspsoundbufsize, sizeof(u32));
  if (scspchannel[1].data32 == NULL)
    return -1;

  return 0;
}

static u8 IsM68KRunning;
static s32 savedcycles;  // Cycles left over from the last M68KExec() call
extern u32 saved_m68k_cycles;  // yabause.c: a field of the save state

//////////////////////////////////////////////////////////////////////////////

/* The 68K's bus, as Mednafen's: sound RAM at 0-0x7FFFF, nothing at 0x80000-
   0xFFFFF (reads 0, writes dropped), the SCSP's registers from 0x100000.
   The range was a mirror of sound RAM: Virtua Fighter 2 reloads its driver
   with the 68K still running, which then runs off the end of the cleared RAM;
   through the mirror it came back into the new driver with garbage registers
   and wrote over it, and the game waited forever for the driver's answer.
   Through zeros it reaches the registers and halts (m68kmusashi.c) until the
   game restarts it. */
u32 FASTCALL
c68k_byte_read (const u32 adr)
{
  if (adr < 0x80000)
    return T2ReadByte(scsp_ram_r (adr, 1), adr);
  else if (adr < 0x100000)
    return 0;
  else
    return scsp_r_b(adr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
c68k_byte_write (const u32 adr, u32 data)
{
  if (adr < 0x80000)
    scsp_ram_w8 (adr, data);
  else if (adr >= 0x100000)
    scsp_w_b(adr, data);
}

//////////////////////////////////////////////////////////////////////////////

/* exported to m68kd.c */
u32 FASTCALL
c68k_word_read (const u32 adr)
{
  if (adr < 0x80000)
    return T2ReadWord(scsp_ram_r (adr, 2), adr);
  else if (adr < 0x100000)
    return 0;
  else
    return scsp_r_w(adr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
c68k_word_write (const u32 adr, u32 data)
{
  if (adr < 0x80000)
    scsp_ram_w16 (adr, data);
  else if (adr >= 0x100000)
    scsp_w_w (adr, data);
}

//////////////////////////////////////////////////////////////////////////////

static void
c68k_interrupt_handler (u32 level)
{
  // send interrupt to 68k
  M68KMusashiSetIRQ((s32)level);
}

//////////////////////////////////////////////////////////////////////////////

static void
scu_interrupt_handler (void)
{
  // send interrupt to scu
  ScuSendSoundRequest ();
}

//////////////////////////////////////////////////////////////////////////////

u8 FASTCALL
ScspReadByte (u32 addr)
{
   return scsp_r_b(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
ScspWriteByte (u32 addr, u8 val)
{
   scsp_w_b(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL
ScspReadWord (u32 addr)
{
   return scsp_r_w(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
ScspWriteWord (u32 addr, u16 val)
{
   scsp_w_w(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL
ScspReadLong (u32 addr)
{
   return scsp_r_d(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
ScspWriteLong (u32 addr, u32 val)
{
   scsp_w_d(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u8 FASTCALL
SoundRamReadByte (u32 addr)
{
  addr &= 0xFFFFF;

  // If mem4b is set, mirror ram every 256k
  if (scsp.mem4b == 0)
    addr &= 0x3FFFF;
  else if (addr > 0x7FFFF)
    return 0xFF;

  return T2ReadByte (scsp_ram_r (addr, 1), addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
SoundRamWriteByte (u32 addr, u8 val)
{
  addr &= 0xFFFFF;

  // If mem4b is set, mirror ram every 256k
  if (scsp.mem4b == 0)
    addr &= 0x3FFFF;
  else if (addr > 0x7FFFF)
    return;

  scsp_ram_w8 (addr, val);
  M68KMusashiWriteNotify(addr, 1);
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL
SoundRamReadWord (u32 addr)
{
  addr &= 0xFFFFF;

  if (scsp.mem4b == 0)
    addr &= 0x3FFFF;
  else if (addr > 0x7FFFF)
    return 0xFFFF;

  return T2ReadWord (scsp_ram_r (addr, 2), addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
SoundRamWriteWord (u32 addr, u16 val)
{
  addr &= 0xFFFFF;

  // If mem4b is set, mirror ram every 256k
  if (scsp.mem4b == 0)
    addr &= 0x3FFFF;
  else if (addr > 0x7FFFF)
    return;

  scsp_ram_w16 (addr, val);
  M68KMusashiWriteNotify(addr, 2);
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL
SoundRamReadLong (u32 addr)
{
  addr &= 0xFFFFF;

  // If mem4b is set, mirror ram every 256k
  if (scsp.mem4b == 0)
    addr &= 0x3FFFF;
  else if (addr > 0x7FFFF)
    return 0xFFFFFFFF;

  return T2ReadLong (scsp_ram_r (addr, 4), addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
SoundRamWriteLong (u32 addr, u32 val)
{
  addr &= 0xFFFFF;

  // If mem4b is set, mirror ram every 256k
  if (scsp.mem4b == 0)
    addr &= 0x3FFFF;
  else if (addr > 0x7FFFF)
    return;

  scsp_ram_w32 (addr, val);
  M68KMusashiWriteNotify(addr, 4);
}

//////////////////////////////////////////////////////////////////////////////

/* An SH-2 read of the sound chip's area (sound RAM and registers) waits on
   the slow B-bus: 24 cycles per 16-bit access, as Beetle (Kronos charges 50).
   Without it the SH-2 polled sound RAM about 3 times too fast, and a game's
   bounded wait for its sound driver ran out: Daytona USA polls for a
   handshake at most 100000 times and gave up before the 68K answered, so no
   sound effects played. The DMA controller's transfers are not charged to the
   CPU. The recompiler keeps its cycle counter in a host register, so there the
   wait goes to the CPU's time account and the next CPU switch charges it
   (DynarecFRTExec). */
#define SCSP_SH2_READ_WAIT 24
#ifdef SH2_DYNAREC
#include "sh2_dynarec/sh2_dynarec.h"
#endif

static INLINE void
Sh2ScspBusWait (SH2_struct *sh, u32 cycles)
{
  if (sh2_dmac_active)
    return;
#ifdef SH2_DYNAREC
  yab_time[sh != MSH2].owed += cycles;
#else
  /* The checks build the SCSP without an SH-2 */
  (void)sh; (void)cycles;
#endif
}

//////////////////////////////////////////////////////////////////////////////

u8 FASTCALL
Sh2ScspReadByte(SH2_struct *sh, u32 addr)
{
   M68KCatchUp();
   Sh2ScspBusWait(sh, SCSP_SH2_READ_WAIT);
   return ScspReadByte(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
Sh2ScspWriteByte(SH2_struct *sh, u32 addr, u8 val)
{
   M68KCatchUp();
   ScspWriteByte(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL
Sh2ScspReadWord(SH2_struct *sh, u32 addr)
{
   M68KCatchUp();
   Sh2ScspBusWait(sh, SCSP_SH2_READ_WAIT);
   return ScspReadWord(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
Sh2ScspWriteWord(SH2_struct *sh, u32 addr, u16 val)
{
   M68KCatchUp();
   ScspWriteWord(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL
Sh2ScspReadLong(SH2_struct *sh, u32 addr)
{
   M68KCatchUp();
   Sh2ScspBusWait(sh, 2 * SCSP_SH2_READ_WAIT);
   return ScspReadLong(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
Sh2ScspWriteLong(SH2_struct *sh, u32 addr, u32 val)
{
   M68KCatchUp();
   ScspWriteLong(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u8 FASTCALL
Sh2SoundRamReadByte(SH2_struct *sh, u32 addr)
{
   M68KCatchUp();
   Sh2ScspBusWait(sh, SCSP_SH2_READ_WAIT);
   return SoundRamReadByte(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
Sh2SoundRamWriteByte(SH2_struct *sh, u32 addr, u8 val)
{
   M68KCatchUp();
   SoundRamWriteByte(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL
Sh2SoundRamReadWord(SH2_struct *sh, u32 addr)
{
   M68KCatchUp();
   Sh2ScspBusWait(sh, SCSP_SH2_READ_WAIT);
   return SoundRamReadWord(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
Sh2SoundRamWriteWord(SH2_struct *sh, u32 addr, u16 val)
{
   M68KCatchUp();
   SoundRamWriteWord(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL
Sh2SoundRamReadLong(SH2_struct *sh, u32 addr)
{
   M68KCatchUp();
   Sh2ScspBusWait(sh, 2 * SCSP_SH2_READ_WAIT);
   return SoundRamReadLong(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
Sh2SoundRamWriteLong(SH2_struct *sh, u32 addr, u32 val)
{
   M68KCatchUp();
   SoundRamWriteLong(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

int
ScspInit (void)
{

  if ((SoundRam = T2MemoryInit (0x80000)) == NULL)
    return -1;
  if ((scsp_cpu_ram_own = T2MemoryInit (0x80000)) == NULL)
    return -1;
  scsp_cpu_ram = SoundRam;

  if ((ScspInternalVars = (ScspInternal *)calloc(1, sizeof(ScspInternal))) == NULL)
    return -1;

  M68KMusashiInit();

  IsM68KRunning = 0;

  scsp_init (SoundRam, &c68k_interrupt_handler, &scu_interrupt_handler);
  ScspInternalVars->scsptiming1 = 0;
  ScspInternalVars->scsptiming2 = 0;

  // Allocate enough memory for each channel buffer(may have to change)
  scspsoundlen = 44100 / 60; // assume it's NTSC timing
  scsplines = 263;
  scspsoundbufs = 10; // should be enough to prevent skipping
  scspsoundbufsize = scspsoundlen * scspsoundbufs;
  if (scsp_alloc_bufs () < 0)
    return -1;

  // Reset output pointers
  scspsoundgenpos = 0;
  scspsoundoutleft = 0;

  if (YuiAudioInit () != 0)
    {
      YabSetError (YAB_ERR_CANNOTINIT, (void *)"Sound output");
      return -1;
    }
  return 0;
}

//////////////////////////////////////////////////////////////////////////////

void
ScspDeInit (void)
{
  M68KThreadStop();
  if (scspchannel[0].data32)
    free(scspchannel[0].data32);
  scspchannel[0].data32 = NULL;

  if (scspchannel[1].data32)
    free(scspchannel[1].data32);
  scspchannel[1].data32 = NULL;

  YuiAudioDeInit ();

  free(ScspInternalVars);
  ScspInternalVars = NULL;

  if (SoundRam)
    T2MemoryDeInit (SoundRam);
  SoundRam = NULL;
  if (scsp_cpu_ram_own)
    T2MemoryDeInit (scsp_cpu_ram_own);
  scsp_cpu_ram_own = scsp_cpu_ram = NULL;
}

//////////////////////////////////////////////////////////////////////////////

void
M68KStart (void)
{
  M68KCatchUp();
  M68KMusashiReset();
  savedcycles = 0;
  IsM68KRunning = 1;
}

//////////////////////////////////////////////////////////////////////////////

void
M68KStop (void)
{
  M68KCatchUp();
  IsM68KRunning = 0;
}

//////////////////////////////////////////////////////////////////////////////

u32
ScspMonitorSlot (void)
{
  return scsp.mslc;
}

void
ScspReset (void)
{
  M68KCatchUp();
  ScspQueueSync();
  scsp_reset();
  m68k_mint_seen = 0;
  if (scsp_q)
    scsp_queue_resync();
  sstep_n = sstep_done = sstep_chunk = 0;
  sstep_on = -1;
}

//////////////////////////////////////////////////////////////////////////////

int
ScspChangeVideoFormat (int type)
{
  M68KCatchUp();
  ScspQueueSync();
  scspsoundlen = 44100 / (type ? 50 : 60);
  scsplines = type ? 313 : 263;
  scspsoundbufsize = scspsoundlen * scspsoundbufs;

  if (scsp_alloc_bufs () < 0)
    return -1;
  /* the positions pointed into the old buffers */
  scspsoundgenpos = 0;
  scspsoundoutleft = 0;

  YuiAudioChangeVideoFormat (type ? 50 : 60);

  return 0;
}

//////////////////////////////////////////////////////////////////////////////

static void
M68KExecInline (s32 cycles)
{
  s32 newcycles = savedcycles - cycles;
  if (UNLIKELY(sq_run.n))
    ScspRunFlush();
  if (LIKELY(IsM68KRunning))
    {
      if (LIKELY(newcycles < 0))
        {
          s32 cyclestoexec = -newcycles;
          newcycles += M68KMusashiExec(cyclestoexec);
        }
      savedcycles = newcycles;
    }
}

//////////////////////////////////////////////////////////////////////////////
// Sound queue (core option "Sound CPU on Second Core")
//
// At the end of every line the main loop runs the SCSP's timers, makes the
// line's samples, and then runs the 68K for that line. With the option on, a
// second thread does this work on another core while the SH-2s go on, in two
// stages with a queue each.
//
// The first stage is the 68K and the timers (m68kq: M68KQ_EXEC, EXECS, TICK,
// OUT). They only exchange data with the rest of the machine through sound
// RAM and the SCSP's registers, so the emulation thread drains this queue,
// doing what the thread hasn't itself, before anything that touches them: the
// SH-2 and SCU DMA sound handlers, state saves, resets, starts and stops
// (M68KCatchUp). It never waits for a sample there.
//
// The second stage makes the samples (sq), behind the first. Nothing on the
// emulation side needs a sample when it is made. The samples are made from
// state only this stage touches:
// - SoundRam, the sound RAM the slots play and the effect DSP reads and writes;
// - new_scsp, the slots, and scsp_dsp, the effect DSP;
// - scsp_dac18b.
// The CPUs have their own: scsp_cpu_ram, the slot registers in scsp_front and
// the common registers in scsp. A CPU's write changes its side at once and is
// queued for the samples' side, in order with the lines. A line is queued with
// the common registers its samples read (MVOL, RBL, RBP, DAC18B) and the slot
// the monitor shows (MSLC). The samples so see each write at the line they see
// it at with the option off, and come out the same.
//
// The slot monitor (CA, SGC, EG) shows a slot's address and envelope. They
// follow from the slot's own registers and state, not from sample data, so the
// first stage steps them itself, in scsp_front, for the slots a driver
// polls (scsp_track), with each line it queues (scsp_monitor_step). Another
// slot's monitor waits for the samples when it is read. A slot read
// SQ_TRACK_READS times within SQ_TRACK_FRAMES frames takes its state from
// the samples' side at such a wait and is stepped from then on, its monitor
// answered at once, until it is read less often. Stepping costs more than
// the waits of a driver that reads every slot's monitor a few times a second.
//
// What else the samples' side makes and a CPU reads waits for the samples:
// - the slots' output stack (0x600-0x6FF), for the last line queued;
// - the DSP's data registers (0xC00-0xEE3), for everything queued. Its
//   coefficients, addresses and program are read from the CPUs' copy;
// - the sound RAM the DSP may write (scsp_hazard), for everything queued. It is
//   then read from SoundRam. That RAM is the ring buffer RBP and RBL place, when
//   a step of the program has MWT, and 128 KB from RBP when such a step has
//   TABLE;
// - the frame's samples, at the frame's end (ScspFrameEnd).
// Resets, state saves and state loads wait for everything queued.
//
// The thread runs first-stage entries before samples, so the emulation thread
// finds the 68K up to date or nearly. Either thread runs an entry of either
// queue, whichever holds the queue's lock (m68kq_lock, then sq_lock).
//
// An interrupt for the main CPUs must reach them in step. The 68K and the
// timers can raise one only while MCIEB has a bit set. Many games set bits
// that never raise one, so the first stage stays queued until the sound side
// first interrupts the main CPUs. From then on, while MCIEB has a bit set, the
// first stage runs on the emulation thread and the thread makes the samples
// alone. An interrupt raised by queued work is late: it is delivered at the
// next drain: the frame's end at the latest (ScspFrameEnd), or M68KQ_LAG entries
// later (M68KQueueOn), whichever comes first. That
// is the first one after a reset, and any raised by a 68K that sets MCIEB
// itself.
//
// With the option off there are no queues: the emulation thread does it all,
// from the one sound RAM and the one set of slots. Both ways give the same
// sound. YAB_M68K_THREAD=0/1 overrides the option. YAB_SCSP_QUEUE_CHECK=1
// compares the CPUs' side with the samples' after every line, and 2 also
// steps every slot (tests).

enum { M68KQ_EXEC,     /* a 68K chunk: its cycles */
       M68KQ_EXECS,    /* owed chunks (M68KPayOwed): count, which ones are 1 longer, base length */
       M68KQ_TICK,     /* a line's timers and its samples queued: count | CD count << 4 | CD start / 4 << 8 */
       M68KQ_OUT };    /* the frame's samples queued for handing out: slot of sq_gen */
#define M68KQ_SIZE 8192                   // > 3 frames of decilines (a power of 2)
static struct { s32 type, arg; u32 res; u32 sm, cd; } m68kq[M68KQ_SIZE];   // res: what the entry left (M68KQ_RES_*)
/* sm, cd (YAB_SCSP_SAMPLE_STEP=1, EXEC and EXECS): the samples made after each chunk, two bits a
   chunk, and the CD samples they take, count | start / 4 << 8 */
enum { M68KQ_RES_MCI = 1,   /* MCIEB has a bit set after it */
       M68KQ_RES_INT = 2 }; /* it raised an interrupt for the main CPUs */
#define M68KQ_LAG 2048                    // the entries the emulation thread queues ahead of the first stage, at most
static volatile int m68kq_lock;           // held while a first-stage entry runs
static u32 m68k_wake = 16;                // first-stage entries queued before a sleeping thread is woken (YAB_M68K_WAKE)
static void scsp_front_line(u32 n, u32 cdn, u32 cdstart);
static void scsp_front_out(u32 g);
static void new_scsp_run_samples(u32 n, u32 cdn, u32 start);
static void scsp_line_samples(u32 n, u32 cdn, u32 start, u32 rbp, u32 rbl, u32 mvol, int timers);
void new_scsp_update_samples(s32 *bufL, s32 *bufR, int scspsoundlen);
/* the frame's samples handed out, queued (SQ_OUT, b = slot) */
#define SQ_GENS 8
static struct { u32 pos, len; } sq_gen[SQ_GENS];
static u32 sq_gens;                       // OUT entries queued so far
static u32 sq_gen_entry;                  // queue index of the last one
#define SQ_SIZE 8192                      // a power of 2
static struct { u32 a, b; } sq[SQ_SIZE];  // a: type << 28 | address
/* next entry to queue / to run, each on its own cache line: the two threads write one each */
static volatile u32 sq_head ALIGNED(64);
static volatile u32 sq_tail ALIGNED(64);
static u32 sq_tail_seen ALIGNED(64);      // sq_tail as the queuing side last read it
static volatile int sq_lock;              // held while entries run
static int m68k_thread_on = -1;           // the thread runs; -1: not decided yet
static int m68k_thread_log;
static u32 sq_wake = 4;                   // lines queued by the emulation thread before a sleeping thread is woken
static u32 sq_spin = 0;                   // polls of an empty queue before sleeping (YAB_M68K_SPIN)
static u32 sq_sleep_lines;                // lines queued since the thread was seen asleep
static volatile int m68k_thread_run;
static volatile int m68k_thread_sleeping;   // the thread sleeps, and no wake is on its way
static int sq_check;                      // YAB_SCSP_QUEUE_CHECK
static u32 sq_check_bad;
static u32 sq_frames;
static struct { u32 ca, sgc, eg; } scsp_mon_back;   // the monitor as queued work last set it
/* The effect DSP's steps as the CPUs wrote them: bit 0 MWT, bit 1 MWT with TABLE */
static u8 scsp_mwt[128];
static u32 scsp_n_mwt, scsp_n_tbl;
static int scsp_hazard_stale;             // scsp_hazard holds more than the registers now give
enum { SQS_QUEUED, SQS_HERE, SQS_WAKES, SQS_FULL, SQS_MON, SQS_STACK, SQS_DSP, SQS_RAM,
       SQS_Q1, SQS_Q1HERE, SQS_Q1DRAINS, SQS_Q1WAITS, SQS_MINT, SQS_N };
static u32 sq_stat[SQS_N];

#if defined(__arm__) || defined(__aarch64__)
#define M68K_CPU_RELAX() __asm__ volatile("yield" ::: "memory")
#elif defined(__i386__) || defined(__x86_64__)
#define M68K_CPU_RELAX() __asm__ volatile("pause" ::: "memory")
#else
#define M68K_CPU_RELAX() __asm__ volatile("" ::: "memory")
#endif

/* Wakes the sleeping thread, once: the flag is taken, so the pushes that follow before the
   thread is up don't wake it again. Every taking is followed by a wake, so a thread that sets
   the flag again meanwhile still finds its wake. */
static void
ScspQueueWake (void)
{
  if (__atomic_exchange_n(&m68k_thread_sleeping, 0, __ATOMIC_SEQ_CST))
  {
    sq_stat[SQS_WAKES]++;
    YabThreadWake(YAB_THREAD_SCSP);
  }
}

/* Runs the oldest entry; the caller holds sq_lock and the queue isn't empty */
static void
ScspQueueRunOne (void)
{
  const u32 t = __atomic_load_n(&sq_tail, __ATOMIC_RELAXED);
  const u32 a = sq[t % SQ_SIZE].a, b = sq[t % SQ_SIZE].b;
  u32 next = t + 1;
  switch (a >> 28)
  {
  case SQ_RAMB:
    T2WriteByte(SoundRam, a & 0x7FFFF, b);
    break;
  case SQ_RAMFILL:
  {
    /* the pairs a byte swap exchanges are whole between e and f */
    u32 e = a & 0x7FFFF, f = e + (b >> 8);
    if (e & 1)
      T2WriteByte(SoundRam, e++, b);
    if ((f & 1) && f > e)
      T2WriteByte(SoundRam, --f, b);
    if (f > e)
      memset(SoundRam + e, b & 0xFF, f - e);
    break;
  }
  case SQ_RAMRUN:
  {
    u8 d[SQ_RUN_DATA];
    u32 i, k = (b + 7) / 8;
    for (i = 0; i < k; i++)
      memcpy(d + 8 * i, &sq[(t + 1 + i) % SQ_SIZE], 8);
    for (i = 0; i < b; i++)
      T2WriteByte(SoundRam, (a & 0x7FFFF) + i, d[i]);
    next += k;
    break;
  }
  case SQ_RAMW:
    T2WriteWord(SoundRam, a & 0x7FFFF, b);
    break;
  case SQ_RAML:
    T2WriteLong(SoundRam, a & 0x7FFFF, b);
    break;
  case SQ_REGB:
    scsp_back_w_b(a & 0xFFF, b);
    break;
  case SQ_REGW:
    scsp_back_w_w(a & 0xFFF, b);
    break;
  case SQ_MON:
  {
    const struct Slot *m = &new_scsp.slots[b & 0x1F];
    scsp_mon_back.ca = m->state.read_addr >> 5;
    scsp_mon_back.sgc = m->state.envelope;
    scsp_mon_back.eg = m->regs.eg_bypass ? 0 : m->state.attenuation >> 5;
    break;
  }
  case SQ_LINE:  // a: CD start / 4 | count << 17 | CD count << 21; b: MVOL | RBL << 4 | RBP << 6 | MSLC << 13 | DAC18B << 18
  {
    const struct Slot *m = &new_scsp.slots[(b >> 13) & 0x1F];
    scsp_dac18b = (b >> 18) & 1;
    scsp_line_samples((a >> 17) & 15, (a >> 21) & 15, (a & 0x1FFFF) * 4, (b >> 6) & 0x7F, (b >> 4) & 3, b & 15, 0);
    scsp_mon_back.ca = m->state.read_addr >> 5;
    scsp_mon_back.sgc = m->state.envelope;
    scsp_mon_back.eg = m->regs.eg_bypass ? 0 : m->state.attenuation >> 5;
    break;
  }
  case SQ_OUT:
  {
    u32 g = b % SQ_GENS;
    s32 *bufL = (s32 *)&scspchannel[0].data32[sq_gen[g].pos];
    s32 *bufR = (s32 *)&scspchannel[1].data32[sq_gen[g].pos];
    memset(bufL, 0, sizeof(u32) * sq_gen[g].len);
    memset(bufR, 0, sizeof(u32) * sq_gen[g].len);
    new_scsp_update_samples(bufL, bufR, sq_gen[g].len);
    break;
  }
  }
  __atomic_store_n(&sq_tail, next, __ATOMIC_RELEASE);
}

static INLINE int
ScspQueueTryLock (void)
{
  return !__atomic_exchange_n(&sq_lock, 1, __ATOMIC_ACQUIRE);
}

static INLINE void
ScspQueueUnlock (void)
{
  __atomic_store_n(&sq_lock, 0, __ATOMIC_RELEASE);
}

/* The emulation thread, waiting for the sound thread's entries to end: a spin, then the core given
   up between polls. The sound thread runs at SCHED_BATCH; preempted in the middle of an entry
   (a line's samples), it gets a core back without the emulation thread spinning out its own
   quantum. Past the spin the wait only polls more slowly: with nothing else waiting for the
   core the yield returns at once. */
static INLINE void
ScspQueueWaitLock (u32 *spins)
{
  if (++*spins < 4096)
    M68K_CPU_RELAX();
  else
    YabThreadYield();
}

/* Runs the oldest first-stage entry; the caller holds m68kq_lock and the queue isn't empty */
static void
M68KQueueRunOne (void)
{
  const u32 t = __atomic_load_n(&m68kq_tail, __ATOMIC_RELAXED);
  const s32 type = m68kq[t % M68KQ_SIZE].type, arg = m68kq[t % M68KQ_SIZE].arg;
  m68k_job_defer = 1;
  m68k_job_raised = 0;
  switch (type)
  {
  case M68KQ_EXEC:
    M68KExecInline(arg);
    if (UNLIKELY(m68kq[t % M68KQ_SIZE].sm))
    {
      u32 cd = m68kq[t % M68KQ_SIZE].cd;
      scsp_front_line(m68kq[t % M68KQ_SIZE].sm, cd & 0xFF, (cd >> 8) * 4);
    }
    break;
  case M68KQ_EXECS:
  {
    s32 i, n = arg & 15, longer = (arg >> 4) & 0x3FF, base = arg >> 16;
    u32 sm = m68kq[t % M68KQ_SIZE].sm;
    M68K_IDLE_CHAIN(1);
    if (LIKELY(!sm))
      for (i = 0; i < n; i++)
        M68KExecInline(base + ((longer >> i) & 1));
    else
    {
      /* the samples after their chunks, each group taking its share of the CD samples in order */
      u32 cd = m68kq[t % M68KQ_SIZE].cd, cdn = cd & 0xFF, cdpos = (cd >> 8) * 4;
      for (i = 0; i < n; i++)
      {
        const u32 s = (sm >> (2 * i)) & 3;
        M68KExecInline(base + ((longer >> i) & 1));
        if (s)
        {
          const u32 c = s < cdn ? s : cdn;
          M68K_IDLE_CHAIN(0);
          scsp_front_line(s, c, cdpos);
          M68K_IDLE_CHAIN(1);
          cdn -= c;
          cdpos += c * 4;
          if (cdpos >= sizeof(cddabuf.data))
            cdpos -= sizeof(cddabuf.data);
        }
      }
    }
    M68K_IDLE_CHAIN(0);
    break;
  }
  case M68KQ_TICK:
    scsp_front_line(arg & 15, (arg >> 4) & 15, ((u32)arg >> 8) * 4);
    break;
  case M68KQ_OUT:
    scsp_front_out((u32)arg);
    break;
  }
  if (sq_run.n)
    ScspRunFlush();
  m68k_job_defer = 0;
  m68kq[t % M68KQ_SIZE].res = (scsp.mcieb ? M68KQ_RES_MCI : 0) | (m68k_job_raised ? M68KQ_RES_INT : 0);
  __atomic_store_n(&m68kq_tail, t + 1, __ATOMIC_RELEASE);
}

static INLINE int
M68KQueueTryLock (void)
{
  return !__atomic_exchange_n(&m68kq_lock, 1, __ATOMIC_ACQUIRE);
}

static INLINE void
M68KQueueUnlock (void)
{
  __atomic_store_n(&m68kq_lock, 0, __ATOMIC_RELEASE);
}

/* The sound thread. First-stage entries come first; then samples, a line at a time while
   first-stage entries wait. It spins briefly when both queues run dry, then sleeps until the
   emulation thread wakes it. */
static void
ScspQueueThreadMain (void *arg)
{
  (void)arg;
#ifdef __linux__
  {
    /* Like the VDP1 render thread: being woken mustn't preempt the
       emulation thread (it runs the queues itself where it waits for them) */
    struct sched_param sp = { 0 };
    const char *b = getenv("YAB_M68K_THREAD_BATCH");
    if (!b || atoi(b))
      sched_setscheduler(0, SCHED_BATCH, &sp);
  }
#endif
  while (__atomic_load_n(&m68k_thread_run, __ATOMIC_ACQUIRE))
  {
    u32 spins = 0;
    for (;;)
    {
      const int q1 = __atomic_load_n(&m68kq_head, __ATOMIC_ACQUIRE) != __atomic_load_n(&m68kq_tail, __ATOMIC_ACQUIRE);
      const int q2 = __atomic_load_n(&sq_head, __ATOMIC_ACQUIRE) != __atomic_load_n(&sq_tail, __ATOMIC_ACQUIRE);
      int ran = 0;
      if (!q1 && !q2)
        break;
      /* A lock is held for one first-stage entry, or for the writes up to a line and the line:
         when the thread loses its core, the emulation thread waits for that much at most, and
         runs the rest itself */
      if (q1 && M68KQueueTryLock())
      {
        YAB_PROF_TBEGIN(PROF_T_M68K);
        if (__atomic_load_n(&m68kq_head, __ATOMIC_ACQUIRE) != m68kq_tail)
          M68KQueueRunOne();
        YAB_PROF_TEND(PROF_T_M68K);
        M68KQueueUnlock();
        ran = 1;
        if (__atomic_load_n(&m68kq_head, __ATOMIC_ACQUIRE) != __atomic_load_n(&m68kq_tail, __ATOMIC_ACQUIRE))
          continue;
      }
      if (__atomic_load_n(&sq_head, __ATOMIC_ACQUIRE) != __atomic_load_n(&sq_tail, __ATOMIC_ACQUIRE) &&
          ScspQueueTryLock())
      {
        YAB_PROF_TBEGIN(PROF_T_M68K);
        while (__atomic_load_n(&sq_head, __ATOMIC_ACQUIRE) != sq_tail)
        {
          const int line = sq[sq_tail % SQ_SIZE].a >> 28 == SQ_LINE;
          ScspQueueRunOne();
          if (line)
            break;
        }
        YAB_PROF_TEND(PROF_T_M68K);
        ScspQueueUnlock();
        ran = 1;
      }
      if (!ran)
        M68K_CPU_RELAX();
    }
    /* both empty: sleep, after sq_spin polls if YAB_M68K_SPIN asks for them. Sleeping at once
       costs no frame time on the RK3566 and saves the CPU the polls take. */
    while (__atomic_load_n(&m68kq_head, __ATOMIC_ACQUIRE) == __atomic_load_n(&m68kq_tail, __ATOMIC_ACQUIRE) &&
           __atomic_load_n(&sq_head, __ATOMIC_ACQUIRE) == __atomic_load_n(&sq_tail, __ATOMIC_ACQUIRE))
    {
      if (!__atomic_load_n(&m68k_thread_run, __ATOMIC_ACQUIRE))
        return;
      if (++spins < sq_spin)
      {
        M68K_CPU_RELAX();
        continue;
      }
      __atomic_store_n(&m68k_thread_sleeping, 1, __ATOMIC_SEQ_CST);
      if (__atomic_load_n(&m68kq_head, __ATOMIC_SEQ_CST) == __atomic_load_n(&m68kq_tail, __ATOMIC_SEQ_CST) &&
          __atomic_load_n(&sq_head, __ATOMIC_SEQ_CST) == __atomic_load_n(&sq_tail, __ATOMIC_SEQ_CST) &&
          __atomic_load_n(&m68k_thread_run, __ATOMIC_SEQ_CST))
        YabThreadSleep();
      __atomic_store_n(&m68k_thread_sleeping, 0, __ATOMIC_SEQ_CST);
      break;
    }
  }
}

/* The emulation thread: wait until the first stage has run past entry idx, running what the
   thread isn't */
static void
M68KQueueWaitTo (u32 idx)
{
  u32 spins = 0;
  YAB_PROF_TBEGIN(PROF_W_M68K);
  while ((s32)(__atomic_load_n(&m68kq_tail, __ATOMIC_ACQUIRE) - idx) <= 0)
  {
    if (M68KQueueTryLock())
    {
      while ((s32)(__atomic_load_n(&m68kq_tail, __ATOMIC_RELAXED) - idx) <= 0)
      {
        M68KQueueRunOne();
        sq_stat[SQS_Q1HERE]++;
      }
      M68KQueueUnlock();
    }
    else
    {
      sq_stat[SQS_Q1WAITS]++;
      ScspQueueWaitLock(&spins);
    }
  }
  YAB_PROF_TEND(PROF_W_M68K);
}

/* The emulation thread: every first-stage entry queued is run (together with the thread), then
   the interrupts they raised for the main CPUs are delivered */
static void
M68KQueueDrain (void)
{
  sq_stat[SQS_Q1DRAINS]++;
  if (m68kq_head != __atomic_load_n(&m68kq_tail, __ATOMIC_ACQUIRE))
    M68KQueueWaitTo(m68kq_head - 1);
  m68kq_synced = m68kq_head;
  if (__atomic_load_n(&m68k_pending_mint, __ATOMIC_ACQUIRE))
  {
    m68k_pending_mint = 0;
    sq_stat[SQS_MINT]++;
    m68k_mint_seen = 1;
    scsp.mintf ();
  }
}

/* The emulation thread: whether the 68K and the timers go to the thread now. Not while they
   interrupt the main CPUs: while MCIEB has a bit set, in a game whose sound side has raised
   such an interrupt before. With nothing queued since the last drain, MCIEB is as the
   emulation thread sees it. Otherwise queued work may have set it, or raised an interrupt.
   The entry M68KQ_LAG back says so, once it has run, and the queue is then drained: the
   interrupt is late by that many entries at most, and by as many in every run. The answer
   never depends on how far the thread has got. */
static INLINE int
M68KQueueOn (void)
{
  u32 k;
  if (!scsp_q)
    return 0;
  if (m68kq_head == m68kq_synced)
    return !(scsp.mcieb && m68k_mint_seen);
  k = m68kq_head - M68KQ_LAG;
  if ((s32)(k - m68kq_synced) >= 0)
  {
    if ((s32)(__atomic_load_n(&m68kq_tail, __ATOMIC_ACQUIRE) - k) <= 0)
      M68KQueueWaitTo(k);
    if ((m68kq[k % M68KQ_SIZE].res & M68KQ_RES_INT) ||
        (m68kq[k % M68KQ_SIZE].res && m68k_mint_seen))
      return 0;   // (the caller catches up: the drain)
  }
  return 1;
}

static INLINE void
M68KQueuePushS (s32 type, s32 arg, u32 sm, u32 cd)
{
  u32 h;
  if (type != M68KQ_EXEC && type != M68KQ_EXECS && m68k_owed_decilines)
    M68KPayOwed();  // the 68K's owed chunks come first
  h = m68kq_head;
  if (h - __atomic_load_n(&m68kq_tail, __ATOMIC_ACQUIRE) >= M68KQ_SIZE)
    M68KQueueDrain();
  m68kq[h % M68KQ_SIZE].type = type;
  m68kq[h % M68KQ_SIZE].arg = arg;
  m68kq[h % M68KQ_SIZE].sm = sm;
  m68kq[h % M68KQ_SIZE].cd = cd;
  sq_stat[SQS_Q1]++;
  __atomic_store_n(&m68kq_head, h + 1, __ATOMIC_SEQ_CST);
  if (__atomic_load_n(&m68k_thread_sleeping, __ATOMIC_SEQ_CST) &&
      h + 1 - __atomic_load_n(&m68kq_tail, __ATOMIC_SEQ_CST) >= m68k_wake)
    ScspQueueWake();
}

#define M68KQueuePush(type, arg) M68KQueuePushS(type, arg, 0, 0)

/* The emulation thread: wait until the queue has run past entry idx, running what the thread
   isn't */
static void
ScspQueueDrainTo (u32 idx)
{
  u32 spins = 0;
  YAB_PROF_TBEGIN(PROF_W_M68K);
  while ((s32)(__atomic_load_n(&sq_tail, __ATOMIC_ACQUIRE) - idx) <= 0)
  {
    if (ScspQueueTryLock())
    {
      while ((s32)(__atomic_load_n(&sq_tail, __ATOMIC_RELAXED) - idx) <= 0)
      {
        ScspQueueRunOne();
        sq_stat[SQS_HERE]++;
      }
      ScspQueueUnlock();
    }
    else
      ScspQueueWaitLock(&spins);
  }
  YAB_PROF_TEND(PROF_W_M68K);
}

/* The emulation thread: everything queued is done. The samples' side is then up to date and at
   rest, and the monitor is in scsp. */
static void
ScspQueueSync (void)
{
  if (sq_run.n)
    ScspRunFlush();
  if (sq_head != __atomic_load_n(&sq_tail, __ATOMIC_ACQUIRE))
    ScspQueueDrainTo(sq_head - 1);
  if (!scsp_mon_valid)
  {
    scsp.ca = scsp_mon_back.ca;
    scsp.sgc = scsp_mon_back.sgc;
    scsp.eg = scsp_mon_back.eg;
    scsp_mon_valid = 1;
  }
}

/* Counts a CPU's read that waits for the queue: 0 a DSP register, 1 the slots' output stack,
   2 sound RAM the DSP may write */
static void
scsp_wait_stat (int which)
{
  sq_stat[which == 0 ? SQS_DSP : which == 1 ? SQS_STACK : SQS_RAM]++;
}

/* The monitor of a slot the CPUs' side doesn't step is read: once everything queued is done,
   the samples' side has set it. A slot read often enough is stepped from here on, from the
   state it has there. */
static void
ScspQueueMonitor (void)
{
  sq_stat[SQS_MON]++;
  ScspQueueSync();
  if (scsp_mon_count[scsp.mslc] >= SQ_TRACK_READS)
  {
    scsp_front.slots[scsp.mslc].state = new_scsp.slots[scsp.mslc].state;
    scsp_track |= 1u << scsp.mslc;
  }
}

/* YAB_SCSP_QUEUE_CHECK: with everything queued done, the CPUs' side against the samples': the
   slot registers, the counts, the stepped slots' state, and now and then the sound RAM the DSP
   doesn't write */
static void
ScspQueueCheck (void)
{
  static u32 lines;
  const int valid = scsp_mon_valid;
  u32 k, bad = 0;
  ScspQueueSync();
  scsp_mon_valid = valid;   // a monitor still to read keeps its wait, and its slot gets stepped
  if (scsp_front.frame != new_scsp.frame || scsp_front_noise != new_scsp_noise_steps())
    bad |= 1;
  for (k = 0; k < 32; k++)
  {
    const struct SlotState *f = &scsp_front.slots[k].state, *b = &new_scsp.slots[k].state;
    if (memcmp(&scsp_front.slots[k].regs, &new_scsp.slots[k].regs, sizeof(struct SlotRegs)))
      bad |= 2;
    if ((f->envelope == RELEASE) != (b->envelope == RELEASE))
      bad |= 4;
    if (((scsp_track >> k) & 1) &&
        (f->read_addr != b->read_addr || f->envelope != b->envelope || f->attenuation != b->attenuation ||
         f->sample_offset != b->sample_offset || f->waveform_phase_value != b->waveform_phase_value ||
         f->lfo_pos != b->lfo_pos || f->lfo_time_counter != b->lfo_time_counter || f->in_loop != b->in_loop ||
         f->backwards != b->backwards || f->eg_keyon_skip != b->eg_keyon_skip))
      bad |= 8 | (k << 8);
  }
  if (scsp_front_dac18b != scsp_dac18b)
    bad |= 16;
  if (memcmp(scsp_front_coef, scsp_dsp.coef, sizeof(scsp_front_coef)) ||
      memcmp(scsp_front_madrs, scsp_dsp.madrs, sizeof(scsp_front_madrs)) ||
      memcmp(scsp_front_mpro, scsp_dsp.mpro, sizeof(scsp_front_mpro)))
    bad |= 64;
  if ((++lines & 255) == 0)
    for (k = 0; k < 64; k++)
      if (!((scsp_hazard >> k) & 1) && memcmp(scsp_cpu_ram_own + k * 0x2000, SoundRam + k * 0x2000, 0x2000))
        bad |= 32;
  if (bad && sq_check_bad++ < 20)
    fprintf(stderr, "sound queue check: the two sides differ (%x) at line %u\n", bad, lines);
}

/* Queues an entry for the samples' side and returns its index. The first stage calls it, on
   either thread. A sleeping thread is woken once the emulation thread has queued sq_wake lines,
   or the frame's hand-out. With k, k slots of data follow the entry. */
static u32
ScspQueuePushN (u32 type, u32 a, u32 b, const u8 *data, u32 k)
{
  const u32 h = sq_head;
  u32 i;
  /* the tail only moves on, so room seen once is still there */
  if (UNLIKELY(h + k - sq_tail_seen >= SQ_SIZE) &&
      h + k - (sq_tail_seen = __atomic_load_n(&sq_tail, __ATOMIC_ACQUIRE)) >= SQ_SIZE)
  {
    sq_stat[SQS_FULL]++;
    ScspQueueDrainTo(h - 1);
  }
  sq[h % SQ_SIZE].a = (type << 28) | a;
  sq[h % SQ_SIZE].b = b;
  for (i = 0; i < k; i++)
    memcpy(&sq[(h + 1 + i) % SQ_SIZE], data + 8 * i, 8);
  sq_stat[SQS_QUEUED]++;
  __atomic_store_n(&sq_head, h + 1 + k, __ATOMIC_RELEASE);
  /* The thread's sleep is looked at with a line and with the frame's hand-out only: the writes
     between two lines wait for the next one with it */
  if (type >= SQ_LINE)
  {
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (__atomic_load_n(&m68k_thread_sleeping, __ATOMIC_SEQ_CST))
    {
      if (type == SQ_OUT || ++sq_sleep_lines >= sq_wake)
      {
        sq_sleep_lines = 0;
        ScspQueueWake();
      }
    }
    else
      sq_sleep_lines = 0;
  }
  return h;
}

/* A held run goes first */
static u32
ScspQueuePush (u32 type, u32 a, u32 b)
{
  if (UNLIKELY(sq_run.n))
    ScspRunFlush();
  return ScspQueuePushN(type, a, b, NULL, 0);
}

/* The run queued: one byte as itself, bytes of one value as a fill, others with their data */
static void
ScspRunFlush (void)
{
  const u32 n = sq_run.n;
  const u32 lo = sq_run.dir == 1 ? sq_run.first : sq_run.first - (n - 1);
  sq_run.n = 0;
  sq_run.next = ~0u;
  if (n == 1)
    ScspQueuePushN(SQ_RAMB, sq_run.first, sq_run.buf[0], NULL, 0);
  else if (sq_run.same)
    ScspQueuePushN(SQ_RAMFILL, lo, sq_run.buf[0] | (n << 8), NULL, 0);
  else
  {
    u8 d[SQ_RUN_DATA] = { 0 };
    u32 i;
    for (i = 0; i < n; i++)
      d[i] = sq_run.buf[sq_run.dir == 1 ? i : n - 1 - i];
    ScspQueuePushN(SQ_RAMRUN, lo, n, d, (n + 7) / 8);
  }
}

/* A byte that doesn't extend the run: the run's direction from its second byte, or a new run */
static SQ_NOINLINE void
ScspRunMiss (u32 addr, u8 val)
{
  if (sq_run.n == 1 && (addr == sq_run.first + 1 || addr == sq_run.first - 1))
  {
    sq_run.dir = addr - sq_run.first;
    sq_run.buf[1] = val;
    sq_run.same = val == sq_run.buf[0];
    sq_run.n = 2;
    sq_run.next = addr + sq_run.dir;
    return;
  }
  if (sq_run.n)
    ScspRunFlush();
  sq_run.first = addr;
  sq_run.buf[0] = val;
  sq_run.same = 1;
  sq_run.n = 1;
  sq_run.next = ~0u;
}

/* The sound RAM the effect DSP may write with the registers as the CPUs have set them, a bit for
   each 8 KB. A step's address is MADRS and the counters within the ring buffer's length (RBL),
   or within 64K words with TABLE, from RBP x 4K words on, in the 512K words the DSP addresses;
   it writes the lower half of them, the sound RAM. */
static u64
scsp_dsp_region (void)
{
  const u32 units = scsp_n_tbl ? 16 : 2u << (scsp.rbl & 3);
  u64 hz = 0;
  u32 k;
  if (!scsp_n_mwt)
    return 0;
  for (k = 0; k < units; k++)
  {
    const u32 u = (scsp.rbp + k) & 0x7F;
    if (u < 64)
      hz |= 1ull << u;
  }
  return hz;
}

/* RBP, RBL or a step's MWT or TABLE written: lines queued before still write where the DSP
   wrote until now, so scsp_hazard only grows here. ScspFrameEnd takes out what is left over. */
static void
scsp_hazard_grow (void)
{
  u64 hz;
  if (!scsp_q)
    return;
  hz = scsp_dsp_region();
  scsp_hazard |= hz;
  if (scsp_hazard != hz)
    scsp_hazard_stale = 1;
}

static void
scsp_front_mwt (u32 step, u32 flags)
{
  const u32 old = scsp_mwt[step];
  if (old == flags)
    return;
  scsp_mwt[step] = flags;
  scsp_n_mwt += (flags & 1) - (old & 1);
  scsp_n_tbl += (flags >> 1) - (old >> 1);
  scsp_hazard_grow();
}

/* With nothing queued: scsp_hazard from the DSP's program and the registers as they are, and the
   write the DSP's last step left for the next sample. RAM that leaves it is the CPUs' again,
   as the samples' side has it. */
static void
scsp_hazard_rebuild (void)
{
  u64 hz, gone;
  u32 i;
  scsp_n_mwt = scsp_n_tbl = 0;
  for (i = 0; i < 128; i++)
  {
    const u64 m = scsp_dsp.mpro[i];
    scsp_mwt[i] = ((m >> 30) & 1) | (((m >> 30) & (m >> 31) & 1) << 1);
    scsp_n_mwt += scsp_mwt[i] & 1;
    scsp_n_tbl += scsp_mwt[i] >> 1;
  }
  hz = scsp_dsp_region();
  if (scsp_dsp.need_write && !(scsp_dsp.io_addr & 0x40000))
    hz |= 1ull << ((scsp_dsp.io_addr & 0x3ffff) >> 12);
  gone = scsp_hazard & ~hz;
  for (i = 0; i < 64; i++)
    if ((gone >> i) & 1)
      memcpy(scsp_cpu_ram_own + i * 0x2000, SoundRam + i * 0x2000, 0x2000);
  scsp_hazard = hz;
  scsp_hazard_stale = hz != scsp_dsp_region();
}

/* The samples' side reset or loaded, with nothing queued: the CPUs' slot registers and the
   DSP's RAM follow it */
static void
scsp_queue_resync (void)
{
  memcpy(&scsp_front, &new_scsp, sizeof(new_scsp));
  memcpy(scsp_front_coef, scsp_dsp.coef, sizeof(scsp_front_coef));
  memcpy(scsp_front_madrs, scsp_dsp.madrs, sizeof(scsp_front_madrs));
  memcpy(scsp_front_mpro, scsp_dsp.mpro, sizeof(scsp_front_mpro));
  scsp_front_noise = new_scsp_noise_steps();
  scsp_track = sq_check >= 2 ? 0xFFFFFFFF : 0;
  memset(scsp_mon_count, 0, sizeof(scsp_mon_count));
  scsp_hazard_rebuild();
}

/* The queue on, from the state the emulation thread has made the samples with */
static void
ScspQueueOn (void)
{
  memcpy(scsp_cpu_ram_own, SoundRam, 0x80000);
  scsp_cpu_ram = scsp_cpu_ram_own;
  sq_run.n = 0;
  sq_run.next = ~0u;
  scsp_hazard = 0;
  scsp_queue_resync();
  scsp_lines_queued = 0;
  scsp_q = 1;
}

/* The queue off: everything queued is done, and the samples' side is the only one again */
static void
ScspQueueOff (void)
{
  ScspQueueSync();
  scsp_q = 0;
  scsp_cpu_ram = SoundRam;
  scsp_hazard = 0;
  scsp_hazard_stale = 0;
  scsp_dac18b = scsp_front_dac18b;
}

static int m68k_thread_wanted;            // the core option

static void
M68KThreadDecide (void)
{
  const char *env = getenv("YAB_M68K_THREAD");  // tests: overrides the option
  const char *log = getenv("YAB_M68K_THREAD_LOG");
  const char *wake = getenv("YAB_M68K_WAKE");
  const char *spin = getenv("YAB_M68K_SPIN");
  const char *check = getenv("YAB_SCSP_QUEUE_CHECK");
  m68k_thread_log = log && atoi(log);
  m68k_thread_on = env ? atoi(env) != 0 : m68k_thread_wanted;
  if (wake) m68k_wake = atoi(wake) > 0 ? atoi(wake) : 1;
  if (getenv("YAB_SCSP_LINE_WAKE")) sq_wake = atoi(getenv("YAB_SCSP_LINE_WAKE")) > 0 ? atoi(getenv("YAB_SCSP_LINE_WAKE")) : 1;
  if (spin) sq_spin = atoi(spin);
  sq_check = check ? atoi(check) : 0;
  if (m68k_thread_on)
  {
    __atomic_store_n(&m68k_thread_run, 1, __ATOMIC_SEQ_CST);
    if (YabThreadStart(YAB_THREAD_SCSP, ScspQueueThreadMain, NULL) != 0)
    {
      m68k_thread_run = 0;
      m68k_thread_on = 0;
    }
    else
      ScspQueueOn();
  }
}

static void
M68KThreadStop (void)
{
  M68KCatchUp();
  if (scsp_q)
    ScspQueueOff();
  if (m68k_thread_run)
  {
    __atomic_store_n(&m68k_thread_run, 0, __ATOMIC_SEQ_CST);
    YabThreadWake(YAB_THREAD_SCSP);
    YabThreadWait(YAB_THREAD_SCSP);
    if (sq_check)
      fprintf(stderr, "sound queue check: %u lines differ\n", sq_check_bad);
    if (m68k_thread_log)
      fprintf(stderr, "sound queue: 68K and timers queued %u, run on the emulation thread %u, drains %u, waits %u, "
              "deferred interrupts %u; samples' side queued %u, run on the emulation thread %u, full %u; wakes %u; "
              "waits for samples: monitor %u, stack %u, DSP registers %u, DSP RAM %u\n",
              sq_stat[SQS_Q1], sq_stat[SQS_Q1HERE], sq_stat[SQS_Q1DRAINS], sq_stat[SQS_Q1WAITS], sq_stat[SQS_MINT],
              sq_stat[SQS_QUEUED], sq_stat[SQS_HERE], sq_stat[SQS_FULL], sq_stat[SQS_WAKES], sq_stat[SQS_MON],
              sq_stat[SQS_STACK], sq_stat[SQS_DSP], sq_stat[SQS_RAM]);
  }
  m68k_thread_on = -1;
}

/* Core option; takes effect at the next M68KExec() */
void
M68KSetThreaded (int on)
{
  if (on == m68k_thread_wanted)
    return;
  m68k_thread_wanted = on;
  if (m68k_thread_on >= 0)
    M68KThreadStop();      // the next M68KExec() decides again
}

/* A line's samples among the 68K's chunks (YAB_SCSP_SAMPLE_STEP=1). The chip makes a sample every
   256 cycles of the 68K, so a sample interrupt or a key on between them is taken by the right
   sample. Ten chunks run between two ScspExec calls; each sample of the coming line is issued
   after the chunk its time falls in, worked out from the same count ScspExec uses, and the
   samples still due when ScspExec comes are issued there. */

int scsp_sample_step_option;   /* the core option, read at each reset */

static INLINE int
scsp_sstep_enabled (void)
{
  if (UNLIKELY(sstep_on < 0))
  {
    const char *e = getenv("YAB_SCSP_SAMPLE_STEP");
    sstep_on = e ? e[0] == '1' : scsp_sample_step_option;
  }
  return sstep_on;
}

/* k samples: their timers, then the samples, queued for the thread (pipe) or made here */
static void
scsp_issue_samples (u32 k, int pipe)
{
  u32 cdstart, cdn = scsp_take_cdda(k, &cdstart);
  if (pipe)
    M68KQueuePush(M68KQ_TICK, (s32)(k | (cdn << 4) | ((cdstart >> 2) << 8)));
  else if (scsp_q)
    scsp_front_line(k, cdn, cdstart);
  else
    new_scsp_run_samples(k, cdn, cdstart);
}

/* After a chunk: how many of the line's samples fall after it */
static INLINE u32
scsp_sstep_due (void)
{
  const u32 w = sstep_chunk++;
  u32 c = 0;
  while (sstep_done + c < sstep_n && sstep_at[sstep_done + c] <= w)
    c++;
  sstep_done += c;
  return c;
}

/* The coming line's sample places, from the count ScspExec will take for it */
static void
scsp_sstep_plan (void)
{
  const u32 a = ScspInternalVars->scsptiming2;
  const u32 p = ((scspsoundlen << 16) + scsplines / 2) / scsplines;
  u32 k, n = (a + p) >> 16;
  sstep_chunk = 0;
  sstep_done = 0;
  if (n > 16 || !p)
    n = 0;   /* placed at ScspExec */
  for (k = 0; k < n; k++)
  {
    /* the sample's time in the line, 0-1, crossed at (k + 1) - a/65536 of p */
    u32 w = (u32)((((u64)((k + 1) << 16) - a) * 10 + p - 1) / p);
    sstep_at[k] = w ? (w > 10 ? 9 : w - 1) : 0;
  }
  sstep_n = n;
}

#ifdef YAB_PROFILE
void M68KExecBody(s32 cycles);
void M68KExec(s32 cycles) { YAB_PROF_BEGIN(PROF_M68K); M68KExecBody(cycles); YAB_PROF_END(PROF_M68K); }
#define M68KExec M68KExecBody
#endif
void
M68KExec (s32 cycles)
#ifdef YAB_PROFILE
#undef M68KExec
#endif
{
  if (m68k_owed_decilines)
    M68KPayOwed();
  if (UNLIKELY(m68k_thread_on < 0))
    M68KThreadDecide();
  if (M68KQueueOn())
  {
    if (UNLIKELY(sstep_on > 0))
    {
      const u32 c = scsp_sstep_due();
      if (c)
      {
        u32 cdstart, cdn = scsp_take_cdda(c, &cdstart);
        M68KQueuePushS(M68KQ_EXEC, cycles, c, cdn | ((cdstart >> 2) << 8));
        return;
      }
    }
    M68KQueuePush(M68KQ_EXEC, cycles);
    return;
  }
  M68KCatchUp();
  M68KExecInline(cycles);
  if (UNLIKELY(sstep_on > 0))
  {
    const u32 c = scsp_sstep_due();
    if (c)
      scsp_issue_samples(c, M68KQueueOn());
  }
}

/* The recompiler's line end (YabauseDynarecOneFrameExecC's): the line's last
   deciline, after the owed ones */
void
M68KExecLastDeciline (void)
{
  if (m68k_owed_decilines)
    M68KPayOwed();
  M68KExec(M68KDecilineCycles(m68k_line_cycles[0] * 100 + m68k_line_cycles[1]));
}

static void
M68KPayOwed (void)
{
  const u32 inc = m68k_line_cycles[0] * 100 + m68k_line_cycles[1];
  const s32 base = inc / 1000;   // a chunk is base or base + 1 cycles (71/72)
  u32 i, n = m68k_owed_decilines;
  m68k_owed_decilines = 0;
  if (UNLIKELY(m68k_thread_on < 0))
    M68KThreadDecide();
  if (M68KQueueOn() && base < 0x8000)
  {
    if (UNLIKELY(sstep_on > 0))
    {
      /* the chunks as usual, each entry carrying the samples made after its chunks */
      u32 k = 0, longer = 0, sm = 0, tot = 0;
      while (n--)
      {
        u32 c;
        longer |= (M68KDecilineCycles(inc) - base) << k;
        c = scsp_sstep_due();
        if (UNLIKELY(c > 3))
        {
          /* more than a chunk's two bits hold: the entry ends here, the samples after it */
          k++;
          if (tot)
          {
            u32 cdstart, cdn = scsp_take_cdda(tot, &cdstart);
            M68KQueuePushS(M68KQ_EXECS, (base << 16) | (longer << 4) | k, sm, cdn | ((cdstart >> 2) << 8));
          }
          else
            M68KQueuePush(M68KQ_EXECS, (base << 16) | (longer << 4) | k);
          scsp_issue_samples(c, 1);
          k = longer = sm = tot = 0;
          continue;
        }
        sm |= c << (2 * k);
        tot += c;
        k++;
        if (k == M68K_OWED_MAX || !n)
        {
          if (tot)
          {
            u32 cdstart, cdn = scsp_take_cdda(tot, &cdstart);
            M68KQueuePushS(M68KQ_EXECS, (base << 16) | (longer << 4) | k, sm, cdn | ((cdstart >> 2) << 8));
          }
          else
            M68KQueuePush(M68KQ_EXECS, (base << 16) | (longer << 4) | k);
          k = longer = sm = tot = 0;
        }
      }
      return;
    }
    while (n)
    {
      u32 k = n < M68K_OWED_MAX ? n : M68K_OWED_MAX, longer = 0;
      for (i = 0; i < k; i++)
        longer |= (M68KDecilineCycles(inc) - base) << i;
      M68KQueuePush(M68KQ_EXECS, (base << 16) | (longer << 4) | k);
      n -= k;
    }
    return;
  }
  M68KCatchUp();
  M68K_IDLE_CHAIN(1);
  for (i = 0; i < n; i++)
  {
    M68KExecInline(M68KDecilineCycles(inc));
    if (UNLIKELY(sstep_on > 0))
    {
      const u32 c = scsp_sstep_due();
      if (c)
      {
        /* a sample's interrupt may end the 68K's idle wait: the chain starts again after it */
        M68K_IDLE_CHAIN(0);
        scsp_issue_samples(c, 0);
        M68K_IDLE_CHAIN(1);
      }
    }
  }
  M68K_IDLE_CHAIN(0);
}

/* n samples of the per-sample model (scspnew.c), the first cdn with their CD input from cddabuf
   at start (scsp_take_cdda). With timers, the timers step a sample at a time with them; queued,
   the emulation thread has stepped them. */
static INLINE void
scsp_line_samples (u32 n, u32 cdn, u32 start, u32 rbp, u32 rbl, u32 mvol, int timers)
{
   u32 i;
   for (i = 0; i < n; i++)
   {
      s16 out_l = 0, out_r = 0, cd_l = 0, cd_r = 0;
      if (i < cdn)
      {
         const u8 *buf = &cddabuf.data[(start + i * 4) % sizeof(cddabuf.data)];
         cd_l = (s16)((buf[1] << 8) | buf[0]);
         cd_r = (s16)((buf[3] << 8) | buf[2]);
      }
      if (timers)
         scsp_update_timer(1);
      generate_sample(&new_scsp, rbp, rbl, &out_l, &out_r, mvol, cd_l, cd_r);
      if (new_scsp_outbuf_pos < 900)
      {
         new_scsp_outbuf_l[new_scsp_outbuf_pos] = out_l;
         new_scsp_outbuf_r[new_scsp_outbuf_pos] = out_r;
      }
      new_scsp_outbuf_pos++;
   }
}

/* A line's samples on the emulation thread, with the queue off */
static void new_scsp_run_samples(u32 n, u32 cdn, u32 start)
{
   scsp_line_samples(n, cdn, start, scsp.rbp, scsp.rbl, scsp.mvol, 1);
   scsp_update_monitor();
}

//////////////////////////////////////////////////////////////////////////////

/* Bytes of CD audio received and not yet played (the CD log) */
u32
ScspCddaBuffered (void)
{
   return cdda_out_left;
}

void
ScspReceiveCDDA (const u8 *sector)
{	
   /* The drive (cs2drive.c) delivers a sector as it plays it, on the SCSP's own
      second, so the buffer holds only the frame's rendering and some slack. Past 8
      sectors (a state from an older version, or a frame rendered late) the oldest
      are dropped: a play, a pause or a track change is heard when the drive does it.
      Kept half full (75-112 sectors), as before, every one was heard 1-1.5 s late
      (Waku Waku 7's voices played over its music). */
   if (cdda_out_left > 7 * 2352)
      cdda_out_left = 7 * 2352;

  memcpy(cddabuf.data+cdda_next_in, sector, 2352);
  if (sizeof(cddabuf.data)-cdda_next_in <= 2352)
     cdda_next_in = 0;
  else
     cdda_next_in += 2352;

  cdda_out_left += 2352;

  if (cdda_out_left > sizeof(cddabuf.data))
    {
      SCSPLOG ("WARNING: CDDA buffer overrun\n");
      cdda_out_left = sizeof(cddabuf.data);
    }
}

//////////////////////////////////////////////////////////////////////////////

void new_scsp_update_samples(s32 *bufL, s32 *bufR, int scspsoundlen)
{
   int i;
   for (i = 0; i < new_scsp_outbuf_pos; i++)
   {
      if (i >= scspsoundlen)
         break;

      bufL[i] = new_scsp_outbuf_l[i];
      bufR[i] = new_scsp_outbuf_r[i];
   }

   new_scsp_outbuf_pos = 0;
}

/* Sends the rendered samples the frontend has room for */
static void
ScspOutputAudio (void)
{
  u32 audiosize;
  while (scspsoundoutleft > 0 &&
     (audiosize = YuiAudioSpace()) > 0)
  {
     s32 outstart = (s32)scspsoundgenpos - (s32)scspsoundoutleft;

     if (outstart < 0)
        outstart += scspsoundbufsize;
     if (audiosize > scspsoundoutleft)
        audiosize = scspsoundoutleft;
     if (audiosize > scspsoundbufsize - outstart)
        audiosize = scspsoundbufsize - outstart;

     YuiAudioUpdate(&scspchannel[0].data32[outstart],
        &scspchannel[1].data32[outstart], audiosize);
     scspsoundoutleft -= audiosize;
  }

}

/* End of an emulated frame. With the sound queue, the frame's samples are made by queued work
   and sent here, once the 68K's queue has run and the samples are made. The RAM the DSP no longer writes then goes back to the CPUs, and every
   SQ_TRACK_FRAMES frames the slots whose monitor was read too seldom leave the CPUs' stepping. */
void
ScspFrameEnd (void)
{
  if (m68k_thread_on > 0)
  {
    M68KCatchUp();   // the frame's last line and its samples' handing out are queued
    if (sq_gens)
      ScspQueueDrainTo(__atomic_load_n(&sq_gen_entry, __ATOMIC_ACQUIRE));
    ScspOutputAudio();
    if (scsp_q && scsp_hazard_stale)
    {
      ScspQueueSync();
      scsp_hazard_rebuild();
    }
    if (scsp_q && ++sq_frames >= SQ_TRACK_FRAMES)
    {
      u32 k;
      for (k = 0; k < 32; k++)
        if (scsp_mon_count[k] < SQ_TRACK_READS && sq_check < 2)
          scsp_track &= ~(1u << k);
      memset(scsp_mon_count, 0, sizeof(scsp_mon_count));
      sq_frames = 0;
    }
  }
}

#ifdef YAB_PROFILE
void ScspExecBody(void);
void ScspExec(void) { YAB_PROF_BEGIN(PROF_SCSP); ScspExecBody(); YAB_PROF_END(PROF_SCSP); }
#define ScspExec ScspExecBody
#endif
void
ScspExec ()
#ifdef YAB_PROFILE
#undef ScspExec
#endif
{
  u32 timer_step;
  int pipe;   // the line goes to the thread's first stage

  ScspInternalVars->scsptiming2 +=
    ((scspsoundlen << 16) + scsplines / 2) / scsplines;
  timer_step = ScspInternalVars->scsptiming2 >> 16; // Pass integer part
  ScspInternalVars->scsptiming2 &= 0xFFFF; // Keep fractional part
  ScspInternalVars->scsptiming1++;
  {
     /* The line's timers and samples, after the 68K's owed time. With the sound queue they
        are queued, or with the 68K in step, done here as the first stage does them. The CD
        audio is taken here either way: the CD block paces itself by that buffer. */
     if (scsp_sstep_enabled())
     {
        /* the chunks owed first: they issue the samples placed among them */
        if (m68k_owed_decilines)
           M68KPayOwed();
        if (UNLIKELY(m68k_thread_on < 0))
           M68KThreadDecide();
        pipe = M68KQueueOn();
        if (!pipe)
           M68KCatchUp();
        if (timer_step > sstep_done)
           scsp_issue_samples(timer_step - sstep_done, pipe);
     }
     else
     {
     u32 cdstart, cdn = scsp_take_cdda(timer_step, &cdstart);
     if (UNLIKELY(m68k_thread_on < 0))
        M68KThreadDecide();
     pipe = M68KQueueOn();
     if (pipe)
        M68KQueuePush(M68KQ_TICK, (s32)(timer_step | (cdn << 4) | ((cdstart >> 2) << 8)));
     else
     {
        M68KCatchUp();
        if (scsp_q)
           scsp_front_line(timer_step, cdn, cdstart);
        else
           new_scsp_run_samples(timer_step, cdn, cdstart);
     }
     }
  }

  if (ScspInternalVars->scsptiming1 >= scsplines)
  {
     s32 *bufL, *bufR;

     ScspInternalVars->scsptiming1 -= scsplines;
     ScspInternalVars->scsptiming2 = 0;

     // Update sound buffers
     if (scspsoundgenpos + scspsoundlen > scspsoundbufsize)
        scspsoundgenpos = 0;

     if (scspsoundoutleft + scspsoundlen > scspsoundbufsize)
     {
        u32 overrun = (scspsoundoutleft + scspsoundlen) -
           scspsoundbufsize;
        SCSPLOG("WARNING: Sound buffer overrun, %lu samples\n",
           (long)overrun);
        scspsoundoutleft -= overrun;
     }

     if (scsp_q)
     {
        /* The frame's samples are handed out by queued work, and sent at the frame's end
           (ScspFrameEnd, which waits for them: a slot is free again by then) */
        const u32 g = sq_gens++ % SQ_GENS;
        sq_gen[g].pos = scspsoundgenpos;
        sq_gen[g].len = scspsoundlen;
        if (pipe)
           M68KQueuePush(M68KQ_OUT, (s32)g);
        else
           scsp_front_out(g);
     }
     else
     {
     bufL = (s32 *)&scspchannel[0].data32[scspsoundgenpos];
     bufR = (s32 *)&scspchannel[1].data32[scspsoundgenpos];
     memset(bufL, 0, sizeof(u32) * scspsoundlen);
     memset(bufR, 0, sizeof(u32) * scspsoundlen);
     new_scsp_update_samples(bufL, bufR, scspsoundlen);
     }
     scspsoundgenpos += scspsoundlen;
     scspsoundoutleft += scspsoundlen;
  }

  if (UNLIKELY(sstep_on > 0))
     scsp_sstep_plan();

  if (!scsp_q)
     ScspOutputAudio();

}

/* The first stage's line: the timers, a step a sample, with the monitored slots; then the
   line's samples queued, with the registers they read as they are now. Called with the 68K's
   time before the line paid. */
static void
scsp_front_line (u32 n, u32 cdn, u32 cdstart)
{
   u32 i;
   for (i = 0; i < n; i++)
   {
      scsp_update_timer(1);
      scsp_monitor_step(&scsp_front, scsp_track, &scsp_front_noise);
   }
   scsp_line_entry =
      ScspQueuePush(SQ_LINE, (cdstart >> 2) | (n << 17) | (cdn << 21),
                    scsp.mvol | (scsp.rbl << 4) | (scsp.rbp << 6) | (scsp.mslc << 13) |
                    ((u32)scsp_front_dac18b << 18));
   scsp_lines_queued = 1;
   if ((scsp_track >> scsp.mslc) & 1)
      scsp_monitor_front();
   else
   {
      scsp_mon_entry = scsp_line_entry;
      scsp_mon_valid = 0;
   }
   if (UNLIKELY(sq_check))
      ScspQueueCheck();
}

/* The first stage's frame end: the samples' handing out queued after the frame's last line */
static void
scsp_front_out (u32 g)
{
   __atomic_store_n(&sq_gen_entry, ScspQueuePush(SQ_OUT, 0, g), __ATOMIC_RELEASE);
}

//////////////////////////////////////////////////////////////////////////////

//////////////////////////////////////////////////////////////////////////////

int
SoundSaveState (void ** stream)
{
  M68KCatchUp();
  ScspQueueSync();
  int offset;

  offset = MemStateWriteHeader(stream, "SCSP", 10);

  M68KMusashiIdleSync();

  // The 68K: running, its registers, then the state outside them (both stack
  // pointers, stopped state, interrupt level)
  MemStateWrite((void *)&IsM68KRunning, 1, 1, stream);
  {
    int i;
    u32 temp;
    for (i = 0; i < 8; i++)
      {
        temp = M68KMusashiGetDReg(i);
        MemStateWrite((void *)&temp, 4, 1, stream);
      }
    for (i = 0; i < 8; i++)
      {
        temp = M68KMusashiGetAReg(i);
        MemStateWrite((void *)&temp, 4, 1, stream);
      }
    temp = M68KMusashiGetSR();
    MemStateWrite((void *)&temp, 4, 1, stream);
    temp = M68KMusashiGetPC();
    MemStateWrite((void *)&temp, 4, 1, stream);
  }
  {
    u32 extra[4] = { 0, 0, 0, 0 };
    M68KMusashiGetExtraState(extra);
    MemStateWrite((void *)extra, 4, 4, stream);
  }

  // The registers and sound RAM (the samples' side's: with nothing queued, it
  // is the CPUs' too, and holds what the DSP wrote)
  MemStateWrite((void *)scsp_reg, 0x1000, 1, stream);
  MemStateWrite((void *)SoundRam, 0x80000, 1, stream);

  // The chip's own state: its common part, the 32 slots as the per-sample
  // model runs them, the effect DSP (program, coefficients, working state)
  // and DAC18B. The structs hold no pointers.
  MemStateWrite((void *)&scsp.mem4b, 4, 1, stream);
  MemStateWrite((void *)&scsp.mvol, 4, 1, stream);
  MemStateWrite((void *)&scsp.rbl, 4, 1, stream);
  MemStateWrite((void *)&scsp.rbp, 4, 1, stream);
  MemStateWrite((void *)&scsp.mslc, 4, 1, stream);
  MemStateWrite((void *)&scsp.dmea, 4, 1, stream);
  MemStateWrite((void *)&scsp.drga, 4, 1, stream);
  MemStateWrite((void *)&scsp.dmfl, 4, 1, stream);
  MemStateWrite((void *)&scsp.dmlen, 4, 1, stream);
  MemStateWrite((void *)scsp.midinbuf, 1, 4, stream);
  MemStateWrite((void *)scsp.midoutbuf, 1, 4, stream);
  MemStateWrite((void *)&scsp.midincnt, 1, 1, stream);
  MemStateWrite((void *)&scsp.midoutcnt, 1, 1, stream);
  MemStateWrite((void *)&scsp.midflag, 1, 1, stream);
  MemStateWrite((void *)&scsp.timacnt, 4, 1, stream);
  MemStateWrite((void *)&scsp.timasd, 4, 1, stream);
  MemStateWrite((void *)&scsp.timbcnt, 4, 1, stream);
  MemStateWrite((void *)&scsp.timbsd, 4, 1, stream);
  MemStateWrite((void *)&scsp.timccnt, 4, 1, stream);
  MemStateWrite((void *)&scsp.timcsd, 4, 1, stream);
  MemStateWrite((void *)&scsp.scieb, 4, 1, stream);
  MemStateWrite((void *)&scsp.scipd, 4, 1, stream);
  MemStateWrite((void *)&scsp.scilv0, 4, 1, stream);
  MemStateWrite((void *)&scsp.scilv1, 4, 1, stream);
  MemStateWrite((void *)&scsp.scilv2, 4, 1, stream);
  MemStateWrite((void *)&scsp.mcieb, 4, 1, stream);
  MemStateWrite((void *)&scsp.mcipd, 4, 1, stream);
  MemStateWrite((void *)&new_scsp, sizeof(new_scsp), 1, stream);
  MemStateWrite((void *)&scsp_dsp, sizeof(scsp_dsp), 1, stream);
  MemStateWrite((void *)&scsp_front_dac18b, sizeof(scsp_front_dac18b), 1, stream);

  // CD audio the CD block has already delivered but that hasn't been played
  // yet (without it the music skips ahead after a load); the whole buffer, so
  // the state's size stays the same
  MemStateWrite((void *)&cdda_next_in, 4, 1, stream);
  MemStateWrite((void *)&cdda_out_left, 4, 1, stream);
  MemStateWrite((void *)cddabuf.data, sizeof(cddabuf.data), 1, stream);
  MemStateWrite((void *)&scsp.midoutbits, 1, 1, stream);   /* version 8 */
  MemStateWrite((void *)&scsp.midoutdiv, 1, 1, stream);
  /* version 9: whether the sound side has interrupted the main CPUs, which decides whether the
     68K runs in step or queued (M68KQueueOn) */
  MemStateWrite((void *)&m68k_mint_seen, sizeof(m68k_mint_seen), 1, stream);
  /* version 10: where the sound side is in its frame (lines and the sample fraction) and the
     frame's samples made so far, so a state loaded into a fresh core hands out the same samples
     at the same frames as the run that saved it; and the 68K's carried cycles (the main loop's
     fraction of a cycle, the cycles its last run went past its share) */
  {
    s32 pos = new_scsp_outbuf_pos;
    MemStateWrite((void *)&saved_m68k_cycles, 4, 1, stream);
    MemStateWrite((void *)&savedcycles, 4, 1, stream);
    MemStateWrite((void *)&ScspInternalVars->scsptiming1, 4, 1, stream);
    MemStateWrite((void *)&ScspInternalVars->scsptiming2, 4, 1, stream);
    MemStateWrite((void *)&pos, 4, 1, stream);
    MemStateWrite((void *)new_scsp_outbuf_l, sizeof(new_scsp_outbuf_l), 1, stream);
    MemStateWrite((void *)new_scsp_outbuf_r, sizeof(new_scsp_outbuf_r), 1, stream);
  }

  return MemStateFinishHeader(stream, offset);
}

//////////////////////////////////////////////////////////////////////////////

int
SoundLoadState (const void * stream, int version, int size)
{
  M68KCatchUp();
  ScspQueueSync();

  /* new_scsp and the DSP are saved whole: another layout can't be read. 8 is
     7 with the MIDI output's sender at the end, 9 is 8 with m68k_mint_seen, 10 is 9 with the
     sound frame's position and samples. */
  if (version < 7 || version > 10)
    return -1;

  MemStateRead((void *)&IsM68KRunning, 1, 1, stream);
  {
    // SR is set as saved, with no interrupt check and no stack swap
    // (m68k_set_reg); the other stack pointer comes with the extra state below
    int i;
    u32 dreg[8], areg[8], sr, pc;
    MemStateRead((void *)dreg, 4, 8, stream);
    MemStateRead((void *)areg, 4, 8, stream);
    MemStateRead((void *)&sr, 4, 1, stream);
    MemStateRead((void *)&pc, 4, 1, stream);
    M68KMusashiSetSR(sr);
    for (i = 0; i < 8; i++)
      M68KMusashiSetDReg(i, dreg[i]);
    for (i = 0; i < 8; i++)
      M68KMusashiSetAReg(i, areg[i]);
    M68KMusashiSetPC(pc);
  }
  {
    u32 extra[4] = { 0, 0, 0, 0 };
    MemStateRead((void *)extra, 4, 4, stream);
    M68KMusashiSetExtraState(extra);
  }

  MemStateRead((void *)scsp_reg, 0x1000, 1, stream);
  MemStateRead((void *)SoundRam, 0x80000, 1, stream);

  MemStateRead((void *)&scsp.mem4b, 4, 1, stream);
  MemStateRead((void *)&scsp.mvol, 4, 1, stream);
  MemStateRead((void *)&scsp.rbl, 4, 1, stream);
  MemStateRead((void *)&scsp.rbp, 4, 1, stream);
  MemStateRead((void *)&scsp.mslc, 4, 1, stream);
  MemStateRead((void *)&scsp.dmea, 4, 1, stream);
  MemStateRead((void *)&scsp.drga, 4, 1, stream);
  MemStateRead((void *)&scsp.dmfl, 4, 1, stream);
  MemStateRead((void *)&scsp.dmlen, 4, 1, stream);
  MemStateRead((void *)scsp.midinbuf, 1, 4, stream);
  MemStateRead((void *)scsp.midoutbuf, 1, 4, stream);
  MemStateRead((void *)&scsp.midincnt, 1, 1, stream);
  MemStateRead((void *)&scsp.midoutcnt, 1, 1, stream);
  MemStateRead((void *)&scsp.midflag, 1, 1, stream);
  MemStateRead((void *)&scsp.timacnt, 4, 1, stream);
  MemStateRead((void *)&scsp.timasd, 4, 1, stream);
  MemStateRead((void *)&scsp.timbcnt, 4, 1, stream);
  MemStateRead((void *)&scsp.timbsd, 4, 1, stream);
  MemStateRead((void *)&scsp.timccnt, 4, 1, stream);
  MemStateRead((void *)&scsp.timcsd, 4, 1, stream);
  MemStateRead((void *)&scsp.scieb, 4, 1, stream);
  MemStateRead((void *)&scsp.scipd, 4, 1, stream);
  MemStateRead((void *)&scsp.scilv0, 4, 1, stream);
  MemStateRead((void *)&scsp.scilv1, 4, 1, stream);
  MemStateRead((void *)&scsp.scilv2, 4, 1, stream);
  MemStateRead((void *)&scsp.mcieb, 4, 1, stream);
  MemStateRead((void *)&scsp.mcipd, 4, 1, stream);
  MemStateRead((void *)&new_scsp, sizeof(new_scsp), 1, stream);
  MemStateRead((void *)&scsp_dsp, sizeof(scsp_dsp), 1, stream);
  /* the DSP registers' widths, as every write leaves them (the DSP recompiler relies on them):
     COEF and FRC 13 bits, TEMP and MEMS 24, INPUTS a 24-bit value */
  {
    int k;
    for (k = 0; k < 64; k++)
      scsp_dsp.coef[k] &= 0x1FFF;
    for (k = 0; k < 128; k++)
      scsp_dsp.temp[k] &= 0xFFFFFF;
    for (k = 0; k < 32; k++)
      scsp_dsp.mems[k] &= 0xFFFFFF;
    scsp_dsp.frc_reg &= 0x1FFF;
    scsp_dsp.inputs = (s32)((u32)scsp_dsp.inputs << 8) >> 8;
  }
  MemStateRead((void *)&scsp_dac18b, sizeof(scsp_dac18b), 1, stream);
  scsp_front_dac18b = scsp_dac18b;
  // The DSP's program is decoded (and recompiled) again from the loaded one
  scsp_dsp_program_changed();

  MemStateRead((void *)&cdda_next_in, 4, 1, stream);
  MemStateRead((void *)&cdda_out_left, 4, 1, stream);
  MemStateRead((void *)cddabuf.data, sizeof(cddabuf.data), 1, stream);
  scsp.midoutbits = scsp.midoutdiv = 0;
  if (version >= 8)
  {
    MemStateRead((void *)&scsp.midoutbits, 1, 1, stream);
    MemStateRead((void *)&scsp.midoutdiv, 1, 1, stream);
  }
  /* An older state doesn't say: a game that enabled the main CPUs' sound interrupt is taken to
     have raised one */
  if (version >= 9)
    MemStateRead((void *)&m68k_mint_seen, sizeof(m68k_mint_seen), 1, stream);
  else
    m68k_mint_seen = scsp.mcieb != 0;
  /* An older state starts a new sound frame here: the samples a frame then hands out move by up
     to a frame from the saved run's */
  if (version >= 10)
  {
    s32 pos;
    MemStateRead((void *)&saved_m68k_cycles, 4, 1, stream);
    MemStateRead((void *)&savedcycles, 4, 1, stream);
    MemStateRead((void *)&ScspInternalVars->scsptiming1, 4, 1, stream);
    MemStateRead((void *)&ScspInternalVars->scsptiming2, 4, 1, stream);
    MemStateRead((void *)&pos, 4, 1, stream);
    MemStateRead((void *)new_scsp_outbuf_l, sizeof(new_scsp_outbuf_l), 1, stream);
    MemStateRead((void *)new_scsp_outbuf_r, sizeof(new_scsp_outbuf_r), 1, stream);
    if (ScspInternalVars->scsptiming1 >= scsplines)
      ScspInternalVars->scsptiming1 = 0;
    ScspInternalVars->scsptiming2 &= 0xFFFF;
    new_scsp_outbuf_pos = pos < 0 ? 0 : pos > 900 ? 900 : pos;
  }
  else
  {
    ScspInternalVars->scsptiming1 = 0;
    ScspInternalVars->scsptiming2 = 0;
    new_scsp_outbuf_pos = 0;
    saved_m68k_cycles = 0;
    savedcycles = 0;
  }
  if (cdda_next_in >= sizeof(cddabuf.data) || cdda_out_left > sizeof(cddabuf.data))
    cdda_next_in = cdda_out_left = 0;
  /* A state saved with more buffered plays on from its newest 6 sectors, as
     ScspReceiveCDDA keeps it */
  if (cdda_out_left > 6 * 2352)
    cdda_out_left = 6 * 2352;

  if (scsp_q)
  {
    memcpy(scsp_cpu_ram_own, SoundRam, 0x80000);
    scsp_hazard = 0;
    scsp_queue_resync();
  }

  /* A state is saved at a frame's end: one chunk has run since the last line's samples, and
     those placed after it are in the state */
  if (scsp_sstep_enabled())
  {
    scsp_sstep_plan();
    sstep_chunk = 1;
    while (sstep_done < sstep_n && sstep_at[sstep_done] == 0)
      sstep_done++;
  }

  return size;
}

//////////////////////////////////////////////////////////////////////////////
