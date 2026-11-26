/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  Copyright 2015 Theo Berkau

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

#include "scsp.h"
#include "scspdsp.h"
#include "scsp_dsp_a64.h"

struct ScspDsp scsp_dsp;

struct ScspDspInterface dsp_inf;


//saturate 24 bit signed integer
static INLINE s32 saturate_24(s32 value)
{
   if (value > 8388607)
      value = 8388607;

   if (value < (-8388608))
      value = (-8388608);

   return value;
}

/* One step as the hardware runs it, the reference for dsp_fast_exec (which
   runs the program instead; dspbench in the workbench compares the two) */
void ScspDspExec(struct ScspDsp* dsp, int addr, u8 * sound_ram)
{
   u16* sound_ram_16 = (u16*)sound_ram;
   u64 mul_temp = 0;
   int nofl = 0;
   u32 x_temp = 0;
   s32 y_extended = 0;
   union ScspDspInstruction instruction;
   u32 address = 0;
   s32 shift_temp = 0;
   instruction.all = scsp_dsp.mpro[addr];

   nofl = (instruction.all >> 8) & 1;

   if (instruction.part.ira <= 0x1f)
      dsp->inputs = dsp->mems[instruction.part.ira & 0x1f];
   else if (instruction.part.ira >= 0x20 && instruction.part.ira <= 0x2f)
      dsp->inputs = ((s32)((u32)dsp->mixs[instruction.part.ira - 0x20] << 12)) >> 8;   /* MIXS wraps at 20 bits */
   else if (instruction.part.ira == 0x30 || instruction.part.ira == 0x31)
      dsp->inputs = dsp->exts[(instruction.part.ira - 0x30) & 1] * 256;   /* 16 bits into the 24-bit inputs (Mednafen: EXTS << 8) */

   if (instruction.part.iwt)
      dsp->mems[instruction.part.iwa] = dsp->mrd_value;

   if (instruction.part.bsel == 0)
   {
      s32 temp_val = dsp->temp[(instruction.part.tra + dsp->mdec_ct) & 0x7f];

      if (temp_val & 0x800000)
         temp_val |= 0x3000000;//sign extend to 26 bits

      dsp->b = temp_val;
   }
   else if (instruction.part.bsel == 1)
      dsp->b = dsp->acc;

   if (instruction.part.negb)
      dsp->b = 0 - dsp->b;

   if (instruction.part.zero)
      dsp->b = 0;

   if (instruction.part.xsel == 0)
      dsp->x = dsp->temp[(instruction.part.tra + dsp->mdec_ct) & 0x7f];
   else if (instruction.part.xsel == 1)
      dsp->x = dsp->inputs;

   if (instruction.part.ysel == 0)
      dsp->y = dsp->frc_reg;
   else if (instruction.part.ysel == 1)
   {
      dsp->y = dsp->coef[instruction.part.coef];

      if (dsp->coef[instruction.part.coef] & 0x8000)
         dsp->y |= 0xE000;
   }
   else if (instruction.part.ysel == 2)
      dsp->y = (dsp->y_reg >> 11) & 0x1FFF;
   else if (instruction.part.ysel == 3)
      dsp->y = (dsp->y_reg >> 4) & 0xFFF;

   y_extended = dsp->y;

   if (dsp->y & (1 << 12))
      y_extended |= 0xffffe000;

   if (instruction.part.yrl)
      dsp->y_reg = dsp->inputs;

   shift_temp = 0;

   if (instruction.part.shift == 0)
      shift_temp = saturate_24(dsp->acc);
   else if (instruction.part.shift == 1)
      shift_temp = saturate_24(dsp->acc * 2);
   else if (instruction.part.shift == 2)
      shift_temp = (dsp->acc * 2) & 0xffffff;
   else if (instruction.part.shift == 3)
      shift_temp = dsp->acc & 0xffffff;

   if (instruction.part.ewt)
      dsp->efreg[instruction.part.ewa] = (shift_temp >> 8) & 0xffff;

   x_temp = dsp->x;

   if (dsp->x & 0x800000)
      x_temp |= 0xff000000;

   mul_temp = (u64)(s32)x_temp * (u64)y_extended;//prevent clipping
   dsp->acc = (mul_temp >> 12) + dsp->b;
   dsp->mul_out = (mul_temp >> 12);

   /* the accumulator is 26 bits; the shifter saturates it to 24 (Mednafen, Ymir) */
   dsp->acc &= 0x3ffffff;

   if (dsp->acc & 0x2000000)
      dsp->acc |= 0xfc000000;

   if (instruction.part.twt)
      dsp->temp[(instruction.part.twa + dsp->mdec_ct) & 0x7f] = shift_temp & 0xffffff;

   dsp->shifted = dsp->acc & 0x3ffffff;

   if (instruction.part.frcl)
   {
      if (instruction.part.shift == 3)
         dsp->frc_reg = shift_temp & 0xFFF;
      else
         dsp->frc_reg = (shift_temp >> 11) & 0x1FFF;
   }

   address = dsp->madrs[instruction.part.masa];

   if (instruction.part.table == 0)
      address += dsp->mdec_ct;

   if (instruction.part.adreb)
      address += (u32)((s32)(dsp->adrs_reg << 20) >> 20);   /* ADRS is a signed 12-bit offset */

   if (instruction.part.nxadr)
      address += 1;

   if (instruction.part.table == 0)
   {
      if (dsp->rbl == 0)
         address &= 0x1fff;
      else if (dsp->rbl == 1)
         address &= 0x3fff;
      else if (dsp->rbl == 2)
         address &= 0x7fff;
      else if (dsp->rbl == 3)
         address &= 0xffff;
   }
   else if (instruction.part.table == 1)
      address &= 0xffff;

   address += (dsp->rbp << 11) * 2;

   /* The address is 19 bits of words; sound RAM is the lower 0x40000: past
      it a read gives 0 and a write is dropped, as in Mednafen (it indexed up
      to 0x7FFFF words, past the 512 KB buffer, and wrote unmasked) */
   if (dsp->need_read)
   {
      u16 temp = (dsp->io_addr & 0x40000) ? 0 : sound_ram_16[dsp->io_addr & 0x3ffff];
      if (dsp->need_nofl)
         dsp->mrd_value = temp << 8;
      else
         dsp->mrd_value = float_to_int(temp) & 0xffffff;
      dsp->need_read = 0;
      dsp->need_nofl = 0;
   }

   if (dsp->need_write)
   {
      if (!(dsp->io_addr & 0x40000))
         sound_ram_16[dsp->io_addr & 0x3ffff] = dsp->write_data;
      dsp->need_write = 0;
   }

   dsp->io_addr = address & 0x7ffff;

   if (instruction.part.mrd)
   {
      dsp->need_read = 1;
      dsp->need_nofl = nofl;
   }

   if (instruction.part.mwt)
   {
      dsp->need_write = 1;
      if (nofl)
         dsp->write_data = shift_temp >> 8;
      else
         dsp->write_data = int_to_float(shift_temp);
   }

   if (instruction.part.adrl)
   {
      if (instruction.part.shift == 3)
         dsp->adrs_reg = (shift_temp >> 12) & 0xFFF;
      else
         dsp->adrs_reg = (u32)((s32)((u32)dsp->inputs << 8) >> 24) & 0xFFF;   /* INPUTS sign-extended from 24 bits */
   }
}

