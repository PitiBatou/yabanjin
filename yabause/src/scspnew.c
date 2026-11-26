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

/*
        Copyright 2019 devMiyax(smiyaxdev@gmail.com)

This file is part of YabaSanshiro.

        YabaSanshiro is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

YabaSanshiro is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

        You should have received a copy of the GNU General Public License
along with YabaSanshiro; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301  USA
*/

/*! \file scspnew.c
    \brief The SCSP sample by sample: d356's model as YabaSanshiro 1.20.55 (scsp.cpp) brought it to
    agree with a port of Mednafen's SCSP (its "scsp3"): the slot pipeline (op1-op7), envelopes,
    LFOs and noise, FM through the sound stack, interpolation, loops, key on. Taken without its
    high-quality output and its debugger's extra reports; generate_sample() runs our effect DSP
    (scspdsp.c) through dsp_inf. The libretro build leaves this file out unless it is asked for
    (NO_NEW_SCSP).
*/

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
#include "scspnew.h"



//0x30 to 0x3f only
const u8 attack_rate_table[][4] =
{
   { 4,4,4,4 },//0x30
   { 3,4,4,4 },
   { 3,4,3,4 },
   { 3,3,3,4 },

   { 3,3,3,3 },
   { 2,3,3,3 },
   { 2,3,2,3 },
   { 2,2,2,3 },

   { 2,2,2,2 },
   { 1,2,2,2 },
   { 1,2,1,2 },
   { 1,1,1,2 },

   { 1,1,1,1 },//0x3c
   { 1,1,1,1 },//0x3d
   { 1,1,1,1 },//0x3e
   { 1,1,1,1 },//0x3f
};

const u8 decay_rate_table[][4] =
{
   { 1,1,1,1 },//0x30
   { 2,1,1,1 },
   { 2,1,2,1 },
   { 2,2,2,1 },

   { 2,2,2,2 },
   { 4,2,2,2 },
   { 4,2,4,2 },
   { 4,4,4,2 },

   { 4,4,4,4 },
   { 8,4,4,4 },
   { 8,4,8,4 },
   { 8,8,8,4 },

   { 8,8,8,8 },//0x3c
   { 8,8,8,8 },//0x3d
   { 8,8,8,8 },//0x3e
   { 8,8,8,8 },//0x3f
};

#define EFFECTIVE_RATE_END 0xffff

//effective rate step table
//settings 0x2 to 0x5, then repeats with bigger shifts
//EFFECTIVE_RATE_END represents going back to the beginning of a row since
//the number of steps is not the same for each setting
#define MAKE_TABLE(SHIFT) \
   { 8192 >> SHIFT, 4096 >> SHIFT, 4096 >> SHIFT, EFFECTIVE_RATE_END,EFFECTIVE_RATE_END,EFFECTIVE_RATE_END,EFFECTIVE_RATE_END, EFFECTIVE_RATE_END }, \
   { 8192 >> SHIFT, 4096 >> SHIFT, 4096 >> SHIFT, 4096 >> SHIFT, 4096 >> SHIFT, 4096 >> SHIFT, 4096 >> SHIFT, EFFECTIVE_RATE_END }, \
   { 4096 >> SHIFT, EFFECTIVE_RATE_END,EFFECTIVE_RATE_END,EFFECTIVE_RATE_END,EFFECTIVE_RATE_END, EFFECTIVE_RATE_END,EFFECTIVE_RATE_END , EFFECTIVE_RATE_END }, \
   { 4096 >> SHIFT, 4096 >> SHIFT, 4096 >> SHIFT, 2048 >> SHIFT, 2048 >> SHIFT, EFFECTIVE_RATE_END, EFFECTIVE_RATE_END, EFFECTIVE_RATE_END },

const u16 envelope_table[][8] =
{
   MAKE_TABLE(0)
   MAKE_TABLE(1)
   MAKE_TABLE(2)
   MAKE_TABLE(3)
   MAKE_TABLE(4)
   MAKE_TABLE(5)
   MAKE_TABLE(6)
   MAKE_TABLE(7)
   MAKE_TABLE(8) 
   MAKE_TABLE(9)
   MAKE_TABLE(10)
   MAKE_TABLE(11)
   MAKE_TABLE(12)
};

//unknown stored bits are unknown1-5






struct Scsp new_scsp;

/* samples generated since the frame's output took the last ones (scsp.c) */
int new_scsp_outbuf_pos = 0;
s32 new_scsp_outbuf_l[900] = { 0 };
s32 new_scsp_outbuf_r[900] = { 0 };
int new_scsp_cycles = 0;

/* The noise generator the slots share (noise source, noise LFOs): 17 bits, stepped once for each
   slot of each sample, sounding or not. Its 131,071 steps are kept as a row of bits, the state
   after n steps being the 17 bits from bit n on, and read where the sample's count stands: a slot
   at rest, left out of the pipeline, takes no step away. */
#define NOISE_PERIOD 131071
static u8 new_scsp_noise_bits[NOISE_PERIOD / 8 + 9];
static u32 new_scsp_noise_base;   /* the steps before this sample's slot 0, below the period */

static void new_scsp_noise_init(void)
{
   u32 lfsr = 1, i;

   if (new_scsp_noise_bits[0])
      return;
   for (i = 0; i < sizeof(new_scsp_noise_bits) * 8; i++)
   {
      new_scsp_noise_bits[i >> 3] |= (lfsr & 1) << (i & 7);
      lfsr = (lfsr >> 1) | (((lfsr >> 5) ^ lfsr) & 1) << 16;
   }
}

/* The generator after n steps, n below two periods */
static INLINE u32 new_scsp_noise(u32 n)
{
   const u8 *b;

   if (n >= NOISE_PERIOD)
      n -= NOISE_PERIOD;
   b = new_scsp_noise_bits + (n >> 3);
   return ((b[0] | (b[1] << 8) | ((u32)b[2] << 16) | ((u32)b[3] << 24)) >> (n & 7)) & 0x1FFFF;
}

//samples per step through a 256 entry lfo table
const int lfo_step_table[0x20] = {
   0x3fc,//0
   0x37c,//1
   0x2fc,//2
   0x27c,//3
   0x1fc,//4
   0x1bc,//5
   0x17c,//6
   0x13c,//7
   0x0fc,//8
   0x0bc,//9 
   0x0dc,//0xa 
   0x08c,//0xb
   0x07c,//0xc
   0x06c,//0xd
   0x05c,//0xe
   0x04c,//0xf

   0x03c,//0x10
   0x034,//0x11
   0x02c,//0x12
   0x024,//0x13
   0x01c,//0x14
   0x018,//0x15
   0x014,//0x16
   0x010,//0x17
   0x00c,//0x18
   0x00a,//0x19
   0x008,//0x1a
   0x006,//0x1b
   0x004,//0x1c
   0x003,//0x1d
   0x002,//0x1e
   0x001,//0x1f
};



struct PlfoTables plfo;



struct AlfoTables alfo;

void scsp_main_interrupt (u32 id);
void scsp_sound_interrupt (u32 id);

/* The LFOs' noise waveform: a fixed pseudo-random sequence (xorshift32 from a
   fixed seed), the same at every reset and in every session, so a save state
   plays on with the noise it was saved with */
