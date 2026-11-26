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
#include "m68kcore.h"
#include "scu.h"
#include "yabause.h"
#include "scsp.h"
#include "threads.h"
#ifdef HAVE_MUSASHI
#include "m68kmusashi.h"
#endif
#include "scspdsp.h"
#if 0
#include "windows/aviout.h"
#endif

# define WRITE_THROUGH(var)  /*nothing*/
# define FLUSH_SCSP()  /*nothing*/

/* DAC18B (register 0x400 bit 8): the output two bits up, as Mednafen's */
int scsp_dac18b = 0;
/* The sound model: per sample (scspnew.c, YabaSanshiro's brought to Mednafen's) */
#include "scspnew.h"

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
  u8 midflag2;          // midi flag 2 (here only for alignement)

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

static int scsp_mute_flags = 0;
static int scsp_volume = 100;

////////////////////////////////////////////////////////////////
// Misc



////////////////////////////////////////////////////////////////
// Interrupts

/* Set while queued sound work runs (see "Sound CPU pipeline"): an
   interrupt it raises for the main CPUs waits until the emulation thread
   next drains the queue */
static __thread int m68k_job_defer;
static volatile int m68k_pending_mint;

static volatile u32 m68kq_head, m68kq_tail; // next entry to queue / to run
static void M68KQueueDrain (void);
static void M68KThreadStop (void);

/* The 68K chunks the recompiler's frame loop owes: one per deciline since the
   68K last ran (linkage_arm.s counts them in m68k_owed_decilines; their
   lengths follow from the 68K's cycles a line, m68k_line_cycles = cycles and
   hundredths, set at each frame's start, in the order they were owed, so they
   are the same as when they were worked out at each deciline, without a call
   from the recompiler's loop for each). They run, still one Musashi call each (a
   merged call is not the same: an interrupt's cycles are charged at the end of
   the call), before anything touches sound RAM, the SCSP or the 68K
   (M68KJobWait; M68KQueuePush of other work) and before the line's last chunk
   (M68KExec): the same as running the 68K after every deciline, as the
   interpreter's loop does, at one queue entry a line instead of ten. They run
   one right after the other, so once one is an idle skip the rest are too
   (M68KMusashiIdleChain). */
#ifdef HAVE_MUSASHI
#define M68K_IDLE_CHAIN(on) M68KMusashiIdleChain(on)
#else
#define M68K_IDLE_CHAIN(on)
#endif
#define M68K_OWED_MAX 10
u32 m68k_owed_decilines;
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

/* Called by everything on the emulation thread that touches sound RAM, the
   SCSP or the 68K */
static INLINE void
M68KJobWait (void)
{
  if (UNLIKELY(m68k_owed_decilines))
    M68KPayOwed();
  if (UNLIKELY(m68kq_head != __atomic_load_n(&m68kq_tail, __ATOMIC_ACQUIRE) ||
               __atomic_load_n(&m68k_pending_mint, __ATOMIC_ACQUIRE)))
    M68KQueueDrain();
}

static INLINE void
scsp_trigger_main_interrupt (u32 id)
{
  SCSPLOG ("scsp main interrupt accepted %.4X\n", id);
  if (m68k_job_defer)
  {
    __atomic_store_n(&m68k_pending_mint, 1, __ATOMIC_RELEASE);
    return;
  }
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
//  if (scsp.mcipd & id) return;
//  if (id != 0x400) SCSPLOG("scsp main interrupt %.4X\n", id);

  scsp.mcipd |= id;
  WRITE_THROUGH (scsp.mcipd);

  if (scsp.mcieb & id)
    scsp_trigger_main_interrupt (id);
}

static void
scsp_sound_interrupt (u32 id)
{
//  if (scsp.scipd & id) return;

//  SCSPLOG ("scsp sound interrupt %.4X\n", id);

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

  SCSPLOG ("scsp dma: ram %05lx %s reg %03lx, %lu words%s\n", mem, to_ram ? "<-" : "->",
           reg, len, gate ? " (zeros)" : "");
  while (len--)
    {
      if (to_ram)
        {
          u16 v = gate ? 0 : scsp_r_w (reg);
          if (mem < 0x80000)
            T2WriteWord (scsp.scsp_ram, mem, v);
        }
      else
        scsp_w_w (reg, gate ? 0 : (mem < 0x80000 ? T2ReadWord (scsp.scsp_ram, mem) : 0));
      reg = (reg + 2) & 0xFFE;
      mem = (mem + 2) & 0xFFFFE;
    }

  scsp_ccr[0x16 ^ 3] &= 0xE0;

  scsp_sound_interrupt (0x10);
  scsp_main_interrupt (0x10);
}

////////////////////////////////////////////////////////////////
// SCSP Access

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
      scsp_dac18b = d & 0x1;
      if (scsp.mem4b)
        {
          M68K->SetFetch(0x000000, 0x080000, (pointer)SoundRam);
        }
      else
        {
          M68K->SetFetch(0x000000, 0x040000, (pointer)SoundRam);
          M68K->SetFetch(0x040000, 0x080000, (pointer)SoundRam);
          M68K->SetFetch(0x080000, 0x0C0000, (pointer)SoundRam);
          M68K->SetFetch(0x0C0000, 0x100000, (pointer)SoundRam);
        }
      return;

    case 0x01: // VER/MVOL
      scsp.mvol = d & 0xF;
      return;

    case 0x02: // RBL(high bit)
      scsp.rbl = (scsp.rbl & 1) + ((d & 1) << 1);
      return;

    case 0x03: // RBL(low bit)/RBP
      scsp.rbl = (scsp.rbl & 2) + ((d >> 7) & 1);
      scsp.rbp = (d & 0x7F);
      return;

    case 0x07: // MOBUF
      scsp_midi_out_send(d);
      return;

    case 0x08: // MSLC
      scsp.mslc = (d >> 3) & 0x1F;
      scsp_update_monitor ();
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
      scsp_dac18b = (d >> 8) & 0x1;
      scsp.mvol = d & 0xF;
      if (scsp.mem4b)
        {
          M68K->SetFetch(0x000000, 0x080000, (pointer)SoundRam);
        }
      else
        {
          M68K->SetFetch(0x000000, 0x040000, (pointer)SoundRam);
          M68K->SetFetch(0x040000, 0x080000, (pointer)SoundRam);
          M68K->SetFetch(0x080000, 0x0C0000, (pointer)SoundRam);
          M68K->SetFetch(0x0C0000, 0x100000, (pointer)SoundRam);
        }
      return;

    case 0x02: // RBL/RBP
      scsp.rbl = (d >> 7) & 3;

      scsp.rbp = (d & 0x7F);

      return;

    case 0x06: // MOBUF
      scsp_midi_out_send(d & 0xFF);
      return;

    case 0x08: // MSLC
      scsp.mslc = (d >> 11) & 0x1F;
      scsp_update_monitor();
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

    case 0x07: // MOBUF
      return scsp_midi_out_read();

    case 0x08: // CA(highest 3 bits)
      return (scsp.ca >> 8);

    case 0x09: // CA(lowest bit)/SGC/EG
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

    case 0x06: // MOBUF
      return scsp_midi_out_read();

    case 0x08: // CA/SGC/EG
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
   scsp.eg = new_scsp.slots[scsp.mslc].state.attenuation >> 5;
}