//sign extended to 32 bits instead of 24
s32 float_to_int(u16 f_val)
{
   u32 sign = (f_val >> 15) & 1;
   u32 sign_inverse = (!sign) & 1;
   u32 exponent = (f_val >> 11) & 0xf;
   u32 mantissa = f_val & 0x7FF;

   s32 ret_val = sign << 31;

   if (exponent > 11)
   {
      exponent = 11;
      ret_val |= (sign << 30);
   }
   else
      ret_val |= (sign_inverse << 30);

   ret_val |= mantissa << 19;

   ret_val = ret_val >> (exponent + (1 << 3));

   return ret_val;
}

u32 int_to_float(u32 i_val)
{
   u32 sign = (i_val >> 23) & 1;
   u32 exponent = 0;

   if (sign != 0)
      i_val = (~i_val) & 0x7FFFFF;

   if (i_val <= 0x1FFFF)
   {
      i_val *= 64;
      exponent += 0x3000;
   }

   if (i_val <= 0xFFFFF)
   {
      i_val *= 8;
      exponent += 0x1800;
   }

   if (i_val <= 0x3FFFFF)
   {
      i_val *= 2;
      exponent += 0x800;
   }

   if (i_val <= 0x3FFFFF)
   {
      i_val *= 2;
      exponent += 0x800;
   }

   if (i_val <= 0x3FFFFF)
      exponent += 0x800;

   i_val >>= 11;
   i_val &= 0x7ff;
   i_val |= exponent;

   if (sign != 0)
      i_val ^= (0x7ff | (1 << 15));

   return i_val;
}