static u8 lfo_noise(u32 *s)
{
   *s ^= *s << 13;
   *s ^= *s >> 17;
   *s ^= *s << 5;
   return (u8)(*s >> 24);
}

void fill_plfo_tables()
{
   u32 seed = 0x2545F491;
   int i;

   //saw
   for (i = 0; i < 256; i++)
   {
      if (i < 128)
         plfo.saw_table[i] = i;
      else
         plfo.saw_table[i] = -256 + i;
   }

   //square
   for (i = 0; i < 256; i++)
   {
      if (i < 128)
         plfo.square_table[i] = 127;
      else
         plfo.square_table[i] = -128;
   }

   //triangular
   for (i = 0; i < 256; i++)
   {
      if (i < 64)
         plfo.tri_table[i] = i * 2;
      else if (i < 192)
         plfo.tri_table[i] = 255 - (i * 2);
      else
         plfo.tri_table[i] = (i * 2) - 512;
   }

   //noise
   for (i = 0; i < 256; i++)
   {
      plfo.noise_table[i] = lfo_noise(&seed);
   }
}

void fill_alfo_tables()
{
   int i;
   u32 seed = 0x9E3779B9;

   //saw
   for (i = 0; i < 256; i++)
   {
      alfo.saw_table[i] = i;
   }

   //square
   for (i = 0; i < 256; i++)
   {
      if (i < 128)
         alfo.square_table[i] = 0;
      else
         alfo.square_table[i] = 0xff;
   }

   //triangular
   for (i = 0; i < 256; i++)
   {
      if (i < 128)
         alfo.tri_table[i] = i * 2;
      else
         alfo.tri_table[i] = 255 - (i * 2);
   }

   //noise
   for (i = 0; i < 256; i++)
   {
      alfo.noise_table[i] = lfo_noise(&seed);
   }
}

// Forward declaration for debug sample recording (Issue #73)

// Pitch LFO: waveform derived directly from the 8-bit LFOCounter, scaled relative to
// the slot frequency (scsp3 GetPLFO).
static int new_scsp_get_plfo(struct Slot * slot, u32 noise_at)
{
   u8 c = (u8)slot->state.lfo_pos;
   int ret;

   switch (slot->regs.plfows)
   {
   default:
   case 0: // saw
      ret = (s8)(c & ~1);
      break;
   case 1: // square
      ret = (s8)((c & 0x80) ? 0x80 : 0x7E);
      break;
   case 2: // triangle
      ret = (s8)(((c & 0x3F) ^ ((c & 0x40) ? 0x3F : 0x00) ^ ((c & 0x80) ? 0x7F : 0x00)) << 1);
      break;
   case 3: // noise
      ret = (s8)(new_scsp_noise(noise_at) & ~1);
      break;
   }

   ret >>= (7 - slot->regs.plfos);
   if (!slot->regs.plfos)
      ret = 0;

   ret = ((0x40 ^ (slot->regs.fns >> 4)) * ret) >> 6;
   return ret;
}

// Amplitude LFO: returns an attenuation increment (scsp3 GetALFO).
static u8 new_scsp_get_alfo(struct Slot * slot, u32 noise_at)
{
   u8 c = (u8)slot->state.lfo_pos;
   u8 ret;

   switch (slot->regs.alfows)
   {
   default:
   case 0: // saw
      ret = c & ~1;
      break;
   case 1: // square
      ret = ((s8)c >> 7) & ~1;
      break;
   case 2: // triangle
      ret = (u8)((unsigned)(c ^ ((s8)c >> 7)) << 1);
      break;
   case 3: // noise
      ret = new_scsp_noise(noise_at) & ~1;
      break;
   }

   ret >>= (7 - slot->regs.alfos);
   if (!slot->regs.alfos)
      ret = 0;

   return ret;
}

// Advance the LFOCounter at the rate set by LFOF, with optional reset (scsp3 RunLFO).
static void new_scsp_run_lfo(struct Slot * slot)
{
   slot->state.lfo_time_counter--;
   if (!slot->state.lfo_time_counter)
   {
      slot->state.lfo_pos = (slot->state.lfo_pos + 1) & 0xFF;
      slot->state.lfo_time_counter =
         (((8 - (slot->regs.lfof & 0x3)) << 7) >> (slot->regs.lfof >> 2)) - 4;
   }

   if (slot->regs.re)
      slot->state.lfo_pos = 0;
}

//pg, plfo
static void op1(struct Slot * slot, u32 noise_at)
{
   u32 oct = slot->regs.oct ^ 8;
   s32 base;

   if (slot->state.attenuation >= 0x3c0)
      return;

   // Frequency increment with pitch LFO folded in (scsp3 RunSample). The new pipeline keeps
   // 18 fractional bits, which already absorbs scsp3's trailing >>4 on its 14-bit phase.
   base = (s32)(0x400 ^ slot->regs.fns) + new_scsp_get_plfo(slot, noise_at);

   slot->state.waveform_phase_value &= (1 << 18) - 1;//18 fractional bits
   // Capture the pre-increment phase fraction for op2's interpolation (scsp3 reads before incrementing).
   slot->state.read_phase_frac = (slot->state.waveform_phase_value >> 12) & 0x3F;
   // scsp3 truncates the low 4 bits of the increment (it adds (incr >> 4) to a
   // 14-bit phase). The new pipeline keeps 18 fractional bits, so to stay
   // bit-aligned with scsp3 the same low 4 bits must be discarded here, else the
   // phase drifts ahead by the accumulated remainder.
   slot->state.waveform_phase_value += (base << oct) & ~0xF;

   // Advance the LFO between PLFO use (here) and ALFO use (op5).
   new_scsp_run_lfo(slot);
}

int get_slot(struct Slot * slot, int mdsl)
{
   return (mdsl + slot->state.num) & 0x1f;
}

// Count trailing zeros, portable across GCC/Clang and MSVC.
static inline unsigned new_scsp_ctz32(unsigned x)
{
#ifdef _MSC_VER
   unsigned long idx;
   _BitScanForward(&idx, x);
   return (unsigned)idx;
#else
   return (unsigned)__builtin_ctz(x);
#endif
}

// Short-wave wrap mask for small loops (scsp3 RecalcShortWaveMask). Returns all-ones (no wrap)
// unless the ShortWave bit is set and the loop end selects a short region.
static u32 new_scsp_shortwave_mask(struct Slot * slot)
{
   unsigned lev = slot->regs.lea & 0x780;

   if (slot->regs.shortwave && lev)
      return (1u << new_scsp_ctz32(lev)) - 1;

   return 0xFFFFFFFF;
}


