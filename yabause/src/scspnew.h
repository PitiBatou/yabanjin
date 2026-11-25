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

/*! \file scspnew.h
    \brief d356's per-sample SCSP model: its types and the entry points the rest of the core calls.
*/

#ifndef SCSPNEW_H
#define SCSPNEW_H

#include "core.h"

enum EnvelopeStates
{
   ATTACK,
   DECAY1,
   DECAY2,
   RELEASE
};

struct SlotRegs
{
   u8 kx;
   u8 kb;
   u8 sbctl;
   u8 ssctl;
   u8 lpctl;
   u8 pcm8b;
   u32 sa;
   u16 lsa;
   u16 lea;
   u8 d2r;
   u8 d1r;
   u8 hold;
   u8 ar;
   u8 unknown1;
   u8 ls;
   u8 krs;
   u8 dl;
   u8 rr;
   u8 unknown2;
   u8 si;
   u8 sd;
   u16 tl;
   u8 mdl;
   u8 mdxsl;
   u8 mdysl;
   u8 unknown3;
   u8 oct;
   u8 unknown4;
   u16 fns;
   u8 shortwave; // register $08 bit15: short-wave wrap for small loops (scsp3 ShortWave)
   u8 re;
   u8 lfof;
   u8 plfows;
   u8 plfos;
   u8 alfows;
   u8 alfos;
   u8 unknown5;
   u8 isel;
   u8 imxl;
   u8 disdl;
   u8 dipan; 
   u8 efsdl;
   u8 efpan;
};

struct SlotState
{
   u16 wave;
   int backwards;
   enum EnvelopeStates envelope;
   s16 output;
   u16 attenuation;
   int step_count;
   u32 sample_counter;
   u32 envelope_steps_taken;
   s32 waveform_phase_value;
   s32 sample_offset;
   u32 read_addr;        /* the waveform address of the last sample read (16 bits; the monitor's CA) */
   u32 lfo_counter;
   u32 lfo_pos;          // doubles as the 8-bit LFOCounter for the scsp3-style LFO

   // 6-bit sub-sample fraction (sia) captured in op2 for linear interpolation in op3
   u32 sample_frac;

   // Down-counter that paces LFOCounter advance (scsp3 LFOTimeCounter)
   u32 lfo_time_counter;

   // Playback has reached the loop start (scsp3 InLoop); used for LPSLNK attack->decay link
   int in_loop;

   // Set on key-on so op4 skips the envelope step for the key-on sample: scsp3 runs RunEG before
   // executing the key-on, so the key-on sample itself never advances the attack (else the
   // envelope runs one step ahead of scsp3 from the very first sample of every note).
   int eg_keyon_skip;

   // Phase fraction captured BEFORE op1 adds this sample's increment. scsp3 reads the waveform with
   // the pre-increment phase, so op2 uses this (not the post-increment fraction) for interpolation.
   u32 read_phase_frac;

   // Raw sample index (sample_offset + FM offset) before ShortWaveMask, used by op3
   s32 wave_index;

   int num;
   int is_muted;
};

struct Slot
{
   //registers
   struct SlotRegs regs;

   //internal state
   struct SlotState state;

   /* the direct and effect outputs' volumes (left, right; 0x4000 = 1), kept
      from DISDL/DIPAN and EFSDL/EFPAN as they are written */
   s32 dvol[2], evol[2];
};

struct Scsp
{
   // scsp3 modulation ring (SoundStack[64]): op7 commits each slot's output here through the
   // 4-sample delay line below; op2 reads the FM modulator taps from it.
   u16 sound_stack[64];
   struct Slot slots[32];

   int debug_mode;

   // scsp3 SoundStackDelayer[4]: 4-sample delay line for the modulation ring.
   s16 sound_stack_delayer[4];
   // Free-running counter incremented once per op7, tracking scsp3's GlobalCounter
   // (GC == 32*sample + slot). op7 writes/inhibits via GC; op2 reads via (GC + 5) to absorb the
   // 5-stage op2->op7 pipeline gap.
   // NOTE: a residual parity-phase skew in this ring leaves FM cross-modulation with a Nyquist
   // buzz; resolving it (correcting the delayer's parity placement) is tracked as a follow-up.
   u32 global_counter;
   u32 frame;
};

struct PlfoTables
{
   s8 saw_table[256];
   s8 square_table[256];
   s8 tri_table[256];
   s8 noise_table[256];
};

struct AlfoTables
{
   u8 saw_table[256];
   u8 square_table[256];
   u8 tri_table[256];
   u8 noise_table[256];
};

extern int new_scsp_outbuf_pos;
extern s32 new_scsp_outbuf_l[900];
extern s32 new_scsp_outbuf_r[900];
extern int new_scsp_cycles;
extern struct Scsp new_scsp;

void new_scsp_reset(struct Scsp* s);
void scsp_slot_write_byte(struct Scsp *s, u32 addr, u8 data);
u8 scsp_slot_read_byte(struct Scsp *s, u32 addr);
void scsp_slot_write_word(struct Scsp *s, u32 addr, u16 data);
u16 scsp_slot_read_word(struct Scsp *s, u32 addr);
void generate_sample(struct Scsp * s, int rbp, int rbl, s16 * out_l, s16* out_r, int mvol, s16 cd_in_l, s16 cd_in_r);

#endif