/* The program decoded once (dsp_decode, after MPRO changes): its fields
   unpacked per step, and each run of all-zero steps kept as one. A zero
   step writes nothing; it sets INPUTS from MEMS[0] and ACC from TEMP and
   FRC, which zero steps leave alone, so a run leaves the state one step
   leaves. Its memory access hand-over (a read or write started the step
   before) happens in the first step of the run either way. */
static struct DspStep dsp_steps[128];
static int dsp_nsteps, dsp_dirty = 1;
/* the decoded program recompiled (scsp_dsp_a64.c), or NULL */
static ScspDspJitFn dsp_jit;

static void dsp_decode(const struct ScspDsp *dsp)
{
   int i;
   dsp_nsteps = 0;
   for (i = 0; i < 128; i++)
   {
      union ScspDspInstruction in;
      struct DspStep *st;
      in.all = dsp->mpro[i];
      if (in.all == 0 && i > 0 && dsp->mpro[i - 1] == 0)
         continue;
      st = &dsp_steps[dsp_nsteps++];
      st->flags = (in.part.iwt ? DSP_IWT : 0) | (in.part.bsel ? DSP_BSEL : 0) |
                  (in.part.negb ? DSP_NEGB : 0) | (in.part.zero ? DSP_ZERO : 0) |
                  (in.part.xsel ? DSP_XSEL : 0) | (in.part.yrl ? DSP_YRL : 0) |
                  (in.part.ewt ? DSP_EWT : 0) | (in.part.twt ? DSP_TWT : 0) |
                  (in.part.frcl ? DSP_FRCL : 0) | (in.part.table ? DSP_TABLE : 0) |
                  (in.part.adreb ? DSP_ADREB : 0) | (in.part.nxadr ? DSP_NXADR : 0) |
                  (in.part.mrd ? DSP_MRD : 0) | (in.part.mwt ? DSP_MWT : 0) |
                  (((in.all >> 8) & 1) ? DSP_NOFL : 0) | (in.part.adrl ? DSP_ADRL : 0);
      if (in.part.ira <= 0x1f)
      {
         st->ira_kind = 0;
         st->ira_idx = in.part.ira & 0x1f;
      }
      else if (in.part.ira <= 0x2f)
      {
         st->ira_kind = 1;
         st->ira_idx = in.part.ira - 0x20;
      }
      else if (in.part.ira <= 0x31)
      {
         st->ira_kind = 2;
         st->ira_idx = in.part.ira & 1;
      }
      else
      {
         st->ira_kind = 3;
         st->ira_idx = 0;
      }
      st->iwa = in.part.iwa;
      st->tra = in.part.tra;
      st->twa = in.part.twa;
      st->coef = in.part.coef;
      st->ewa = in.part.ewa;
      st->masa = in.part.masa;
      st->ysel = in.part.ysel;
      st->shift = in.part.shift;
   }
}

/* One sample of the decoded program: ScspDspExec's steps, with the
   registers in locals for the whole sample */