//address pointer calculation
//modulation data read
static void op2(struct Slot * slot, struct Scsp * s)
{
   s32 md_out = 0, md_out1 = 0;
   s32 sample_delta = slot->state.waveform_phase_value >> 18;
   u16 read_addr;

   if (slot->state.attenuation >= 0x3c0)
      return;

   /* The address, 16 bits, as the last sample's step left it, against the loop: first the loop
      start (the slot is "in the loop" from the sample after the address passes it), from then
      on the loop end. A reverse loop (2) turns round at the loop start and runs backwards from
      the end for good; an alternating one (3) turns at each end. Backwards, the address counts
      up still and is read inverted, the interpolation fraction with it. Without loop the
      waveform ends where the loop end is passed. */
   {
      u16 a = (u16)slot->state.sample_offset;
      const u16 lsa = slot->regs.lsa, lea = slot->regs.lea;

      if (!slot->state.in_loop)
      {
         if ((u16)(a + 1) > lsa)
         {
            if (slot->regs.lpctl == 2)
            {
               a = (u16)(a - (lsa + lea));
               slot->state.backwards = 1;
            }
            slot->state.in_loop = 1;
         }
      }
      else
      {
         const u16 ca = (u16)(1 + (slot->state.backwards ? ~a : a));
         const u16 comp = (slot->state.backwards && (slot->regs.lpctl & 2)) ? lsa : lea;

         if (slot->state.backwards ^ (ca > comp))
         {
            /* (the waveform's end; the noise source has none and plays on) */
            if (slot->regs.lpctl == 0 && slot->regs.ssctl == 0)
               slot->state.attenuation = 0x3ff;
            if (slot->regs.lpctl == 3)
            {
               slot->state.backwards = !slot->state.backwards;
               a = slot->state.backwards ? (u16)(a - (lea << 1)) : (u16)(a + (lsa << 1));
            }
            else if (slot->state.backwards && !(slot->regs.lpctl & 2))
               a = (u16)(a + lea - lsa);
            else
               a = (u16)(a + lsa - lea);
         }
      }

      /* the waveform is read at this address, then the address moves on */
      read_addr = slot->state.backwards ? (u16)~a : a;
      slot->state.sample_offset = (u16)(a + sample_delta);
   }

   // Use the pre-increment phase fraction (captured in op1) for interpolation, matching scsp3.
   slot->state.sample_frac = slot->state.backwards ? (slot->state.read_phase_frac ^ 0x3F) & 0x3F : slot->state.read_phase_frac;

   if (slot->regs.mdl)
   {
      // FM modulation (scsp3 RunSample): read the two modulator taps from SoundStack at
      // gc + ModInputX/Y. gc must equal scsp3's GlobalCounter at this slot's read; the harness
      // (tools/scsp3) showed the read index was +6 vs scsp3 with the old +5, so the correct
      // offset relative to the op7-advanced global_counter is -1.
      u32 gc = s->global_counter - 1;
      u32 px = (gc + slot->regs.mdxsl) & 0x3F;
      u32 py = (gc + slot->regs.mdysl) & 0x3F;
      s32 xd = (s16)s->sound_stack[px];
      s32 yd = (s16)s->sound_stack[py];
      s32 sum = xd + yd;
      s32 modalizer = ((sum << 6) >> (0x10 - slot->regs.mdl)) & ~1;
      s32 sia;

      if (slot->regs.mdl <= 4)
         modalizer = 0;

      sia = modalizer + (s32)slot->state.sample_frac;
      // Sign-extend the integer part to 11 bits and keep the low 6 bits as the interpolation fraction.
      md_out = ((s32)((u32)(sia >> 6) << 21)) >> 21;
      slot->state.sample_frac = sia & 0x3F;

      /* The second sample of the pair takes its whole steps of modulation with the next slot's
         fraction, not this one's: the chip's own slip, a sample off now and then in a modulated
         voice. The next slot's phase is this sample's before its step (a slot at rest keeps the
         last it had) */
      {
         const struct Slot *ns = &s->slots[(slot->state.num + 1) & 0x1f];
         u32 nf = ns->state.attenuation < 0x3bf ? ns->state.read_phase_frac
                                                : (u32)(ns->state.waveform_phase_value >> 12) & 0x3F;
         if (ns->state.backwards)
            nf ^= 0x3F;
         md_out1 = ((s32)((u32)((modalizer + (s32)nf) >> 6) << 21)) >> 21;
      }
   }

   slot->state.wave_index = read_addr + md_out;
   slot->state.wave_index1 = (u16)(read_addr + 1) + md_out1;

   /* the address this sample is read at, for the slot monitor (CA) */
   slot->state.read_addr = read_addr;
}


//waveform dram read
static void op3(struct Slot * slot, u32 noise_at)
{
   // SBCTL XOR masks: 0=none, 1=invert lower 15 bits, 2=invert sign, 3=invert all (scsp3 SB_XOR_Table).
   static const u16 sb_xor_table[4] = { 0x0000, 0x7FFF, 0x8000, 0xFFFF };
   u16 sbxor = sb_xor_table[slot->regs.sbctl & 3];
   s32 sample;

   if (slot->state.attenuation < 0x3c0)
   {
      if (slot->regs.ssctl == 0)
      {
         // Memory waveform with linear interpolation (scsp3 RunSample). The two sample indices
         // are wrapped independently by the ShortWaveMask so short loops stay in range.
         u32 mask = new_scsp_shortwave_mask(slot);
         u32 i0 = ((u32)slot->state.wave_index) & mask;
         u32 i1 = ((u32)slot->state.wave_index1) & mask;
         u32 sia = slot->state.sample_frac & 0x3F;
         u32 addr0, addr1;
         s32 s0, s1;

         if (!slot->regs.pcm8b)
         {
            addr0 = ((u32)slot->regs.sa + i0 * 2) & 0x7FFFF;
            addr1 = ((u32)slot->regs.sa + i1 * 2) & 0x7FFFF;
            s0 = (s16)(T2ReadWord(SoundRam, addr0) ^ sbxor);
            s1 = (s16)(T2ReadWord(SoundRam, addr1) ^ sbxor);
         }
         else
         {
            addr0 = ((u32)slot->regs.sa + i0) & 0x7FFFF;
            addr1 = ((u32)slot->regs.sa + i1) & 0x7FFFF;
            s0 = (s16)((T2ReadByte(SoundRam, addr0) << 8) ^ sbxor);
            s1 = (s16)((T2ReadByte(SoundRam, addr1) << 8) ^ sbxor);
         }

         sample = ((s0 * (0x40 - (s32)sia)) + (s1 * (s32)sia)) >> 6;
         slot->state.wave = (u16)s0;
      }
      else
      {
         // Source select 1 = LFSR noise, 2/3 = zero. SBXOR applies after.
         u16 raw = (slot->regs.ssctl == 1) ? (u16)(new_scsp_noise(noise_at) << 8) : 0;
         sample = (s16)(raw ^ sbxor);
         slot->state.wave = (u16)sample;
      }

      slot->state.output = (s16)sample;
   }
   else
      slot->state.output = 0;   /* a waveform that ended in this sample's address stage */
}

void change_envelope_state(struct Slot * slot, enum EnvelopeStates new_state)
{
   slot->state.envelope = new_state;
   slot->state.step_count = 0;
}

int need_envelope_step(int effective_rate, u32 sample_counter, struct Slot* slot)
{
   if (sample_counter == 0)
      return 0;

   if (effective_rate == 0 || effective_rate == 1)
   {
      return 0;//never step
   }
   else if (effective_rate >= 0x30)
   {
      if ((sample_counter & 1) == 0)
      {
         slot->state.envelope_steps_taken++;
         return 1;
      }
      else
         return 0;
   }
   else
   {
      int pos = effective_rate - 2;

      int result = 0;

      int value = envelope_table[pos][slot->state.step_count];

      if (sample_counter % value == 0)
      {
         result = 1;

         slot->state.envelope_steps_taken++;
         slot->state.step_count++;

         if (envelope_table[pos][slot->state.step_count] == EFFECTIVE_RATE_END)
            slot->state.step_count = 0;//reached the end of the array
      }

      return result;
   }
   return 0;
}