void
scsp_update_timer (u32 len)
{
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
scsp_midi_in_send (u8 data)
{
  if (scsp.midflag & SCSP_MIDI_IN_EMP)
    {
      scsp_sound_interrupt(0x8);
      scsp_main_interrupt(0x8);
    }

  scsp.midflag &= ~SCSP_MIDI_IN_EMP;

  if (scsp.midincnt > 3)
    {
      scsp.midflag |= SCSP_MIDI_IN_OVF;
      return;
    }

  scsp.midinbuf[scsp.midincnt++] = data;

  if (scsp.midincnt > 3) scsp.midflag |= SCSP_MIDI_IN_FUL;
}

void
scsp_midi_out_send (u8 data)
{
  scsp.midflag &= ~SCSP_MIDI_OUT_EMP;

  if (scsp.midoutcnt > 3) return;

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

u8
scsp_midi_out_read (void)
{
  u8 data;

  scsp.midflag &= ~SCSP_MIDI_OUT_FUL;

  if (scsp.midoutcnt > 0)
    {
      if (scsp.midoutcnt == 1)
        {
          scsp.midflag |= SCSP_MIDI_OUT_EMP;
          scsp_sound_interrupt(0x200);
          scsp_main_interrupt(0x200);
        }

      data = scsp.midoutbuf[0];

      switch (--scsp.midoutcnt & 3)
        {
        case 1:
          scsp.midoutbuf[0] = scsp.midoutbuf[1];
          break;

        case 2:
          scsp.midoutbuf[0] = scsp.midoutbuf[1];
          scsp.midoutbuf[1] = scsp.midoutbuf[2];
          break;

        case 3:
          scsp.midoutbuf[0] = scsp.midoutbuf[1];
          scsp.midoutbuf[1] = scsp.midoutbuf[2];
          scsp.midoutbuf[2] = scsp.midoutbuf[3];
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

void FASTCALL
scsp_w_b (u32 a, u8 d)
{
  a &= 0xFFF;

  if (a < 0x400)
    {
      scsp_slot_write_byte(&new_scsp, a, d);
      FLUSH_SCSP ();
      return;
    }
  else if (a < 0x600)
    {
      if (a < 0x440)
        {
          scsp_set_b (a, d);
          FLUSH_SCSP ();
          return;
        }
    }
  else if (a < 0x700)
    {

    }
  else if (a < 0xee4)
    {
      // the DSP's registers: merged into the word (they live in the DSP's
      // state, which only the word path updates)
      u16 w = scsp_r_w (a & ~1);
      w = (a & 1) ? ((w & 0xFF00) | d) : ((w & 0x00FF) | (d << 8));
      scsp_w_w (a & ~1, w);
      return;
    }

  SCSPLOG("WARNING: scsp w_b to %08lx w/ %02x\n", a, d);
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
      scsp_slot_write_word(&new_scsp, a, d);
      FLUSH_SCSP ();
      return;
    }
  else if (a < 0x600)
    {
      if (a < 0x440)
        {
          scsp_set_w (a, d);
          FLUSH_SCSP ();
          return;
        }
    }
  else if (a < 0x700)
    {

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

  SCSPLOG ("WARNING: scsp w_w to %08lx w/ %04x\n", a, d);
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
      scsp_slot_write_word(&new_scsp, a + 0, d >> 16);
      scsp_slot_write_word(&new_scsp, a + 2, d & 0xffff);
      FLUSH_SCSP ();
      return;
    }
  else if (a < 0x600)
    {
      if (a < 0x440)
        {
          scsp_set_w (a + 0, d >> 16);
          scsp_set_w (a + 2, d & 0xFFFF);
          FLUSH_SCSP ();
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

  SCSPLOG ("WARNING: scsp w_d to %08lx w/ %08lx\n", a, d);
}

////////////////////////////////////////////////////////////////

u8 FASTCALL
scsp_r_b (u32 a)
{
  a &= 0xFFF;

  if (a < 0x400)
    {
      return scsp_slot_read_byte(&new_scsp, a);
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

  SCSPLOG("WARNING: scsp r_b to %08lx\n", a);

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
      return scsp_slot_read_word(&new_scsp, a);
    }
  else if (a < 0x600)
    {
      if (a < 0x440) return scsp_get_w (a);
    }
  else if (a < 0x700)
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
  else if (a < 0xee4)
    {

    }

  SCSPLOG ("WARNING: scsp r_w to %08lx\n", a);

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
      return (scsp_slot_read_word(&new_scsp, a + 0) << 16) | scsp_slot_read_word(&new_scsp, a + 2);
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

  SCSPLOG("WARNING: scsp r_d to %08lx\n", a);

  return 0;
}

////////////////////////////////////////////////////////////////
// Interface

void
scsp_shutdown (void)
{

}

void
scsp_reset (void)
{
  memset(scsp_reg, 0, 0x1000);

  scsp.mem4b     = 0;
  scsp_dac18b    = 0;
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
  scsp.midflag2  = 0;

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
  scsp_shutdown ();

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
                   M68K && M68K->GetPC ? (unsigned)M68K->GetPC() : 0, M68K && M68K->GetSR ? (unsigned)M68K->GetSR() : 0);
}
ScspInternal *ScspInternalVars;
static SoundInterface_struct *SNDCore = NULL;
extern SoundInterface_struct *SNDCoreList[];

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
static s32 FASTCALL (*m68kexecptr)(s32 cycles);  // M68K->Exec or M68KExecBP
static s32 savedcycles;  // Cycles left over from the last M68KExec() call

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
    return T2ReadByte(SoundRam, adr);
  else if (adr < 0x100000)
    return 0;
  else
    return scsp_r_b(adr);
}

//////////////////////////////////////////////////////////////////////////////

static void FASTCALL
c68k_byte_write (const u32 adr, u32 data)
{
  if (adr < 0x80000)
    T2WriteByte(SoundRam, adr, data);
  else if (adr >= 0x100000)
    scsp_w_b(adr, data);
}

//////////////////////////////////////////////////////////////////////////////

/* exported to m68kd.c */
u32 FASTCALL
c68k_word_read (const u32 adr)
{
  if (adr < 0x80000)
    return T2ReadWord(SoundRam, adr);
  else if (adr < 0x100000)
    return 0;
  else
    return scsp_r_w(adr);
}

//////////////////////////////////////////////////////////////////////////////

static void FASTCALL
c68k_word_write (const u32 adr, u32 data)
{
  if (adr < 0x80000)
    T2WriteWord (SoundRam, adr, data);
  else if (adr >= 0x100000)
    scsp_w_w (adr, data);
}

//////////////////////////////////////////////////////////////////////////////

static void
c68k_interrupt_handler (u32 level)
{
  // send interrupt to 68k
  M68K->SetIRQ ((s32)level);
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

  return T2ReadByte (SoundRam, addr);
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

  T2WriteByte (SoundRam, addr, val);
  M68K->WriteNotify (addr, 1);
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

  return T2ReadWord (SoundRam, addr);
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

  T2WriteWord (SoundRam, addr, val);
  M68K->WriteNotify (addr, 2);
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

  return T2ReadLong (SoundRam, addr);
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

  T2WriteLong (SoundRam, addr, val);
  M68K->WriteNotify (addr, 4);
}

//////////////////////////////////////////////////////////////////////////////

/* An SH-2 read of the sound chip's area (sound RAM and registers) waits on
   the slow B-bus: 24 cycles per 16-bit access, as Beetle (Kronos charges 50).
   Without it the SH-2 polled sound RAM about 3 times too fast, and a game's
   bounded wait for its sound driver ran out: Daytona USA polls for a
   handshake at most 100000 times and gave up before the 68K answered, so no
   sound effects played. The DMA controller's transfers are not charged to the
   CPU. The recompiler keeps its cycle counter in a host register, so there the
   wait goes to yab_bus_wait and the next CPU switch charges it
   (DynarecFRTExec). */
#define SCSP_SH2_READ_WAIT 24
#ifdef SH2_DYNAREC
#include "sh2_dynarec/sh2_dynarec.h"
extern u32 yab_bus_wait[2];
#endif

static INLINE void
Sh2ScspBusWait (SH2_struct *sh, u32 cycles)
{
  if (sh2_dmac_active)
    return;
#ifdef SH2_DYNAREC
  if (SH2Core->id == SH2CORE_DYNAREC)
  {
    yab_bus_wait[sh != MSH2] += cycles;
    return;
  }
#endif
  sh->cycles += cycles;
}

//////////////////////////////////////////////////////////////////////////////

u8 FASTCALL
Sh2ScspReadByte(SH2_struct *sh, u32 addr)
{
   M68KJobWait();
   Sh2ScspBusWait(sh, SCSP_SH2_READ_WAIT);
   return ScspReadByte(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
Sh2ScspWriteByte(SH2_struct *sh, u32 addr, u8 val)
{
   M68KJobWait();
   ScspWriteByte(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL
Sh2ScspReadWord(SH2_struct *sh, u32 addr)
{
   M68KJobWait();
   Sh2ScspBusWait(sh, SCSP_SH2_READ_WAIT);
   return ScspReadWord(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
Sh2ScspWriteWord(SH2_struct *sh, u32 addr, u16 val)
{
   M68KJobWait();
   ScspWriteWord(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL
Sh2ScspReadLong(SH2_struct *sh, u32 addr)
{
   M68KJobWait();
   Sh2ScspBusWait(sh, 2 * SCSP_SH2_READ_WAIT);
   return ScspReadLong(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
Sh2ScspWriteLong(SH2_struct *sh, u32 addr, u32 val)
{
   M68KJobWait();
   ScspWriteLong(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u8 FASTCALL
Sh2SoundRamReadByte(SH2_struct *sh, u32 addr)
{
   M68KJobWait();
   Sh2ScspBusWait(sh, SCSP_SH2_READ_WAIT);
   return SoundRamReadByte(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
Sh2SoundRamWriteByte(SH2_struct *sh, u32 addr, u8 val)
{
   M68KJobWait();
   SoundRamWriteByte(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL
Sh2SoundRamReadWord(SH2_struct *sh, u32 addr)
{
   M68KJobWait();
   Sh2ScspBusWait(sh, SCSP_SH2_READ_WAIT);
   return SoundRamReadWord(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
Sh2SoundRamWriteWord(SH2_struct *sh, u32 addr, u16 val)
{
   M68KJobWait();
   SoundRamWriteWord(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL
Sh2SoundRamReadLong(SH2_struct *sh, u32 addr)
{
   M68KJobWait();
   Sh2ScspBusWait(sh, 2 * SCSP_SH2_READ_WAIT);
   return SoundRamReadLong(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL
Sh2SoundRamWriteLong(SH2_struct *sh, u32 addr, u32 val)
{
   M68KJobWait();
   SoundRamWriteLong(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

int
ScspInit (int coreid)
{
  int i;

  if ((SoundRam = T2MemoryInit (0x80000)) == NULL)
    return -1;

  if ((ScspInternalVars = (ScspInternal *)calloc(1, sizeof(ScspInternal))) == NULL)
    return -1;

  if (M68K->Init () != 0)
    return -1;

  M68K->SetReadB ((M68K_READ *)c68k_byte_read);
  M68K->SetReadW ((M68K_READ *)c68k_word_read);
  M68K->SetWriteB ((M68K_WRITE *)c68k_byte_write);
  M68K->SetWriteW ((M68K_WRITE *)c68k_word_write);

  M68K->SetFetch (0x000000, 0x040000, (pointer)SoundRam);
  M68K->SetFetch (0x040000, 0x080000, (pointer)SoundRam);
  M68K->SetFetch (0x080000, 0x0C0000, (pointer)SoundRam);
  M68K->SetFetch (0x0C0000, 0x100000, (pointer)SoundRam);

  IsM68KRunning = 0;

  scsp_init (SoundRam, &c68k_interrupt_handler, &scu_interrupt_handler);
  ScspInternalVars->scsptiming1 = 0;
  ScspInternalVars->scsptiming2 = 0;

  for (i = 0; i < MAX_BREAKPOINTS; i++)
    ScspInternalVars->codebreakpoint[i].addr = 0xFFFFFFFF;
  ScspInternalVars->numcodebreakpoints = 0;
  ScspInternalVars->BreakpointCallBack = NULL;
  ScspInternalVars->inbreakpoint = 0;

  m68kexecptr = M68K->Exec;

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

  return ScspChangeSoundCore (coreid);
}

//////////////////////////////////////////////////////////////////////////////

int
ScspChangeSoundCore (int coreid)
{
  int i;

  // Make sure the old core is freed
  if (SNDCore)
    SNDCore->DeInit();

  // So which core do we want?
  if (coreid == SNDCORE_DEFAULT)
    coreid = 0; // Assume we want the first one

  // Go through core list and find the id
  for (i = 0; SNDCoreList[i] != NULL; i++)
    {
      if (SNDCoreList[i]->id == coreid)
        {
          // Set to current core
          SNDCore = SNDCoreList[i];
          break;
        }
    }

  if (SNDCore == NULL)
    {
      SNDCore = &SNDDummy;
      return -1;
    }

  if (SNDCore->Init () == -1)
    {
      // Since it failed, instead of it being fatal, we'll just use the dummy
      // core instead

      // This might be helpful though.
      YabSetError (YAB_ERR_CANNOTINIT, (void *)SNDCore->Name);

      SNDCore = &SNDDummy;
    }

  if (SNDCore)
    {
      if (scsp_mute_flags) SNDCore->MuteAudio();
      else SNDCore->UnMuteAudio();
      SNDCore->SetVolume(scsp_volume);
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

  if (SNDCore)
    SNDCore->DeInit();
  SNDCore = NULL;

  scsp_shutdown();

  if (SoundRam)
    T2MemoryDeInit (SoundRam);
  SoundRam = NULL;
}

//////////////////////////////////////////////////////////////////////////////

void
M68KStart (void)
{
  M68KJobWait();
  M68K->Reset ();
  savedcycles = 0;
  IsM68KRunning = 1;
}

//////////////////////////////////////////////////////////////////////////////

void
M68KStop (void)
{
  M68KJobWait();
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
  M68KJobWait();
  scsp_reset();
}

//////////////////////////////////////////////////////////////////////////////

int
ScspChangeVideoFormat (int type)
{
  M68KJobWait();
  scspsoundlen = 44100 / (type ? 50 : 60);
  scsplines = type ? 313 : 263;
  scspsoundbufsize = scspsoundlen * scspsoundbufs;

  if (scsp_alloc_bufs () < 0)
    return -1;
  /* the positions pointed into the old buffers */
  scspsoundgenpos = 0;
  scspsoundoutleft = 0;

  SNDCore->ChangeVideoFormat (type ? 50 : 60);

  return 0;
}

//////////////////////////////////////////////////////////////////////////////

/* Process breakpoints in a separate function to avoid unnecessary register
 * spillage on the fast path (and to avoid too much block nesting) */
#ifdef __GNUC__
__attribute__((noinline))
#endif
static s32 FASTCALL M68KExecBP (s32 cycles);

static void
M68KExecInline (s32 cycles)
{
  s32 newcycles = savedcycles - cycles;
  if (LIKELY(IsM68KRunning))
    {
      if (LIKELY(newcycles < 0))
        {
          s32 cyclestoexec = -newcycles;
          newcycles += (*m68kexecptr)(cyclestoexec);
        }
      savedcycles = newcycles;
    }
}

//////////////////////////////////////////////////////////////////////////////
// Sound CPU pipeline (core option "Sound CPU on Second Core")
//
// At the end of every line the main loop runs the SCSP (timers, and once a
// frame the rendering of the frame's samples) and then the 68K for that
// line. With the pipeline this work is queued instead, and a second thread
// works through the queue on the other core while the SH-2s go on, up to the
// queue's length behind. The 68K and the SCSP only exchange data with the
// rest of the machine through sound RAM and the SCSP registers, so the
// emulation thread drains the queue (doing what the thread hasn't, itself)
// before anything that touches them: the SH-2 and SCU DMA sound handlers,
// state saves, resets, starts and stops. The CD audio the rendering mixes is
// taken off the CD buffer on the emulation thread at the same point as
// before (the CD block paces itself by that buffer), and the rendered samples
// go to the frontend at the end of the frame (ScspFrameEnd). Everything thus
// sees the same values in the same order as without the pipeline. The
// exception is an interrupt for the main CPUs raised by queued work (SCSP
// timers or 68K writes to MCIPD; no game tested so far enables them): it is
// delivered at the next drain, and the pipeline then turns itself off for
// the session. YAB_M68K_THREAD=0/1 overrides the option (tests).

enum { M68KQ_EXEC, M68KQ_EXECS,
       M68KQ_NEWGEN,   /* a line of the per-sample model: count | CD count << 4 | CD start / 4 << 8 */
       M68KQ_NEWOUT }; /* the frame's samples of the per-sample model (arg = slot of m68kq_gen) */
static void new_scsp_run_samples(u32 n, u32 cdn, u32 start);
void new_scsp_update_samples(s32 *bufL, s32 *bufR, int scspsoundlen);
/* the frame's samples handed out, queued (M68KQ_NEWOUT, arg = slot) */
#define M68KQ_GENS 8
static struct { u32 pos, len; } m68kq_gen[M68KQ_GENS];
static u32 m68kq_gens;                    // GEN entries queued so far
static u32 m68kq_gen_entry;               // queue index of the last one
#define M68KQ_SIZE 8192                   // > 3 frames of decilines (a power of 2)
static struct { s32 type, arg; } m68kq[M68KQ_SIZE];
static volatile int m68kq_lock;           // held while an entry runs
static int m68k_thread_on = -1;           // -1: not decided yet
static int m68k_thread_log;
static u32 m68k_wake = 16;                // queued entries before waking the thread (YAB_M68K_WAKE)
static u32 m68k_spin = 2000;              // polls of an empty queue before sleeping (YAB_M68K_SPIN)
static volatile int m68k_thread_run;
static volatile int m68k_thread_sleeping;
static u32 m68k_stat_queued, m68k_stat_here, m68k_stat_drains, m68k_stat_waits, m68k_stat_mint;

#if defined(__arm__) || defined(__aarch64__)
#define M68K_CPU_RELAX() __asm__ volatile("yield" ::: "memory")
#elif defined(__i386__) || defined(__x86_64__)
#define M68K_CPU_RELAX() __asm__ volatile("pause" ::: "memory")
#else
#define M68K_CPU_RELAX() __asm__ volatile("" ::: "memory")
#endif

/* Runs the oldest entry; the caller holds m68kq_lock and the queue isn't empty */
static void
M68KQueueRunOne (void)
{
  u32 t = __atomic_load_n(&m68kq_tail, __ATOMIC_RELAXED);
  s32 type = m68kq[t % M68KQ_SIZE].type, arg = m68kq[t % M68KQ_SIZE].arg;
  YAB_PROF_TBEGIN(PROF_T_M68K);
  m68k_job_defer = 1;
  switch (type)
  {
  case M68KQ_EXEC:
    M68KExecInline(arg);
    break;
  case M68KQ_EXECS:  // owed chunks (M68KPayOwed): count, which ones are 1 longer, base length
  {
    s32 i, n = arg & 15, longer = (arg >> 4) & 0x3FF, base = arg >> 16;
    M68K_IDLE_CHAIN(1);
    for (i = 0; i < n; i++)
      M68KExecInline(base + ((longer >> i) & 1));
    M68K_IDLE_CHAIN(0);
    break;
  }
  case M68KQ_NEWGEN:
    new_scsp_run_samples(arg & 15, (arg >> 4) & 15, ((u32)arg >> 8) * 4);
    break;
  case M68KQ_NEWOUT:
  {
    u32 g = arg % M68KQ_GENS;
    s32 *bufL = (s32 *)&scspchannel[0].data32[m68kq_gen[g].pos];
    s32 *bufR = (s32 *)&scspchannel[1].data32[m68kq_gen[g].pos];
    memset(bufL, 0, sizeof(u32) * m68kq_gen[g].len);
    memset(bufR, 0, sizeof(u32) * m68kq_gen[g].len);
    new_scsp_update_samples(bufL, bufR, m68kq_gen[g].len);
    break;
  }
  }
  m68k_job_defer = 0;
  YAB_PROF_TEND(PROF_T_M68K);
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

/* The emulation thread, waiting for the sound thread's entry to end: a spin, then the core given
   up between polls. The sound thread runs at SCHED_BATCH; preempted in the middle of an entry
   (a frame's samples), it gets a core back without the emulation thread spinning out its own
   quantum. Past the spin the wait only polls more slowly: with nothing else waiting for the
   core the yield returns at once. */
static INLINE void
M68KQueueWaitLock (u32 *spins)
{
  if (++*spins < 4096)
    M68K_CPU_RELAX();
  else
    YabThreadYield();
}

/* Works through the queue; spins briefly when it runs dry, then sleeps until
   the emulation thread has queued m68k_wake entries */
static void
M68KThreadMain (void *arg)
{
  (void)arg;
#ifdef __linux__
  {
    /* Like the VDP1 render thread: being woken mustn't preempt the
       emulation thread (it drains the queue itself when it gets there) */
    struct sched_param sp = { 0 };
    const char *b = getenv("YAB_M68K_THREAD_BATCH");
    if (!b || atoi(b))
      sched_setscheduler(0, SCHED_BATCH, &sp);
  }
#endif
  while (__atomic_load_n(&m68k_thread_run, __ATOMIC_ACQUIRE))
  {
    u32 spins = 0;
    while (__atomic_load_n(&m68kq_head, __ATOMIC_ACQUIRE) != __atomic_load_n(&m68kq_tail, __ATOMIC_ACQUIRE))
    {
      if (M68KQueueTryLock())
      {
        if (__atomic_load_n(&m68kq_head, __ATOMIC_ACQUIRE) != m68kq_tail)
          M68KQueueRunOne();
        M68KQueueUnlock();
      }
      else
        M68K_CPU_RELAX();
    }
    /* empty: spin briefly (m68k_spin polls), then sleep */
    while (__atomic_load_n(&m68kq_head, __ATOMIC_ACQUIRE) == __atomic_load_n(&m68kq_tail, __ATOMIC_ACQUIRE))
    {
      if (!__atomic_load_n(&m68k_thread_run, __ATOMIC_ACQUIRE))
        return;
      if (++spins < m68k_spin)
      {
        M68K_CPU_RELAX();
        continue;
      }
      __atomic_store_n(&m68k_thread_sleeping, 1, __ATOMIC_SEQ_CST);
      if (__atomic_load_n(&m68kq_head, __ATOMIC_SEQ_CST) - __atomic_load_n(&m68kq_tail, __ATOMIC_SEQ_CST) < m68k_wake &&
          __atomic_load_n(&m68k_thread_run, __ATOMIC_SEQ_CST))
        YabThreadSleep();
      __atomic_store_n(&m68k_thread_sleeping, 0, __ATOMIC_SEQ_CST);
      spins = 0;
    }
  }
}

static int m68k_thread_wanted;            // the core option

static void
M68KThreadDecide (void)
{
  const char *env = getenv("YAB_M68K_THREAD");  // tests: overrides the option
  const char *log = getenv("YAB_M68K_THREAD_LOG");
  const char *wake = getenv("YAB_M68K_WAKE");
  const char *spin = getenv("YAB_M68K_SPIN");
  m68k_thread_log = log && atoi(log);
  m68k_thread_on = env ? atoi(env) != 0 : m68k_thread_wanted;
  if (wake) m68k_wake = atoi(wake) > 0 ? atoi(wake) : 1;
  if (spin) m68k_spin = atoi(spin);
  if (m68k_thread_on)
  {
    __atomic_store_n(&m68k_thread_run, 1, __ATOMIC_SEQ_CST);
    if (YabThreadStart(YAB_THREAD_SCSP, M68KThreadMain, NULL) != 0)
    {
      m68k_thread_run = 0;
      m68k_thread_on = 0;
    }
  }
}

/* The emulation thread: run everything queued (together with the thread),
   then deliver the interrupts it raised */
static void
M68KQueueDrain (void)
{
  u32 spins = 0;
  YAB_PROF_TBEGIN(PROF_W_M68K);
  m68k_stat_drains++;
  while (m68kq_head != __atomic_load_n(&m68kq_tail, __ATOMIC_ACQUIRE))
  {
    if (M68KQueueTryLock())
    {
      if (m68kq_head != __atomic_load_n(&m68kq_tail, __ATOMIC_RELAXED))
      {
        M68KQueueRunOne();
        m68k_stat_here++;
      }
      M68KQueueUnlock();
    }
    else
    {
      m68k_stat_waits++;
      M68KQueueWaitLock(&spins);
    }
  }
  YAB_PROF_TEND(PROF_W_M68K);
  if (__atomic_load_n(&m68k_pending_mint, __ATOMIC_ACQUIRE))
  {
    m68k_pending_mint = 0;
    m68k_stat_mint++;
    if (m68k_thread_on > 0)
    {
      m68k_thread_on = 0; // stay exact from here on
      if (m68k_thread_log)
        fprintf(stderr, "m68k pipeline: the sound side raised a main CPU interrupt; pipeline off\n");
    }
    scsp.mintf ();
  }
}

/* The emulation thread: wait until the queue has run past entry idx */
static void
M68KQueueDrainTo (u32 idx)
{
  u32 spins = 0;
  YAB_PROF_TBEGIN(PROF_W_M68K);
  while ((s32)(__atomic_load_n(&m68kq_tail, __ATOMIC_ACQUIRE) - idx) <= 0)
  {
    if (M68KQueueTryLock())
    {
      if ((s32)(__atomic_load_n(&m68kq_tail, __ATOMIC_RELAXED) - idx) <= 0)
      {
        M68KQueueRunOne();
        m68k_stat_here++;
      }
      M68KQueueUnlock();
    }
    else
      M68KQueueWaitLock(&spins);
  }
  YAB_PROF_TEND(PROF_W_M68K);
}

static INLINE void
M68KQueuePush (s32 type, s32 arg)
{
  u32 h;
  if (type != M68KQ_EXEC && type != M68KQ_EXECS && m68k_owed_decilines)
    M68KPayOwed();  // the 68K's owed chunks come first
  h = m68kq_head;
  if (h - __atomic_load_n(&m68kq_tail, __ATOMIC_ACQUIRE) >= M68KQ_SIZE)
    M68KQueueDrain();
  m68kq[h % M68KQ_SIZE].type = type;
  m68kq[h % M68KQ_SIZE].arg = arg;
  m68k_stat_queued++;
  __atomic_store_n(&m68kq_head, h + 1, __ATOMIC_SEQ_CST);
  if (__atomic_load_n(&m68k_thread_sleeping, __ATOMIC_SEQ_CST) &&
      h + 1 - __atomic_load_n(&m68kq_tail, __ATOMIC_SEQ_CST) >= m68k_wake)
    YabThreadWake(YAB_THREAD_SCSP);
}

static void
M68KThreadStop (void)
{
  M68KJobWait();
  if (m68k_thread_run)
  {
    __atomic_store_n(&m68k_thread_run, 0, __ATOMIC_SEQ_CST);
    YabThreadWake(YAB_THREAD_SCSP);
    YabThreadWait(YAB_THREAD_SCSP);
    if (m68k_thread_log)
      fprintf(stderr, "m68k pipeline: queued %u, run on the emulation thread %u, drains %u, waits %u, deferred interrupts %u\n",
              m68k_stat_queued, m68k_stat_here, m68k_stat_drains, m68k_stat_waits, m68k_stat_mint);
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
    M68KThreadStop();      // drains; the next M68KExec() decides again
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
  if (m68k_thread_on && !__atomic_load_n(&m68k_pending_mint, __ATOMIC_ACQUIRE))
  {
    M68KQueuePush(M68KQ_EXEC, cycles);
    return;
  }
  M68KJobWait();
  M68KExecInline(cycles);
}

/* The recompiler's line end (linkage_arm.s nextline): the line's last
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
  if (m68k_thread_on && !__atomic_load_n(&m68k_pending_mint, __ATOMIC_ACQUIRE) && base < 0x8000)
  {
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
  M68KJobWait();
  M68K_IDLE_CHAIN(1);
  for (i = 0; i < n; i++)
    M68KExecInline(M68KDecilineCycles(inc));
  M68K_IDLE_CHAIN(0);
}

/* n samples of the per-sample model (scspnew.c), the timers stepped a sample at a
   time, the first cdn with their CD input from cddabuf at start (scsp_take_cdda) */
static void new_scsp_run_samples(u32 n, u32 cdn, u32 start)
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
      scsp_update_timer(1);
      generate_sample(&new_scsp, scsp.rbp, scsp.rbl, &out_l, &out_r, scsp.mvol, cd_l, cd_r);
      if (new_scsp_outbuf_pos < 900)
      {
         new_scsp_outbuf_l[new_scsp_outbuf_pos] = out_l;
         new_scsp_outbuf_r[new_scsp_outbuf_pos] = out_r;
      }
      new_scsp_outbuf_pos++;
   }
   scsp_update_monitor();
}

//----------------------------------------------------------------------------

static s32 FASTCALL
M68KExecBP (s32 cycles)
{
  s32 cyclestoexec=cycles;
  s32 cyclesexecuted=0;
  int i;

  while (cyclesexecuted < cyclestoexec)
    {
      // Make sure it isn't one of our breakpoints
      for (i = 0; i < ScspInternalVars->numcodebreakpoints; i++)
        {
          if ((M68K->GetPC () == ScspInternalVars->codebreakpoint[i].addr) &&
              ScspInternalVars->inbreakpoint == 0)
            {
              ScspInternalVars->inbreakpoint = 1;
              if (ScspInternalVars->BreakpointCallBack)
                ScspInternalVars->BreakpointCallBack (ScspInternalVars->codebreakpoint[i].addr);
              ScspInternalVars->inbreakpoint = 0;
            }
        }

      // execute instructions individually
      cyclesexecuted += M68K->Exec(1);

    }
  return cyclesexecuted;
}

//////////////////////////////////////////////////////////////////////////////

void
M68KStep (void)
{
  M68KJobWait();
  M68K->Exec(1);
}

//////////////////////////////////////////////////////////////////////////////

// Waits for background execution to finish
void
M68KSync (void)
{
  M68K->Sync();
}

//////////////////////////////////////////////////////////////////////////////

void
ScspConvert32uto16s (s32 *srcL, s32 *srcR, s16 *dst, u32 len)
{
  u32 i;

  for (i = 0; i < len; i++)
    {
      // Left Channel
      if (*srcL > 0x7FFF)
        *dst = 0x7FFF;
      else if (*srcL < -0x8000)
        *dst = -0x8000;
      else
        *dst = *srcL;

      srcL++;
      dst++;

      // Right Channel
      if (*srcR > 0x7FFF)
        *dst = 0x7FFF;
      else if (*srcR < -0x8000)
        *dst = -0x8000;
      else
        *dst = *srcR;

      srcR++;
      dst++;
    }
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

void ScspReceiveMpeg (const u8 *samples, int len)
{
  memcpy(cddabuf.data+cdda_next_in, samples, len);

  if (sizeof(cddabuf.data)-cdda_next_in <= len)
     cdda_next_in = 0;
  else
     cdda_next_in += len;

  cdda_out_left += len;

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
     (audiosize = SNDCore->GetAudioSpace()) > 0)
  {
     s32 outstart = (s32)scspsoundgenpos - (s32)scspsoundoutleft;

     if (outstart < 0)
        outstart += scspsoundbufsize;
     if (audiosize > scspsoundoutleft)
        audiosize = scspsoundoutleft;
     if (audiosize > scspsoundbufsize - outstart)
        audiosize = scspsoundbufsize - outstart;

     SNDCore->UpdateAudio(&scspchannel[0].data32[outstart],
        &scspchannel[1].data32[outstart], audiosize);
     scspsoundoutleft -= audiosize;

#if 0
     ScspConvert32uto16s(&scspchannel[0].data32[outstart],
        &scspchannel[1].data32[outstart],
        (s16 *)stereodata16, audiosize);
     DRV_AviSoundUpdate(stereodata16, audiosize);
#endif
  }

}

/* End of an emulated frame: with the sound CPU pipeline, the frame's samples
   are rendered by queued work and sent here */
void
ScspFrameEnd (void)
{
  if (m68kq_gens && (s32)(__atomic_load_n(&m68kq_tail, __ATOMIC_ACQUIRE) - m68kq_gen_entry) <= 0)
    M68KQueueDrainTo(m68kq_gen_entry);
  if (m68k_thread_on > 0)
    ScspOutputAudio();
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
  int pipe;

  ScspInternalVars->scsptiming2 +=
    ((scspsoundlen << 16) + scsplines / 2) / scsplines;
  timer_step = ScspInternalVars->scsptiming2 >> 16; // Pass integer part
  ScspInternalVars->scsptiming2 &= 0xFFFF; // Keep fractional part
  ScspInternalVars->scsptiming1++;
  /* With the sound CPU pipeline the timers and the rendering of the
     frame's samples run queued; the samples go out at the end of the frame
     (ScspFrameEnd) */
  pipe = m68k_thread_on > 0 && !__atomic_load_n(&m68k_pending_mint, __ATOMIC_ACQUIRE);
  {
     /* the line's samples, sample by sample with the timers; the CD audio
        is taken here, as for the frame's rendering below */
     u32 cdstart, cdn = scsp_take_cdda(timer_step, &cdstart);
     if (pipe)
     {
        M68KQueuePush(M68KQ_NEWGEN, (s32)(timer_step | (cdn << 4) | ((cdstart >> 2) << 8)));
     }
     else
     {
        M68KJobWait();
        new_scsp_run_samples(timer_step, cdn, cdstart);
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

     if (pipe)
     {
        /* the CD audio is taken here, so the CD block sees its buffer
           drain at the same point as without the pipeline */
        u32 g = m68kq_gens % M68KQ_GENS;
        if (m68kq_gens >= M68KQ_GENS)
           M68KQueueDrainTo(m68kq_gen_entry);
        m68kq_gen[g].pos = scspsoundgenpos;
        m68kq_gen[g].len = scspsoundlen;
        m68kq_gen_entry = m68kq_head;
        M68KQueuePush(M68KQ_NEWOUT, m68kq_gens++);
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

  if (!pipe)
     ScspOutputAudio();

#ifdef USE_SCSPMIDI
  // Process Midi ports
  while (scsp.midincnt < 4)
  {
     u8 data;
     int isdata;

     data = SNDCore->MidiIn(&isdata);
     if (!isdata)
        break;
     scsp_midi_in_send(data);
  }


  while (scsp.midoutcnt)
  {
     SNDCore->MidiOut(scsp_midi_out_read());
  }

#endif
}

//////////////////////////////////////////////////////////////////////////////

void
M68KWriteNotify (u32 address, u32 size)
{
  M68K->WriteNotify (address, size);
}

//////////////////////////////////////////////////////////////////////////////

void
M68KGetRegisters (m68kregs_struct *regs)
{
  M68KJobWait();
  int i;

  if (regs != NULL)
    {
      for (i = 0; i < 8; i++)
        {
          regs->D[i] = M68K->GetDReg (i);
          regs->A[i] = M68K->GetAReg (i);
        }

      regs->SR = M68K->GetSR ();
      regs->PC = M68K->GetPC ();
    }
}

//////////////////////////////////////////////////////////////////////////////

void
M68KSetRegisters (m68kregs_struct *regs)
{
  M68KJobWait();
  int i;

  if (regs != NULL)
    {
      for (i = 0; i < 8; i++)
        {
          M68K->SetDReg (i, regs->D[i]);
          M68K->SetAReg (i, regs->A[i]);
        }

      M68K->SetSR (regs->SR);
      M68K->SetPC (regs->PC);
    }
}

//////////////////////////////////////////////////////////////////////////////

void
ScspMuteAudio (int flags)
{
  scsp_mute_flags |= flags;
  if (SNDCore && scsp_mute_flags)
    SNDCore->MuteAudio ();
}

//////////////////////////////////////////////////////////////////////////////

void
ScspUnMuteAudio (int flags)
{
  scsp_mute_flags &= ~flags;
  if (SNDCore && (scsp_mute_flags == 0))
    SNDCore->UnMuteAudio ();
}

//////////////////////////////////////////////////////////////////////////////

void
ScspSetVolume (int volume)
{
  scsp_volume = volume;
  if (SNDCore)
    SNDCore->SetVolume (volume);
}

//////////////////////////////////////////////////////////////////////////////

void
M68KSetBreakpointCallBack (void (*func)(u32))
{
  ScspInternalVars->BreakpointCallBack = func;
}

//////////////////////////////////////////////////////////////////////////////

int
M68KAddCodeBreakpoint (u32 addr)
{
  int i;

  if (ScspInternalVars->numcodebreakpoints < MAX_BREAKPOINTS)
    {
      // Make sure it isn't already on the list
      for (i = 0; i < ScspInternalVars->numcodebreakpoints; i++)
        {
          if (addr == ScspInternalVars->codebreakpoint[i].addr)
            return -1;
        }

      ScspInternalVars->codebreakpoint[i].addr = addr;
      ScspInternalVars->numcodebreakpoints++;
      m68kexecptr = M68KExecBP;

      return 0;
    }

  return -1;
}

//////////////////////////////////////////////////////////////////////////////

void
M68KSortCodeBreakpoints (void)
{
  int i, i2;
  u32 tmp;

  for (i = 0; i < (MAX_BREAKPOINTS - 1); i++)
    {
      for (i2 = i+1; i2 < MAX_BREAKPOINTS; i2++)
        {
          if (ScspInternalVars->codebreakpoint[i].addr == 0xFFFFFFFF &&
              ScspInternalVars->codebreakpoint[i2].addr != 0xFFFFFFFF)
            {
              tmp = ScspInternalVars->codebreakpoint[i].addr;
              ScspInternalVars->codebreakpoint[i].addr =
                ScspInternalVars->codebreakpoint[i2].addr;
              ScspInternalVars->codebreakpoint[i2].addr = tmp;
            }
        }
    }
}

//////////////////////////////////////////////////////////////////////////////

int
M68KDelCodeBreakpoint (u32 addr)
{
  int i;
  if (ScspInternalVars->numcodebreakpoints > 0)
    {
      for (i = 0; i < ScspInternalVars->numcodebreakpoints; i++)
        {
          if (ScspInternalVars->codebreakpoint[i].addr == addr)
            {
              ScspInternalVars->codebreakpoint[i].addr = 0xFFFFFFFF;
              M68KSortCodeBreakpoints ();
              ScspInternalVars->numcodebreakpoints--;
              if (ScspInternalVars->numcodebreakpoints == 0)
                m68kexecptr = M68K->Exec;
              return 0;
            }
        }
    }

  return -1;
}

//////////////////////////////////////////////////////////////////////////////

m68kcodebreakpoint_struct *
M68KGetBreakpointList ()
{
  return ScspInternalVars->codebreakpoint;
}

//////////////////////////////////////////////////////////////////////////////

void
M68KClearCodeBreakpoints ()
{
  int i;
  for (i = 0; i < MAX_BREAKPOINTS; i++)
    ScspInternalVars->codebreakpoint[i].addr = 0xFFFFFFFF;

  ScspInternalVars->numcodebreakpoints = 0;
}

//////////////////////////////////////////////////////////////////////////////

int
SoundSaveState (void ** stream)
{
  M68KJobWait();
  int offset;

  offset = MemStateWriteHeader(stream, "SCSP", 5);

#ifdef HAVE_MUSASHI
  M68KMusashiIdleSync();
#endif

  // The 68K: running, its registers, then the state outside them (both stack
  // pointers, stopped state, interrupt level)
  MemStateWrite((void *)&IsM68KRunning, 1, 1, stream);
#ifdef IMPROVED_SAVESTATES
  M68K->SaveState(stream);
#else
  {
    int i;
    u32 temp;
    for (i = 0; i < 8; i++)
      {
        temp = M68K->GetDReg (i);
        MemStateWrite((void *)&temp, 4, 1, stream);
      }
    for (i = 0; i < 8; i++)
      {
        temp = M68K->GetAReg (i);
        MemStateWrite((void *)&temp, 4, 1, stream);
      }
    temp = M68K->GetSR ();
    MemStateWrite((void *)&temp, 4, 1, stream);
    temp = M68K->GetPC ();
    MemStateWrite((void *)&temp, 4, 1, stream);
  }
#endif
  {
    u32 extra[4] = { 0, 0, 0, 0 };
    if (M68K->GetExtraState)
      M68K->GetExtraState(extra);
    MemStateWrite((void *)extra, 4, 4, stream);
  }

  // The registers and sound RAM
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
  MemStateWrite((void *)&scsp_dac18b, sizeof(scsp_dac18b), 1, stream);

  // CD audio the CD block has already delivered but that hasn't been played
  // yet (without it the music skips ahead after a load); the whole buffer, so
  // the state's size stays the same
  MemStateWrite((void *)&cdda_next_in, 4, 1, stream);
  MemStateWrite((void *)&cdda_out_left, 4, 1, stream);
  MemStateWrite((void *)cddabuf.data, sizeof(cddabuf.data), 1, stream);

  return MemStateFinishHeader(stream, offset);
}

//////////////////////////////////////////////////////////////////////////////

int
SoundLoadState (const void * stream, int version, int size)
{
  M68KJobWait();

  if (version != 5)
    {
      // Not this layout: skipped (YabLoadStateStream refuses such states first)
      MemStateSetOffset(MemStateGetOffset() + size);
      return size;
    }

  MemStateRead((void *)&IsM68KRunning, 1, 1, stream);
#ifdef IMPROVED_SAVESTATES
  M68K->LoadState(stream);
#else
  {
    // SR goes first: setting it can switch between the user and supervisor
    // stack, which would otherwise move the A7 just loaded into the other
    // stack pointer and leave A7 stale (a sound driver saved in its
    // interrupt handler then ran on a stack at address 0 and stopped all
    // its notes)
    int i;
    u32 dreg[8], areg[8], sr, pc;
    MemStateRead((void *)dreg, 4, 8, stream);
    MemStateRead((void *)areg, 4, 8, stream);
    MemStateRead((void *)&sr, 4, 1, stream);
    MemStateRead((void *)&pc, 4, 1, stream);
    M68K->SetSR (sr);
    for (i = 0; i < 8; i++)
      M68K->SetDReg (i, dreg[i]);
    for (i = 0; i < 8; i++)
      M68K->SetAReg (i, areg[i]);
    M68K->SetPC (pc);
  }
#endif
  {
    u32 extra[4];
    MemStateRead((void *)extra, 4, 4, stream);
    if (M68K->SetExtraState)
      M68K->SetExtraState(extra);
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
  // The DSP's program is decoded (and recompiled) again from the loaded one
  scsp_dsp_program_changed();

  MemStateRead((void *)&cdda_next_in, 4, 1, stream);
  MemStateRead((void *)&cdda_out_left, 4, 1, stream);
  MemStateRead((void *)cddabuf.data, sizeof(cddabuf.data), 1, stream);
  if (cdda_next_in >= sizeof(cddabuf.data) || cdda_out_left > sizeof(cddabuf.data))
    cdda_next_in = cdda_out_left = 0;
  /* A state saved with more buffered plays on from its newest 6 sectors, as
     ScspReceiveCDDA keeps it */
  if (cdda_out_left > 6 * 2352)
    cdda_out_left = 6 * 2352;

  return size;
}


//////////////////////////////////////////////////////////////////////////////