static void dsp_fast_exec(struct ScspDsp *dsp, u8 *sound_ram)
{
   u16 *const ram16 = (u16 *)sound_ram;
   const u32 mdec = dsp->mdec_ct;
   const u32 rbl_mask = (0x2000u << (dsp->rbl & 3)) - 1;
   const u32 rbase = (u32)(dsp->rbp << 11) * 2;
   s32 inputs = dsp->inputs, acc = dsp->acc, y_reg = dsp->y_reg, b = dsp->b, x = dsp->x;
   u32 frc = dsp->frc_reg, adrs = dsp->adrs_reg, mrd_value = dsp->mrd_value, io_addr = dsp->io_addr;
   int need_read = dsp->need_read, need_nofl = dsp->need_nofl, need_write = dsp->need_write;
   u16 write_data = dsp->write_data;
   s16 y = dsp->y;
   s32 mul_out = dsp->mul_out;
   int k;

   for (k = 0; k < dsp_nsteps; k++)
   {
      const struct DspStep *const st = &dsp_steps[k];
      const u32 f = st->flags;
      s32 t, ye, shift_temp;
      u32 xt;
      s64 mul;

      switch (st->ira_kind)
      {
         case 0: inputs = dsp->mems[st->ira_idx]; break;
         case 1: inputs = ((s32)((u32)dsp->mixs[st->ira_idx] << 12)) >> 8; break;
         case 2: inputs = dsp->exts[st->ira_idx] * 256; break;   /* EXTS << 8, as Mednafen */
         default: break;
      }

      if (f & DSP_IWT)
         dsp->mems[st->iwa] = mrd_value;

      t = dsp->temp[(st->tra + mdec) & 0x7f];
      if (f & DSP_BSEL)
         b = acc;
      else
      {
         b = t;
         if (b & 0x800000)
            b |= 0x3000000;
      }
      if (f & DSP_NEGB)
         b = 0 - b;
      if (f & DSP_ZERO)
         b = 0;

      x = (f & DSP_XSEL) ? inputs : t;

      switch (st->ysel)
      {
         case 0: y = frc; break;
         case 1:
         {
            const u16 c = dsp->coef[st->coef];
            y = c;
            if (c & 0x8000)
               y |= 0xE000;
            break;
         }
         case 2: y = (y_reg >> 11) & 0x1FFF; break;
         default: y = (y_reg >> 4) & 0xFFF; break;
      }
      ye = y;
      if (y & (1 << 12))
         ye |= 0xffffe000;

      if (f & DSP_YRL)
         y_reg = inputs;

      switch (st->shift)
      {
         case 0: shift_temp = saturate_24(acc); break;
         case 1: shift_temp = saturate_24(acc * 2); break;
         case 2: shift_temp = (acc * 2) & 0xffffff; break;
         default: shift_temp = acc & 0xffffff; break;
      }

      if (f & DSP_EWT)
         dsp->efreg[st->ewa] = (shift_temp >> 8) & 0xffff;

      xt = x;
      if (x & 0x800000)
         xt |= 0xff000000;
      mul = (s64)(s32)xt * (s64)ye;
      mul_out = (s32)(u32)((u64)mul >> 12);
      acc = (s32)((u32)((u64)mul >> 12) + (u32)b);
      acc &= 0x3ffffff;
      if (acc & 0x2000000)
         acc |= 0xfc000000;

      if (f & DSP_TWT)
         dsp->temp[(st->twa + mdec) & 0x7f] = shift_temp & 0xffffff;

      if (f & DSP_FRCL)
         frc = (st->shift == 3) ? (u32)(shift_temp & 0xFFF) : (u32)((shift_temp >> 11) & 0x1FFF);

      /* the access the step before started; the address only matters to a
         step that starts one */
      if (need_read)
      {
         const u16 v = (io_addr & 0x40000) ? 0 : ram16[io_addr & 0x3ffff];
         mrd_value = need_nofl ? (u32)v << 8 : (u32)(float_to_int(v) & 0xffffff);
         need_read = need_nofl = 0;
      }
      if (need_write)
      {
         if (!(io_addr & 0x40000))
            ram16[io_addr & 0x3ffff] = write_data;
         need_write = 0;
      }

      if (f & (DSP_MRD | DSP_MWT))
      {
         u32 address = dsp->madrs[st->masa];
         if (!(f & DSP_TABLE))
            address += mdec;
         if (f & DSP_ADREB)
            address += (u32)((s32)(adrs << 20) >> 20);
         if (f & DSP_NXADR)
            address += 1;
         address &= (f & DSP_TABLE) ? 0xffff : rbl_mask;
         address += rbase;
         io_addr = address & 0x7ffff;
         if (f & DSP_MRD)
         {
            need_read = 1;
            need_nofl = (f & DSP_NOFL) != 0;
         }
         if (f & DSP_MWT)
         {
            need_write = 1;
            write_data = (f & DSP_NOFL) ? (u16)(shift_temp >> 8) : (u16)int_to_float(shift_temp);
         }
      }

      if (f & DSP_ADRL)
         adrs = (st->shift == 3) ? (u32)((shift_temp >> 12) & 0xFFF) : (u32)((s32)((u32)inputs << 8) >> 24) & 0xFFF;
   }

   dsp->inputs = inputs; dsp->acc = acc; dsp->y_reg = y_reg; dsp->b = b; dsp->x = x; dsp->y = y;
   dsp->frc_reg = frc; dsp->adrs_reg = adrs; dsp->mrd_value = mrd_value; dsp->io_addr = io_addr;
   dsp->need_read = need_read; dsp->need_nofl = need_nofl; dsp->need_write = need_write;
   dsp->write_data = write_data; dsp->mul_out = mul_out;
   dsp->shifted = acc & 0x3ffffff;
}