s32 get_rate(struct Slot * slot, int rate)
{
   s32 result = 0;

   if (slot->regs.krs == 0xf)
      result = rate * 2;
   else
   {
      result = (slot->regs.krs * 2) + (rate * 2) + ((slot->regs.fns >> 9) & 1);
      result = (8 ^ slot->regs.oct) + (result - 8);
   }

   if (result <= 0)
      return 0;

   if (result >= 0x3c)
      return 0x3c;

   return result;
}

void do_decay(struct Slot * slot, int rate_in)
{
   int rate = get_rate(slot, rate_in);
   int sample_mod_4 = slot->state.envelope_steps_taken & 3;
   int decay_rate;

   if (rate <= 0x30)
      decay_rate = decay_rate_table[0][sample_mod_4];
   else
      decay_rate = decay_rate_table[rate - 0x30][sample_mod_4];

   if (need_envelope_step(rate, slot->state.sample_counter, slot))
   {
      if (slot->state.attenuation < 0x3c0)
         slot->state.attenuation += decay_rate;
   }
}

//interpolation
//eg (scsp3 RunEG: exponential attack via ~EnvLevel, SampleCounter/XC bit-trick clocking)
static void op4(struct Slot * slot)
{
   if (slot->state.attenuation >= 0x3c0)
      return;

   // SampleCounter is the per-sample tick (scsp3 GlobalCounter>>5). scsp3 evaluates it at the START
   // of RunSample, before the counter advances for this sample; the new pipeline increments
   // new_scsp.frame at the top of generate_sample, so subtract 1 to align the EG clock phase (else
   // the envelope advances one sample ahead of scsp3, e.g. an extra attack step on the key-on sample).
   const u32 sc = new_scsp.frame - 1;
   const u32 scxc = (sc ^ (sc - 1)) & (sc ^ 1);
   const u32 env_level_cache = slot->state.attenuation;

   unsigned erate_noscale;
   switch (slot->state.envelope)
   {
   case ATTACK:  erate_noscale = slot->regs.ar;  break;
   case DECAY1:  erate_noscale = slot->regs.d1r; break;
   case DECAY2:  erate_noscale = slot->regs.d2r; break;
   default:      erate_noscale = slot->regs.rr;  break; // RELEASE
   }

   // key_eg_scale: KRS plus signed octave, clamped to 0..0xF (scsp3 RunSample).
   unsigned key_eg_scale;
   if (slot->regs.krs == 0xf)
      key_eg_scale = 0;
   else
   {
      int v = (int)slot->regs.krs + (int)(slot->regs.oct ^ 8) - 8;
      key_eg_scale = (v < 0) ? 0 : (v > 0xf ? 0xf : (unsigned)v);
   }

   const unsigned erate = (key_eg_scale + erate_noscale < 0x1f) ? (key_eg_scale + erate_noscale) : 0x1f;
   const unsigned erate_wbt = (0x18 - (erate < 0x18 ? erate : 0x18)) >> 1;
   // ShiftAdj = (ERate < 0x18) & ERate  -> 0/1 (low bit of ERate only while below 0x18).
   const unsigned shift_adj = (erate < 0x18) ? (erate & 1u) : 0u;
   int clock_eg = (int)(((scxc | (scxc >> shift_adj)) >> (erate_wbt + shift_adj)) & (erate_noscale ? 1u : 0u));

   // Maximum attack rate keeps the level stuck at the key-on value (scsp3 RunEG guard).
   if (slot->state.envelope == ATTACK && (erate_noscale + key_eg_scale) >= 0x20)
      clock_eg = 0;

   /* the envelope's step comes before the key on in a sample: the first sample of a note neither
      moves the level nor leaves the attack */
   if (slot->state.eg_keyon_skip)
   {
      slot->state.eg_keyon_skip = 0;
      return;
   }

   if (clock_eg)
   {
      const s32 inc_base = (slot->state.envelope == ATTACK) ? ~(s32)env_level_cache : 16;
      unsigned ermaxo = erate;
      if (ermaxo < 0x18) ermaxo = 0x18;
      if (ermaxo > 0x1e) ermaxo = 0x1e;
      const u32 srac = ((0x20 - ermaxo) >> 1) + (ermaxo & 1u & (sc >> (erate_wbt + 1)));
      s32 new_env = (s32)env_level_cache + (inc_base >> srac);

      if (new_env > 0x3ff) new_env = 0x3ff;
      if (new_env < 0) new_env = 0;
      slot->state.attenuation = (u16)new_env;
   }

   // Phase transitions use the pre-update level (scsp3 RunEG, EnvLevelCache).
   if (slot->state.envelope == DECAY1)
   {
      if ((env_level_cache >> 5) == slot->regs.dl)
         change_envelope_state(slot, DECAY2);
   }
   else if (slot->state.envelope == ATTACK)
   {
      /* LPSLNK holds the attack until the loop start is reached: the envelope sees it the sample
         after the address stage does (in_loop 1 in that sample, 2 from the next). Otherwise the
         attack ends when the level reaches full volume. */
      if (slot->regs.ls)
      {
         if (slot->state.in_loop == 2)
            change_envelope_state(slot, DECAY1);
         else if (slot->state.in_loop)
            slot->state.in_loop = 2;
      }
      else if (env_level_cache == 0)
         change_envelope_state(slot, DECAY1);
   }
}

s16 apply_volume(u16 tl, u16 slot_att, const s16 s)
{
   s32 sample_att = 0;
   s32 v = 0;

   v += tl * 4;
   v += slot_att;
   if (v > 0x3ff)
     v = 0x3ff;

   sample_att = (s * ((v & 0x3F) ^ 0x7F)) >> ((v >> 6) + 7);

   return sample_att;
}

//level 1
static void op5(struct Slot * slot, u32 noise_at)
{
   /* (a slot whose envelope ends in this sample still gives the sample, at the level reached) */
   {
      s16 sample = 0;

      // Direct Sound
      if( slot->regs.sd ){
        sample = slot->state.output;
      }else{
        // EGHOLD: during attack the slot is held at full volume (scsp3 AttackHold).
        u16 eff_att = (slot->state.envelope == ATTACK && slot->regs.hold) ? 0 : slot->state.attenuation;
        // Amplitude LFO adds to the envelope attenuation (scsp3 GetALFO).
        sample = apply_volume(slot->regs.tl, eff_att + new_scsp_get_alfo(slot, noise_at), slot->state.output);
      }
      slot->state.output = sample;
   }
}

/* Level 2 and the sound stack: the 64 last slot outputs, two samples of them, that modulated
   slots read (op2). A slot's output is in the stack from the fifth slot after it on, as the
   chip's: this stage runs five slots behind the first, before the read stage of the next step.
   SI (stack write inhibit) keeps the entry's last value. */
static void op6(struct Slot * slot, struct Scsp *s)
{
   const u32 at = s->global_counter - 5;

   if (!slot->regs.si)
      s->sound_stack[at & 0x3F] = (u16)slot->state.output;
}

/* the count of slots since the start: 32 a sample (the stack's place for op2 and op6) */
static void op7(struct Slot * slot, struct Scsp*s)
{
   s->global_counter++;

   // Record sample for debug waveform display (Issue #73)
   // Only record when debug mode is active to avoid performance overhead

   slot->state.sample_counter++;
}

struct DebugInstrument
{
   u32 sa;
   int is_muted;
};

#define NUM_DEBUG_INSTRUMENTS 24

struct DebugInstrument debug_instruments[NUM_DEBUG_INSTRUMENTS] = { 0 };
int debug_instrument_pos = 0;

void scsp_debug_search_instruments(const u32 sa, int* found, int * offset)
{
   int i = 0;
   *found = 0;
   for (i = 0; i < NUM_DEBUG_INSTRUMENTS; i++)
   {
      if (debug_instruments[i].sa == sa)
      {
         *found = 1;
         break;
      }
   }

   *offset = i;
}

void scsp_debug_add_instrument(u32 sa)
{
   int i = 0, found = 0, offset = 0;

   if (debug_instrument_pos >= NUM_DEBUG_INSTRUMENTS)
      return;

   scsp_debug_search_instruments(sa, &found, &offset);

   //new instrument discovered
   if (!found)
      debug_instruments[debug_instrument_pos++].sa = sa;
}

void scsp_debug_instrument_set_mute(u32 sa, int mute)
{
   int found = 0, offset = 0;
   scsp_debug_search_instruments(sa, &found, &offset);

   if (offset >= NUM_DEBUG_INSTRUMENTS)
      return;

   if (found)
      debug_instruments[offset].is_muted = mute;
}

int scsp_debug_instrument_check_is_muted(u32 sa)
{
   int found = 0, offset = 0;
   scsp_debug_search_instruments(sa, &found, &offset);

   if (offset >= NUM_DEBUG_INSTRUMENTS)
      return 0;

   if (found && debug_instruments[offset].is_muted)
      return 1;

   return 0;
}

void scsp_debug_instrument_get_data(int i, u32 * sa, int * is_muted)
{
   if(i >= NUM_DEBUG_INSTRUMENTS)
      return;

   *sa = debug_instruments[i].sa;
   *is_muted = debug_instruments[i].is_muted;
}

void scsp_debug_set_mode(int mode)
{
   new_scsp.debug_mode = mode;
}

void scsp_debug_instrument_clear()
{
   debug_instrument_pos = 0;
   memset(debug_instruments, 0, sizeof(struct DebugInstrument) * NUM_DEBUG_INSTRUMENTS);
}

void scsp_debug_get_envelope(int chan, int * env, int * state)
{
   *env = new_scsp.slots[chan].state.attenuation;
   *state = new_scsp.slots[chan].state.envelope;
}


// Extended debug API (Issue #73)



// Sample ring buffer for waveform display



void keyon(struct Slot * slot)
{
   if (slot->state.envelope == RELEASE )
   {
     slot->state.envelope = ATTACK;
      slot->state.sample_counter = 0;
      slot->state.step_count = 0;
      slot->state.sample_offset = 0;
      slot->state.envelope_steps_taken = 0;
      slot->state.lfo_pos = 0;
      slot->state.lfo_time_counter = 1; // non-zero so the first decrement triggers a reload
      slot->state.in_loop = 0;
      slot->state.backwards = 0;
      slot->state.eg_keyon_skip = 1; // scsp3 runs RunEG before key-on: no attack step this sample

      {
         // Attack starts at full attenuation, unless the effective attack rate is so fast that
         // it begins already at max volume (scsp3 RunSample key-on).
         unsigned key_eg_scale;
         if (slot->regs.krs == 0xf)
            key_eg_scale = 0;
         else
         {
            int v = (int)slot->regs.krs + (int)(slot->regs.oct ^ 8) - 8;
            key_eg_scale = (v < 0) ? 0 : (v > 0xf ? 0xf : v);
         }
         slot->state.attenuation = ((slot->regs.ar + key_eg_scale) >= 0x20) ? 0x000 : 0x280;
      }

      if ( !slot->regs.pcm8b && (slot->regs.sa&0x01) ) {
        slot->regs.sa &= 0xFFFFFE ;
      }

#if 0
      LOG("kx:%d kb:%d sbctl:%d ssctl:%d lpctl:%d pcm8b:%d"
        " sa:%X lsa:%d, lea:%d d2r:%d d1r:%d hold:%d"
        " ar:%d ls:%d krs:%d dl:%d rr:%d si:%d sd:%d tl:%X"
        " mdl:%d mdxsl:%d mdysl:%d oct:%d fns:%d re:%d lfof:%d"
        " plfows:%d plfos:%d alfows:%d alfos:%d isel:%d imxl:%d disdl:%d"
        " dipan:%d efsdl:%d efpan:%d",
        slot->regs.kx,
        slot->regs.kb,
        slot->regs.sbctl,
        slot->regs.ssctl,
        slot->regs.lpctl,
        slot->regs.pcm8b,
        slot->regs.sa,
        slot->regs.lsa,
        slot->regs.lea,
        slot->regs.d2r,
        slot->regs.d1r,
        slot->regs.hold,
        slot->regs.ar,
        slot->regs.ls,
        slot->regs.krs,
        slot->regs.dl,
        slot->regs.rr,
        slot->regs.si,
        slot->regs.sd,
        slot->regs.tl,
        slot->regs.mdl,
        slot->regs.mdxsl,
        slot->regs.mdysl,
        slot->regs.oct,
        slot->regs.fns,
        slot->regs.re,
        slot->regs.lfof,
        slot->regs.plfows,
        slot->regs.plfos,
        slot->regs.alfows,
        slot->regs.alfos,
        slot->regs.isel,
        slot->regs.imxl,
        slot->regs.disdl,
        slot->regs.dipan,
        slot->regs.efsdl,
        slot->regs.efpan);
#endif

      if (new_scsp.debug_mode)
         scsp_debug_add_instrument(slot->regs.sa);
   }
   //otherwise ignore
}

void keyoff(struct Slot * slot)
{
   change_envelope_state(slot, RELEASE);
}

void keyonex(struct Scsp *s)
{
   int channel;
   for (channel = 0; channel < 32; channel++)
   {
     if (s->slots[channel].regs.kb) {

       //if ( s->slots[channel].state.envelope == RELEASE) {
       //LOG("keyon %d", channel);
       //}
       keyon(&s->slots[channel]);
     }
     else {
       //if ( s->slots[channel].state.envelope != RELEASE) {
       //  LOG("keyoff %d state %d", channel, s->slots[channel].state.envelope );
       //}
       keyoff(&s->slots[channel]);
     }
   }
}

/* A level (0-7, 7 full) and a pan (bit 4 the side, the low 4 bits about 3 dB a
   step, 0xF off) as the two channels' volumes, 0x4000 = 1 (Mednafen's
   SDL_PAN_ToVolume). The pan halves the panned side each two steps; shifted by
   the whole pan value, it fell 6 dB a step. */