void int_set_mpro(u64 input, u32 addr)
{
   scsp_dsp.mpro[addr] = input;
   dsp_dirty = 1;
}

/* The program in scsp_dsp changed as a whole (a state loaded): decoded and
   recompiled again before the next sample */
void scsp_dsp_program_changed(void)
{
   dsp_dirty = 1;
}

void int_set_coef(u32 input, u32 addr)
{
   scsp_dsp.coef[addr] = input;
}

void int_set_madrs(u32 input, u32 addr)
{
   scsp_dsp.madrs[addr] = input;
}

int ScspDspAssembleGetValue(char* instruction)
{
   char temp[512] = { 0 };
   int value = 0;
   sscanf(instruction, "%s %d", temp, &value);
   return value;
}

u64 ScspDspAssembleLine(char* line)
{
   union ScspDspInstruction instruction = { 0 };

   char* temp = NULL;

   if ((temp = strstr(line, "tra")))
   {
      instruction.part.tra = ScspDspAssembleGetValue(temp);
   }

   if (strstr(line, "twt"))
   {
      instruction.part.twt = 1;
   }

   if ((temp = strstr(line, "twa")))
   {
      instruction.part.twa = ScspDspAssembleGetValue(temp);
   }

   if (strstr(line, "xsel"))
   {
      instruction.part.xsel = 1;
   }

   if ((temp = strstr(line, "ysel")))
   {
      instruction.part.ysel = ScspDspAssembleGetValue(temp);
   }

   if ((temp = strstr(line, "ira")))
   {
      instruction.part.ira = ScspDspAssembleGetValue(temp);
   }

   if (strstr(line, "iwt"))
   {
      instruction.part.iwt = 1;
   }

   if ((temp = strstr(line, "iwa")))
   {
      instruction.part.iwa = ScspDspAssembleGetValue(temp);
   }

   if (strstr(line, "table"))
   {
      instruction.part.table = 1;
   }

   if (strstr(line, "mwt"))
   {
      instruction.part.mwt = 1;
   }

   if (strstr(line, "mrd"))
   {
      instruction.part.mrd = 1;
   }

   if (strstr(line, "ewt"))
   {
      instruction.part.ewt = 1;
   }

   if ((temp = strstr(line, "ewa")))
   {
      instruction.part.ewa = ScspDspAssembleGetValue(temp);
   }

   if (strstr(line, "adrl"))
   {
      instruction.part.adrl = 1;
   }

   if (strstr(line, "frcl"))
   {
      instruction.part.frcl = 1;
   }

   if ((temp = strstr(line, "shift")))
   {
      instruction.part.shift = ScspDspAssembleGetValue(temp);
   }

   if (strstr(line, "yrl"))
   {
      instruction.part.yrl = 1;
   }

   if (strstr(line, "negb"))
   {
      instruction.part.negb = 1;
   }

   if (strstr(line, "zero"))
   {
      instruction.part.zero = 1;
   }

   if (strstr(line, "bsel"))
   {
      instruction.part.bsel = 1;
   }

   if (strstr(line, "nofl"))
   {
      instruction.part.nofl = 1;
   }

   if ((temp = strstr(line, "coef")))
   {
      instruction.part.coef = ScspDspAssembleGetValue(temp);
   }

   if ((temp = strstr(line, "masa")))
   {
      instruction.part.masa = ScspDspAssembleGetValue(temp);
   }

   if (strstr(line, "adreb"))
   {
      instruction.part.adreb = 1;
   }

   if (strstr(line, "nxadr"))
   {
      instruction.part.adreb = 1;
   }

   if (strstr(line, "nop"))
   {
      instruction.all = 0;
   }

   return instruction.all;
}