static void sdl_pan_volume(s32 *vol, unsigned level, unsigned pan)
{
   const int side = (pan & 0x10) ? 1 : 0;
   s32 base = level ? (0x80 << level) : 0;
   s32 panned = base >> ((pan & 0x0F) >> 1);
   if (pan & 1)
      panned -= panned >> 2;
   if ((pan & 0x0F) == 0x0F)
      panned = 0;
   vol[side] = panned;
   vol[!side] = base;
}

/* The master volume (MVOL) as a factor, 0x100 = 1: about 3 dB a step (Mednafen) */
static s32 master_volume(int mvol)
{
   s32 mv = 0x2 << (mvol >> 1);
   if (!(mvol & 1))
      mv -= mv >> 2;
   return mvol ? mv : 0;
}

/* The slot's output volumes after a write of its level or pan registers */
static void slot_volumes(struct Slot * slot)
{
   sdl_pan_volume(slot->dvol, slot->regs.disdl, slot->regs.dipan);
   sdl_pan_volume(slot->evol, slot->regs.efsdl, slot->regs.efpan);
}

void scsp_slot_write_byte(struct Scsp *s, u32 addr, u8 data)
{
   int slot_num = (addr >> 5) & 0x1f;
   struct Slot * slot = &s->slots[slot_num];
   u32 offset = (addr - (0x20 * slot_num));

   //SCSPLOG("Slot Write %d:%d \n", slot_num, addr);

   switch (offset)
   {
   case 0:
      slot->regs.kb = (data >> 3) & 1;//has to be done first

      if ((data >> 4) & 1) { //keyonex
        //SCSPLOG("KEY ON %d:1", slot_num);
        keyonex(s);
      }
 
      slot->regs.sbctl = (data >> 1) & 3;
      slot->regs.ssctl = (slot->regs.ssctl & 1) | ((data & 1) << 1);
      break;
   case 1:
      slot->regs.ssctl = (slot->regs.ssctl & 2) | ((data >> 7) & 1);
      slot->regs.lpctl = (data >> 5) & 3;
      slot->regs.pcm8b = (data >> 4) & 1;
      slot->regs.sa = (slot->regs.sa & 0xffff) | ((data & 0xf) << 16);
      break;
   case 2:
      slot->regs.sa = (slot->regs.sa & 0xf00ff) | (data << 8);
      break;
   case 3:
      slot->regs.sa = (slot->regs.sa & 0xfff00) | data;
      break;
   case 4:
      slot->regs.lsa = (slot->regs.lsa & 0x00ff) | (data << 8);
      break;
   case 5:
      slot->regs.lsa = (slot->regs.lsa & 0xff00) | data;
      break;
   case 6:
      slot->regs.lea = (slot->regs.lea & 0x00ff) | (data << 8);
      break;
   case 7:
      slot->regs.lea = (slot->regs.lea & 0xff00) | data;
      break;
   case 8:
      slot->regs.d2r = (data >> 3) & 0x1f;
      slot->regs.d1r = (slot->regs.d1r & 3) | ((data & 0x7) << 2);
      break;
   case 9:
      slot->regs.d1r = (slot->regs.d1r & 0x1c) | ((data >> 6) & 3);
      slot->regs.hold = (data >> 5) & 1;
      // scsp3 parity: use AR verbatim. The legacy "< 0x10 -> 0x10" (Darius Gaiden)
      // and "hold -> AR=0x1F" clamps force AR=0 held-attack slots to progress their
      // envelope; a self-modulating FM carrier then grows unbounded and buzzes. scsp3
      // keeps AR=0 (attack held at the key-on level) and models EGHOLD via AttackHold
      // at the output stage (op5: hold -> full volume during attack).
      slot->regs.ar = data & 0x1f;
      break;
   case 10:
      slot->regs.unknown1 = (data >> 7) & 1;
      slot->regs.ls = (data >> 6) & 1;
      slot->regs.krs = (data >> 2) & 0xf;
      slot->regs.dl = (slot->regs.dl & 0x7) | ((data & 3) << 3);
      break;
   case 11:
      slot->regs.dl = (slot->regs.dl & 0x18) | ((data >> 5) & 7);
      slot->regs.rr = data & 0x1f;
      break;
   case 12:
      slot->regs.unknown2 = (data >> 2) & 3;
      slot->regs.si = (data >> 1) & 1;
      slot->regs.sd = data & 1;
      break;
   case 13:
      slot->regs.tl = data;
      break;
   case 14:
      slot->regs.mdl = (data >> 4) & 0xf;
      slot->regs.mdxsl = (slot->regs.mdxsl & 0x3) | ((data & 0xf) << 2);
      break;
   case 15:
      slot->regs.mdxsl = (slot->regs.mdxsl & 0x3C) | ((data >> 6) & 3);
      slot->regs.mdysl = data & 0x3f;
      break;
   case 16:
      slot->regs.unknown3 = (data >> 7) & 1;
      slot->regs.shortwave = (data >> 7) & 1;
      slot->regs.oct = (data >> 3) & 0xf;
      slot->regs.unknown4 = (data >> 2) & 1;
      slot->regs.fns = (slot->regs.fns & 0xff) | ((data & 0x7) << 8);
      break;
   case 17:
      slot->regs.fns = (slot->regs.fns & 0x700) | data;
      break;
   case 18:
      slot->regs.re = (data >> 7) & 1;
      slot->regs.lfof = (data >> 2) & 0x1f;
      slot->regs.plfows = data & 3;
      break;
   case 19:
      slot->regs.plfos = (data >> 5) & 7;
      slot->regs.alfows = (data >> 3) & 3;
      slot->regs.alfos = data & 7;
      break;
   case 20:
      //nothing here
      break;
   case 21:
      slot->regs.unknown5 = (data >> 7) & 1;
      slot->regs.isel = (data >> 3) & 0xf;
      slot->regs.imxl = data & 7;
      break;
   case 22:
      slot->regs.disdl = (data >> 5) & 7;
      slot->regs.dipan = data & 0x1f;
      slot_volumes(slot);
      break;
   case 23:
      slot->regs.efsdl = (data >> 5) & 7;
      slot->regs.efpan = data & 0x1f;
      slot_volumes(slot);
      slot_volumes(slot);
//      if (slot_num == 16) {
//        printf("efsdl is updated %d", slot->regs.efsdl);
//      }
      break;
   default:
      break;
   }
}