void ScspDspAssembleFromFile(char * filename, u64* output)
{
   int i;
   char line[1024] = { 0 };

   FILE * fp = fopen(filename, "r");

   if (!fp)
   {
      return;
   }

   for (i = 0; i < 128; i++)
   {
      char * result = fgets(line, sizeof(line), fp);
      output[i] = ScspDspAssembleLine(line);
   }
   fclose(fp);
}

void ScspDspDisasm(u8 addr, char *outstring)
{
   union ScspDspInstruction instruction;

   instruction.all = scsp_dsp.mpro[addr];

   sprintf(outstring, "%02X: ", addr);
   outstring += strlen(outstring);

   if (instruction.all == 0)
   {
      sprintf(outstring, "nop ");
      outstring += strlen(outstring);
      return;
   }

   if (instruction.part.nofl)
   {
      sprintf(outstring, "nofl ");
      outstring += strlen(outstring);
   }

   if (instruction.part.coef)
   {
      sprintf(outstring, "coef %02X ", (unsigned int)(instruction.part.coef & 0x3F));
      outstring += strlen(outstring);
   }

   if (instruction.part.masa)
   {
      sprintf(outstring, "masa %02X ", (unsigned int)(instruction.part.masa & 0x1F));
      outstring += strlen(outstring);
   }

   if (instruction.part.adreb)
   {
      sprintf(outstring, "adreb ");
      outstring += strlen(outstring);
   }

   if (instruction.part.nxadr)
   {
      sprintf(outstring, "nxadr ");
      outstring += strlen(outstring);
   }

   if (instruction.part.table)
   {
      sprintf(outstring, "table ");
      outstring += strlen(outstring);
   }

   if (instruction.part.mwt)
   {
      sprintf(outstring, "mwt ");
      outstring += strlen(outstring);
   }

   if (instruction.part.mrd)
   {
      sprintf(outstring, "mrd ");
      outstring += strlen(outstring);
   }

   if (instruction.part.ewt)
   {
      sprintf(outstring, "ewt ");
      outstring += strlen(outstring);
   }

   if (instruction.part.ewa)
   {
      sprintf(outstring, "ewa %01X ", (unsigned int)(instruction.part.ewa & 0xf));
      outstring += strlen(outstring);
   }

   if (instruction.part.adrl)
   {
      sprintf(outstring, "adrl ");
      outstring += strlen(outstring);
   }

   if (instruction.part.frcl)
   {
      sprintf(outstring, "frcl ");
      outstring += strlen(outstring);
   }

   if (instruction.part.shift)
   {
      sprintf(outstring, "shift %d ", (int)(instruction.part.shift & 3));
      outstring += strlen(outstring);
   }

   if (instruction.part.yrl)
   {
      sprintf(outstring, "yrl ");
      outstring += strlen(outstring);
   }

   if (instruction.part.negb)
   {
      sprintf(outstring, "negb ");
      outstring += strlen(outstring);
   }

   if (instruction.part.zero)
   {
      sprintf(outstring, "zero ");
      outstring += strlen(outstring);
   }

   if (instruction.part.bsel)
   {
      sprintf(outstring, "bsel ");
      outstring += strlen(outstring);
   }

   if (instruction.part.xsel)
   {
      sprintf(outstring, "xsel ");
      outstring += strlen(outstring);
   }

   if (instruction.part.ysel)
   {
      sprintf(outstring, "ysel %d ", (int)(instruction.part.ysel & 3));
      outstring += strlen(outstring);
   }

   if (instruction.part.ira)
   {
      sprintf(outstring, "ira %02X ", (int)(instruction.part.ira & 0x3F));
      outstring += strlen(outstring);
   }

   if (instruction.part.iwt)
   {
      sprintf(outstring, "iwt ");
      outstring += strlen(outstring);
   }

   if (instruction.part.iwa)
   {
      sprintf(outstring, "iwa %02X ", (unsigned int)(instruction.part.iwa & 0x1F));
      outstring += strlen(outstring);
   }

   if (instruction.part.tra)
   {
      sprintf(outstring, "tra %02X ", (unsigned int)(instruction.part.tra & 0x7F));
      outstring += strlen(outstring);
   }

   if (instruction.part.twt)
   {
      sprintf(outstring, "twt ");
      outstring += strlen(outstring);
   }

   if (instruction.part.twa)
   {
      sprintf(outstring, "twa %02X ", (unsigned int)(instruction.part.twa & 0x7F));
      outstring += strlen(outstring);
   }

   if (instruction.part.unknown)
   {
      sprintf(outstring, "unknown ");
      outstring += strlen(outstring);
   }

   if (instruction.part.unknown2)
   {
      sprintf(outstring, "unknown2 ");
      outstring += strlen(outstring);
   }

   if (instruction.part.unknown3)
   {
      sprintf(outstring, "unknown3 %d", (int)(instruction.part.unknown3 & 3));
      outstring += strlen(outstring);
   }
}

void ScspDspDisassembleToFile(char * filename)
{
   int i;
   FILE * fp = fopen(filename, "w");

   if (!fp)
   {
      return;
   }

   for (i = 0; i < 128; i++)
   {
      char output[1024] = { 0 };
      ScspDspDisasm(i, output);
      fprintf(fp, "%s\n", output);
   }

   fclose(fp);
}

void int_set_rbl_rbp(u32 rbl, u32 rbp)
{
   scsp_dsp.rbl = rbl;
   scsp_dsp.rbp = rbp;
}

void int_set_exts(u32 l, u32 r)
{
   scsp_dsp.exts[0] = l;
   scsp_dsp.exts[1] = r;
}

void int_set_mixs(u32 i, u32 data)
{
   scsp_dsp.mixs[i] += data << 4;

}

u32 int_get_effect_out(int i)
{
   if (i < 16)
      return scsp_dsp.efreg[i];
   else if (i == 16)
      return scsp_dsp.exts[0];
   else if (i == 17)
      return scsp_dsp.exts[1];

   return 0;
}

u32 int_get_coef(u32 addr)
{
   return scsp_dsp.coef[addr];
}

u32 int_get_exts(u32 addr)
{
   return scsp_dsp.exts[addr];
}

u32 int_get_madrs(u32 addr)
{
   return scsp_dsp.madrs[addr];
}

u32 int_get_mems(u32 addr)
{
   return scsp_dsp.mems[addr];
}

u64 int_get_mpro(u32 addr)
{
   return scsp_dsp.mpro[addr];
}

void scsp_dsp_int_exec()
{
   int i;

   if (dsp_dirty)
   {
      dsp_decode(&scsp_dsp);
      dsp_jit = ScspDspJitCompile(dsp_steps, dsp_nsteps);
      dsp_dirty = 0;
   }
   if (dsp_jit && scsp_dsp_jit_on)
      dsp_jit(&scsp_dsp, (u16 *)SoundRam);
   else
      dsp_fast_exec(&scsp_dsp, SoundRam);

   scsp_dsp.mdec_ct--;

   for (i = 0; i < 16; i++)
      scsp_dsp.mixs[i] = 0;
}

void scsp_dsp_int_init()
{
   memset(&scsp_dsp, 0, sizeof(struct ScspDsp));
   dsp_dirty = 1;

   dsp_inf.get_effect_out = int_get_effect_out;
   dsp_inf.set_coef = int_set_coef;
   dsp_inf.set_exts = int_set_exts;
   dsp_inf.set_madrs = int_set_madrs;
   dsp_inf.set_mixs = int_set_mixs;
   dsp_inf.set_mpro = int_set_mpro;
   dsp_inf.set_rbl_rbp = int_set_rbl_rbp;
   dsp_inf.get_coef = int_get_coef;
   dsp_inf.get_exts = int_get_exts;
   dsp_inf.get_madrs = int_get_madrs;
   dsp_inf.get_mems = int_get_mems;
   dsp_inf.get_mpro = int_get_mpro;
   dsp_inf.exec = scsp_dsp_int_exec;
}