u8 scsp_slot_read_byte(struct Scsp *s, u32 addr)
{
   int slot_num = (addr >> 5) & 0x1f;
   struct Slot * slot = &s->slots[slot_num];
   u32 offset = (addr - (0x20 * slot_num));
   u8 data = 0;

   switch (offset)
   {
   case 0:
      data |= slot->regs.kb << 3;
      data |= slot->regs.sbctl << 1;
      data |= (slot->regs.ssctl >> 1) & 1;
      break;
   case 1:
      data |= (slot->regs.ssctl & 1) << 7;
      data |= slot->regs.lpctl << 5;
      data |= slot->regs.pcm8b << 4;
      data |= (slot->regs.sa & 0xf0000) >> 16;
      break;
   case 2:
      data |= (slot->regs.sa & 0xff00) >> 8;
      break;
   case 3:
      data |= slot->regs.sa & 0xff;
      break;
   case 4:
      data |= (slot->regs.lsa & 0xff00) >> 8;
      break;
   case 5:
      data |= slot->regs.lsa & 0xff;
      break;
   case 6:
      data |= (slot->regs.lea & 0xff00) >> 8;
      break;
   case 7:
      data |= slot->regs.lea & 0xff;
      break;
   case 8:
      data |= slot->regs.d2r << 3;
      data |= slot->regs.d1r >> 2;
      break;
   case 9:
      data |= slot->regs.d1r << 6;
      data |= slot->regs.hold << 5;
      data |= slot->regs.ar;
      break;
   case 10:
      data |= slot->regs.unknown1 << 7;
      data |= slot->regs.ls << 6;
      data |= slot->regs.krs << 2;
      data |= slot->regs.dl >> 3;
      break;
   case 11:
      data |= slot->regs.dl << 5;
      data |= slot->regs.rr;
      break;
   case 12:
      data |= slot->regs.unknown2 << 2;
      data |= slot->regs.si << 1;
      data |= slot->regs.sd;
      break;
   case 13:
      data |= slot->regs.tl;
      break;
   case 14:
      data |= slot->regs.mdl << 4;
      data |= slot->regs.mdxsl >> 2;
      break;
   case 15:
      data |= slot->regs.mdxsl << 6;
      data |= slot->regs.mdysl;
      break;
   case 16:
      data |= slot->regs.unknown3 << 7;
      data |= slot->regs.oct << 3;
      data |= slot->regs.unknown4 << 2;
      data |= slot->regs.fns >> 8;
      break;
   case 17:
      data |= slot->regs.fns;
      break;
   case 18:
      data |= slot->regs.re << 7;
      data |= slot->regs.lfof << 2;
      data |= slot->regs.plfows;
      break;
   case 19:
      data |= slot->regs.plfos << 5;
      data |= slot->regs.alfows << 3;
      data |= slot->regs.alfos;
      break;
   case 20:
      //nothing
      break;
   case 21:
      data |= slot->regs.unknown5 << 7;
      data |= slot->regs.isel << 3;
      data |= slot->regs.imxl;
      break;
   case 22:
      data |= slot->regs.disdl << 5;
      data |= slot->regs.dipan;
      break;
   case 23:
      data |= slot->regs.efsdl << 5;
      data |= slot->regs.efpan;
      break;
   }

   return data;
}

void scsp_slot_write_word(struct Scsp *s, u32 addr, u16 data)
{
   int slot_num = (addr >> 5) & 0x1f;
   struct Slot * slot = &s->slots[slot_num];
   u32 offset = (addr - (0x20 * slot_num));

   //SCSPLOG("Slot Write %d:%d\n", slot_num, addr);

   switch (offset >> 1)
   {
   case 0:
      slot->regs.kb = (data >> 11) & 1;//has to be done before keyonex

      if (data & (1 << 12)){
        //SCSPLOG("KEY ON %d:2", slot_num);
        keyonex(s);
      }

      slot->regs.sbctl = (data >> 9) & 3;
      slot->regs.ssctl = (data >> 7) & 3;
      slot->regs.lpctl = (data >> 5) & 3;
      slot->regs.pcm8b = (data >> 4) & 1;
      slot->regs.sa = (slot->regs.sa & 0xffff) | ((data & 0xf) << 16);
      break;
   case 1:
      slot->regs.sa = (slot->regs.sa & 0xf0000) | data;
      break;
   case 2:
      slot->regs.lsa = data;
      break;
   case 3:
      slot->regs.lea = data;
      break;
   case 4:
      slot->regs.d2r = data >> 11;
      slot->regs.d1r = (data >> 6) & 0x1f;
      slot->regs.hold = (data >> 5) & 1;
      // scsp3 parity: use AR verbatim (see scsp_slot_write_byte case 9). The legacy
      // Darius Gaiden / EGHOLD clamps broke AR=0 held-attack FM carriers and buzzed.
      slot->regs.ar = data & 0x1f;
      break;
   case 5:
      slot->regs.unknown1 = (data >> 15) & 1;
      slot->regs.ls = (data >> 14) & 1;
      slot->regs.krs = (data >> 10) & 0xf;
      slot->regs.dl = (data >> 5) & 0x1f;
      slot->regs.rr = data & 0x1f;
      break;
   case 6:
      slot->regs.unknown2 = (data >> 10) & 3;
      slot->regs.si = (data >> 9) & 1;
      slot->regs.sd = (data >> 8) & 1;
      slot->regs.tl = data & 0xff;
      break;
   case 7:
      slot->regs.mdl = (data >> 12) & 0xf;
      slot->regs.mdxsl = (data >> 6) & 0x3f;
      slot->regs.mdysl = data & 0x3f;
      break;
   case 8:
      slot->regs.unknown3 = (data >> 15) & 1;
      slot->regs.shortwave = (data >> 15) & 1;
      slot->regs.unknown4 = (data >> 10) & 1;
      slot->regs.oct = (data >> 11) & 0xf;
      slot->regs.fns = data & 0x7ff;
      break;
   case 9:
      slot->regs.re = (data >> 15) & 1;
      slot->regs.lfof = (data >> 10) & 0x1f;
      slot->regs.plfows = (data >> 8) & 3;
      slot->regs.plfos = (data >> 5) & 7;
      slot->regs.alfows = (data >> 3) & 3;
      slot->regs.alfos = data & 7;
      break;
   case 10:
      slot->regs.unknown5 = (data >> 7) & 1;
      slot->regs.isel = (data >> 3) & 0xf;
      slot->regs.imxl = data & 7;
      break;
   case 11:
      slot->regs.disdl = (data >> 13) & 7;
      slot->regs.dipan = (data >> 8) & 0x1f;
      slot->regs.efsdl = (data >> 5) & 7;
      slot->regs.efpan = data & 0x1f;
      slot_volumes(slot);
      //if (slot_num == 16) {
        //printf("%d", slot->regs.efsdl);
      //}
      break;
   default:
      break;
   }
}

u16 scsp_slot_read_word(struct Scsp *s, u32 addr)
{
   int slot_num = (addr >> 5) & 0x1f;
   struct Slot * slot = &s->slots[slot_num];
   u32 offset = (addr - (0x20 * slot_num));
   u16 data = 0;

   switch (offset >> 1)
   {
   case 0:
      //keyonex not stored
      data |= slot->regs.kb << 11;
      data |= slot->regs.sbctl << 9;
      data |= slot->regs.ssctl << 7;
      data |= slot->regs.lpctl << 5;
      data |= slot->regs.pcm8b << 4;
      data |= (slot->regs.sa >> 16) & 0xf;
      break;
   case 1:
      data = slot->regs.sa & 0xffff;
      break;
   case 2:
      data = slot->regs.lsa;
      break;
   case 3:
      data = slot->regs.lea;
      break;
   case 4:
      data |= slot->regs.d2r << 11;
      data |= slot->regs.d1r << 6;
      data |= slot->regs.hold << 5;
      data |= slot->regs.ar;
      break;
   case 5:
      data |= slot->regs.unknown1 << 15;
      data |= slot->regs.ls << 14;
      data |= slot->regs.krs << 10;
      data |= slot->regs.dl << 5;
      data |= slot->regs.rr;
      break;
   case 6:
      data |= slot->regs.unknown2 << 10;
      data |= slot->regs.si << 9;
      data |= slot->regs.sd << 8;
      data |= slot->regs.tl;
      break;
   case 7:
      data |= slot->regs.mdl << 12;
      data |= slot->regs.mdxsl << 6;
      data |= slot->regs.mdysl;
      break;
   case 8:
      data |= slot->regs.unknown3 << 15;
      data |= slot->regs.oct << 11;
      data |= slot->regs.unknown4 << 10;
      data |= slot->regs.fns;
      break;
   case 9:
      data |= slot->regs.re << 15;
      data |= slot->regs.lfof << 10;
      data |= slot->regs.plfows << 8;
      data |= slot->regs.plfos << 5;
      data |= slot->regs.alfows << 3;
      data |= slot->regs.alfos;
      break;
   case 10:
      data |= slot->regs.unknown5 << 7;
      data |= slot->regs.isel << 3;
      data |= slot->regs.imxl;
      break;
   case 11:
      data |= slot->regs.disdl << 13;
      data |= slot->regs.dipan << 8;
      data |= slot->regs.efsdl << 5;
      data |= slot->regs.efpan;
      break;
   }
   return data;
}

void get_panning(int pan, int * pan_val_l, int * pan_val_r)
{
   if (pan & 0x10)
   {
      //negative values
      *pan_val_l = 0;
      *pan_val_r = pan & 0xf;
   }
   else
   {
      *pan_val_l = pan & 0xf;
      *pan_val_r = 0;
   }
}

int get_sdl_shift(int sdl)
{
   if (sdl == 0)
      return 16;//-infinity
   else return (7 - sdl);
}





void new_scsp_reset(struct Scsp* s)
{
   int slot_num;
   int backDebug = s->debug_mode;
   memset(s, 0, sizeof(struct Scsp));
   s->debug_mode = backDebug;
   new_scsp_noise_init();
   new_scsp_noise_base = 0;

   for (slot_num = 0; slot_num < 32; slot_num++)
   {
      s->slots[slot_num].state.attenuation = 0x3FF;
      s->slots[slot_num].state.envelope = RELEASE;
      s->slots[slot_num].state.num = slot_num;
   }

   fill_plfo_tables();
   fill_alfo_tables();

   new_scsp_outbuf_pos = 0;
   new_scsp_cycles = 0;
}


/* One sample: the effect DSP runs first, on the previous sample's mixes (as the chip and
   Mednafen order it), then the 32 slot steps (seven stages in a pipeline, each slot one stage
   behind the one before), each step adding its slot to the direct output and the DSP's mixes;
   then the DSP's effect outputs and the CD's inputs. Levels, pans and the master volume as
   Mednafen's. */
void generate_sample(struct Scsp * s, int rbp, int rbl, s16 * out_l, s16* out_r, int mvol, s16 cd_in_l, s16 cd_in_r)
{
   int step_num, i;
   s32 out[2] = { 0, 0 };
   u32 live = 0;

   /* the per-sample counter the envelope generator steps by */
   s->frame++;

   dsp_inf.set_rbl_rbp(rbl, rbp);
   dsp_inf.set_exts(cd_in_l, cd_in_r);
   dsp_inf.exec();

   /* The slots sounding: stages 1-5 do nothing for a slot at 0x3C0 or more but set its output
      to 0 (op5), and only a key on, between samples, brings one back, so a slot silent now
      stays silent through this call. The others' stages 1-4 are left out; the sound stack (op7)
      is written for every slot, its position counting the slots, and an output of 0 adds
      nothing to the mixes */
   for (i = 0; i < 32; i++)
      if (s->slots[i].state.attenuation < 0x3c0)
         live |= 1u << i;

   for (step_num = 0; step_num < 32; step_num++)
   {
      struct Slot *last = &s->slots[(step_num - 6) & 0x1f];
      const int s1 = (step_num - 1) & 0x1f, s2 = (step_num - 2) & 0x1f, s3 = (step_num - 3) & 0x1f;
      const int s4 = (step_num - 4) & 0x1f;
      /* The noise generator's steps: a slot reads its pitch LFO and its waveform at its own
         number, its amplitude LFO a step on. The stages below run 2 and 4 slots behind */
      const u32 noise_at = new_scsp_noise_base + step_num;

      if (live & (1u << step_num))
         op1(&s->slots[step_num], noise_at);     /* phase, pitch LFO */
      if (live & (1u << s1))
         op2(&s->slots[s1], s);                  /* address, modulation read */
      if (live & (1u << s2))
         op3(&s->slots[s2], noise_at + NOISE_PERIOD - 2);   /* waveform read */
      if (live & (1u << s3))
         op4(&s->slots[s3]);                     /* interpolation, envelope, amplitude LFO */
      if (live & (1u << s4))
         op5(&s->slots[s4], noise_at + NOISE_PERIOD - 3);   /* level 1, amplitude LFO */
      else
         s->slots[s4].state.output = 0;
      op6(&s->slots[(step_num - 5) & 0x1f], s);  /* level 2, sound stack write */
      op7(last, s);

      if (s->debug_mode && scsp_debug_instrument_check_is_muted(last->regs.sa))
         continue;

      if (last->state.output == 0)
         continue;
      out[0] += ((s32)last->state.output * last->dvol[0]) >> 14;
      out[1] += ((s32)last->state.output * last->dvol[1]) >> 14;
      if (last->regs.imxl)
         dsp_inf.set_mixs(last->regs.isel, (u32)(s32)(last->state.output >> (7 - last->regs.imxl)));
   }

   new_scsp_noise_base += 32;
   if (new_scsp_noise_base >= NOISE_PERIOD)
      new_scsp_noise_base -= NOISE_PERIOD;

   for (i = 0; i < 18; i++)   /* 16 and 17: the CD's inputs */
   {
      s32 e = (s16)dsp_inf.get_effect_out(i);
      out[0] += (e * s->slots[i].evol[0]) >> 14;
      out[1] += (e * s->slots[i].evol[1]) >> 14;
   }

   {
      extern int scsp_dac18b;
      const s32 mv = master_volume(mvol);
      s32 l = (out[0] * mv) >> 8, r = (out[1] * mv) >> 8;
      l = l > 32767 ? 32767 : l < -32768 ? -32768 : l;
      r = r > 32767 ? 32767 : r < -32768 ? -32768 : r;
      /* DAC18B: the 16-bit sum two bits up into the 18-bit DAC; taken back
         as 16 bits it wraps, as in Mednafen (games that set it were 4 times
         too quiet: Virtua Fighter 2's fights, Fighters Megamix) */
      if (scsp_dac18b)
      {
         l = (s16)(u16)((u32)l << 2);
         r = (s16)(u16)((u32)r << 2);
      }
      /* the analog output's level, as Mednafen's (x 27/32) */
      *out_l = (s16)((l * 27 + 16) >> 5);
      *out_r = (s16)((r * 27 + 16) >> 5);
   }
}
