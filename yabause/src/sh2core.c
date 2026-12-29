/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  Copyright 2003-2005 Guillaume Duhamel
    Copyright 2004-2005, 2013 Theo Berkau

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

/*! \file sh2core.c
    \brief SH2 shared emulation functions.
*/

#include <stdlib.h>
#include "sh2core.h"
#include "sh2divu.h"
#include "yabprof.h"
#include "debug.h"
#include "memory.h"
#include "yabause.h"
#include "cs0.h"
#include "cs1.h"
#include "cs2.h"
#include "scsp.h"
#include "vdp1.h"
#include "vdp2.h"
#include "assert.h"
#include "smpc.h"
#include "scu.h"

#include "sh2_dynarec/sh2_dynarec.h"

SH2_struct *MSH2=NULL;
SH2_struct *SSH2=NULL;

void OnchipReset(SH2_struct *context);
/* The FRT and WDT, defined beside SH2TimersDue */
static INLINE void FrtSync(SH2_struct *sh);
static INLINE void WdtSync(SH2_struct *sh);
static void FrtMoved(SH2_struct *sh);
static void WdtMoved(SH2_struct *sh);
static void TimersRestart(SH2_struct *sh);
void SCITransmitByte(u8);

//////////////////////////////////////////////////////////////////////////////

void DynarecCachePurge(SH2_struct *sh);

void sh2_set_read_write_funcs(SH2_struct * sh)
{
   if (yabsys.sh2_cache_enabled)
   {
      sh->MappedMemoryReadByte = MappedMemoryReadByteCacheEnabled;
      sh->MappedMemoryReadWord = MappedMemoryReadWordCacheEnabled;
      sh->MappedMemoryReadLong = MappedMemoryReadLongCacheEnabled;
      sh->MappedMemoryWriteByte = MappedMemoryWriteByteCacheEnabled;
      sh->MappedMemoryWriteWord = MappedMemoryWriteWordCacheEnabled;
      sh->MappedMemoryWriteLong = MappedMemoryWriteLongCacheEnabled;
   }
   else
   {
      sh->MappedMemoryReadByte = MappedMemoryReadByteNocache;
      sh->MappedMemoryReadWord = MappedMemoryReadWordNocache;
      sh->MappedMemoryReadLong = MappedMemoryReadLongNocache;
      sh->MappedMemoryWriteByte = MappedMemoryWriteByteNocache;
      sh->MappedMemoryWriteWord = MappedMemoryWriteWordNocache;
      sh->MappedMemoryWriteLong = MappedMemoryWriteLongNocache;
   }
}

int SH2Init(void)
{

   // MSH2
   if ((MSH2 = (SH2_struct *)calloc(1, sizeof(SH2_struct))) == NULL)
      return -1;

   MSH2->onchip.BCR1 = 0x0000;
   MSH2->isslave = 0;
   MSH2->model = SHMT_SH2;

   sh2_set_read_write_funcs(MSH2);

   // SSH2
   if ((SSH2 = (SH2_struct *)calloc(1, sizeof(SH2_struct))) == NULL)
      return -1;

   SSH2->onchip.BCR1 = 0x8000;
   SSH2->isslave = 1;
   SSH2->model = SHMT_SH2;

   sh2_set_read_write_funcs(SSH2);

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void SH2DeInit()
{
   if (MSH2)
      sh2_dynarec_cleanup();

   if (MSH2)
   {
      free(MSH2);
   }
   MSH2 = NULL;

   if (SSH2)
   {
      free(SSH2);
   }
   SSH2 = NULL;
}

//////////////////////////////////////////////////////////////////////////////

void SH2Reset(SH2_struct *context)
{
   int i;

   // Reset general registers
   for (i = 0; i < 15; i++)
      SH2DynarecSetGPR(context, i, 0x00000000);

   SH2DynarecSetSR(context, 0x000000F0);
   SH2DynarecSetGBR(context, 0x00000000);
   SH2DynarecSetVBR(context, 0x00000000);
   SH2DynarecSetMACH(context, 0x00000000);
   SH2DynarecSetMACL(context, 0x00000000);
   SH2DynarecSetPR(context, 0x00000000);

   // Internal variables
   context->delay = 0x00000000;
   context->cycles = 0;
   context->isIdle = 0;

   context->frc.leftover = 0;
   context->frc.shift = 3;
 
   context->wdt.isenable = 0;
   context->wdt.isinterval = 1;
   context->wdt.shift = 1;
   context->wdt.leftover = 0;

   // Reset Interrupts
   memset((void *)context->interrupts, 0, sizeof(interrupt_struct) * MAX_INTERRUPTS);
   context->NumberOfInterrupts = 0;

   SH2DynarecReset(context);

   // Reset Onchip modules
   OnchipReset(context);
   cache_clear(&context->onchip.cache);
   TimersRestart(context);

}

//////////////////////////////////////////////////////////////////////////////

void SH2PowerOn(SH2_struct *context) {
   u32 VBR = SH2DynarecGetVBR(context);
   SH2DynarecSetPC(context, context->MappedMemoryReadLong(context, VBR));
   SH2DynarecSetGPR(context, 15, context->MappedMemoryReadLong(context, VBR+4));
}

//////////////////////////////////////////////////////////////////////////////

/* Queues an interrupt, unless its vector already waits. The queue is sorted by level, the
   highest last. */
void SH2SendInterrupt(SH2_struct *context, u8 vector, u8 level)
{
   u32 i, i2;
   interrupt_struct tmp;

   for (i = 0; i < context->NumberOfInterrupts; i++)
   {
      if (context->interrupts[i].vector == vector)
         return;
   }

   context->interrupts[context->NumberOfInterrupts].level = level;
   context->interrupts[context->NumberOfInterrupts].vector = vector;
   context->NumberOfInterrupts++;

   for (i = 0; i < (context->NumberOfInterrupts-1); i++)
   {
      for (i2 = i+1; i2 < context->NumberOfInterrupts; i2++)
      {
         if (context->interrupts[i].level > context->interrupts[i2].level)
         {
            tmp.level = context->interrupts[i].level;
            tmp.vector = context->interrupts[i].vector;
            context->interrupts[i].level = context->interrupts[i2].level;
            context->interrupts[i].vector = context->interrupts[i2].vector;
            context->interrupts[i2].level = tmp.level;
            context->interrupts[i2].vector = tmp.vector;
         }
      }
   }
}

//////////////////////////////////////////////////////////////////////////////

void SH2NMI(SH2_struct *context)
{
   context->onchip.ICR |= 0x8000;
   SH2SendInterrupt(context, 0xB, 0x10);
}

//////////////////////////////////////////////////////////////////////////////

void SH2GetRegisters(SH2_struct *context, sh2regs_struct * r)
{
   if (r != NULL) {
      SH2DynarecGetRegisters(context, r);
   }
}

//////////////////////////////////////////////////////////////////////////////

void SH2SetRegisters(SH2_struct *context, sh2regs_struct * r)
{
   if (r != NULL) {
      SH2DynarecSetRegisters(context, r);
   }
}

//////////////////////////////////////////////////////////////////////////////

void SH2WriteNotify(u32 start, u32 length) {
   SH2DynarecWriteNotify(start, length);
}

//////////////////////////////////////////////////////////////////////////////

// Onchip specific
//////////////////////////////////////////////////////////////////////////////

void OnchipReset(SH2_struct *context) {
   context->onchip.SMR = 0x00;
   context->onchip.BRR = 0xFF;
   context->onchip.SCR = 0x00;
   context->onchip.TDR = 0xFF;
   context->onchip.SSR = 0x84;
   context->onchip.RDR = 0x00;
   context->onchip.TIER = 0x01;
   context->onchip.FTCSR = 0x00;
   context->onchip.FRC.all = 0x0000;
   context->onchip.OCRA = 0xFFFF;
   context->onchip.OCRB = 0xFFFF;
   context->onchip.TCR = 0x00;
   context->onchip.TOCR = 0xE0;
   context->onchip.FICR = 0x0000;
   context->onchip.IPRB = 0x0000;
   context->onchip.VCRA = 0x0000;
   context->onchip.VCRB = 0x0000;
   context->onchip.VCRC = 0x0000;
   context->onchip.VCRD = 0x0000;
   context->onchip.DRCR0 = 0x00;
   context->onchip.DRCR1 = 0x00;
   context->onchip.WTCSR = 0x18;
   context->onchip.WTCNT = 0x00;
   context->onchip.RSTCSR = 0x1F;
   context->onchip.SBYCR = 0x60;
   context->onchip.CCR = 0x00;
   context->onchip.ICR = 0x0000;
   context->onchip.IPRA = 0x0000;
   context->onchip.VCRWDT = 0x0000;
   context->onchip.DVCR = 0x00000000;
   context->onchip.VCRDIV = 0x00000000;
   context->onchip.BARA.all = 0x00000000;
   context->onchip.BAMRA.all = 0x00000000;
   context->onchip.BBRA = 0x0000;
   context->onchip.BARB.all = 0x00000000;
   context->onchip.BAMRB.all = 0x00000000;
   context->onchip.BDRB.all = 0x00000000;
   context->onchip.BDMRB.all = 0x00000000;
   context->onchip.BBRB = 0x0000;
   context->onchip.BRCR = 0x0000;
   context->onchip.CHCR0 = 0x00000000;
   context->onchip.CHCR1 = 0x00000000;
   context->onchip.DMAOR = 0x00000000;
   context->onchip.BCR1 &= 0x8000; // preserve MASTER bit
   context->onchip.BCR1 |= 0x03F0;
   context->onchip.BCR2 = 0x00FC;
   context->onchip.WCR = 0xAAFF;
   context->onchip.MCR = 0x0000;
   context->onchip.RTCSR = 0x0000;
   context->onchip.RTCNT = 0x0000;
   context->onchip.RTCOR = 0x0000;
}

//////////////////////////////////////////////////////////////////////////////

u8 FASTCALL OnchipReadByte(SH2_struct *sh, u32 addr) {
   switch(addr)
   {
      case 0x000:
         return sh->onchip.SMR;
      case 0x001:
         return sh->onchip.BRR;
      case 0x002:
         return sh->onchip.SCR;
      case 0x003:
         return sh->onchip.TDR;
      case 0x004:
         return sh->onchip.SSR;
      case 0x005:
         return sh->onchip.RDR;
      case 0x010:
         return sh->onchip.TIER;
      case 0x011:
         return sh->onchip.FTCSR;
      case 0x012:
         FrtSync(sh);
         return sh->onchip.FRC.part.H;
      case 0x013:
         FrtSync(sh);
         return sh->onchip.FRC.part.L;
      case 0x014:
         if (!(sh->onchip.TOCR & 0x10))
            return sh->onchip.OCRA >> 8;
         else
            return sh->onchip.OCRB >> 8;
      case 0x015:
         if (!(sh->onchip.TOCR & 0x10))
            return sh->onchip.OCRA & 0xFF;
         else
            return sh->onchip.OCRB & 0xFF;
      case 0x016:
         return sh->onchip.TCR;
      case 0x017:
         return sh->onchip.TOCR;
      case 0x018:
         return sh->onchip.FICR >> 8;
      case 0x019:
         return sh->onchip.FICR & 0xFF;
      case 0x060:
         return sh->onchip.IPRB >> 8;
      case 0x062:
         return sh->onchip.VCRA >> 8;
      case 0x063:
         return sh->onchip.VCRA & 0xFF;
      case 0x064:
         return sh->onchip.VCRB >> 8;
      case 0x065:
         return sh->onchip.VCRB & 0xFF;
      case 0x066:
         return sh->onchip.VCRC >> 8;
      case 0x067:
         return sh->onchip.VCRC & 0xFF;
      case 0x068:
         return sh->onchip.VCRD >> 8;
      case 0x080:
         return sh->onchip.WTCSR;
      case 0x081:
         WdtSync(sh);
         return sh->onchip.WTCNT;
      case 0x092:
         return sh->onchip.CCR;
      case 0x0E0:
         return sh->onchip.ICR >> 8;
      case 0x0E1:
         return sh->onchip.ICR & 0xFF;
      case 0x0E2:
         return sh->onchip.IPRA >> 8;
      case 0x0E3:
         return sh->onchip.IPRA & 0xFF;
      case 0x0E4:
         return sh->onchip.VCRWDT >> 8;
      case 0x0E5:
         return sh->onchip.VCRWDT & 0xFF;
      default:
         LOG("Unhandled Onchip byte read %08X\n", (int)addr);
         break;
   }

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL OnchipReadWord(SH2_struct *sh, u32 addr) {
   switch(addr)
   {
      case 0x060:
         return sh->onchip.IPRB;
      case 0x062:
         return sh->onchip.VCRA;
      case 0x064:
         return sh->onchip.VCRB;
      case 0x066:
         return sh->onchip.VCRC;
      case 0x068:
         return sh->onchip.VCRD;
      case 0x0E0:
         return sh->onchip.ICR;
      case 0x0E2:
         return sh->onchip.IPRA;
      case 0x0E4:
         return sh->onchip.VCRWDT;
      case 0x1E2: // real BCR1 register is located at 0x1E2-0x1E3; Sega Rally OK
         return sh->onchip.BCR1;
      case 0x1E6:
         return sh->onchip.BCR2;
      case 0x1EA:
         return sh->onchip.WCR;
      case 0x1EE:
         return sh->onchip.MCR;
      case 0x1F2:
         return sh->onchip.RTCSR;
      case 0x1F6:
         return sh->onchip.RTCNT;
      case 0x1FA:
         return sh->onchip.RTCOR;
      default:
         LOG("Unhandled Onchip word read %08X\n", (int)addr);
         return 0;
   }

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL OnchipReadLong(SH2_struct *sh, u32 addr) {
   switch(addr)
   {
      case 0x100:
      case 0x120:
         return sh->onchip.DVSR;
      case 0x104: // DVDNT
      case 0x124:
         return sh->onchip.DVDNTL;
      case 0x108:
      case 0x128:
         return sh->onchip.DVCR;
      case 0x10C:
      case 0x12C:
         return sh->onchip.VCRDIV;
      case 0x110:
      case 0x130:
         return sh->onchip.DVDNTH;
      case 0x114:
      case 0x134:
         return sh->onchip.DVDNTL;
      case 0x118: // Acts as a separate register, but is set to the same value
      case 0x138: // as DVDNTH after division
         return sh->onchip.DVDNTUH;
      case 0x11C: // Acts as a separate register, but is set to the same value
      case 0x13C: // as DVDNTL after division
         return sh->onchip.DVDNTUL;
      case 0x180:
         return sh->onchip.SAR0;
      case 0x184:
         return sh->onchip.DAR0;
      case 0x188:
         return sh->onchip.TCR0;
      case 0x18C:
         return sh->onchip.CHCR0;
      case 0x190:
         return sh->onchip.SAR1;
      case 0x194:
         return sh->onchip.DAR1;
      case 0x198:
         return sh->onchip.TCR1;
      case 0x19C:
         return sh->onchip.CHCR1;
      case 0x1A0:
         return sh->onchip.VCRDMA0;
      case 0x1A8:
         return sh->onchip.VCRDMA1;
      case 0x1B0:
         return sh->onchip.DMAOR;
      case 0x1E0:
         return sh->onchip.BCR1;
      case 0x1E4:
         return sh->onchip.BCR2;
      case 0x1E8:
         return sh->onchip.WCR;
      case 0x1EC:
         return sh->onchip.MCR;
      case 0x1F0:
         return sh->onchip.RTCSR;
      case 0x1F4:
         return sh->onchip.RTCNT;
      case 0x1F8:
         return sh->onchip.RTCOR;
      default:
         LOG("Unhandled Onchip long read %08X\n", (int)addr);
         return 0;
   }

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL OnchipWriteByte(SH2_struct *sh, u32 addr, u8 val) {
   switch(addr) {
      case 0x000:
         sh->onchip.SMR = val;
         return;
      case 0x001:
         sh->onchip.BRR = val;
         return;
      case 0x002:
         // If Transmitter is getting disabled, set TDRE
         if (!(val & 0x20))
            sh->onchip.SSR |= 0x80;

         sh->onchip.SCR = val;
         return;
      case 0x003:
         sh->onchip.TDR = val;
         return;
      case 0x004:
         if (sh->onchip.SCR & 0x20)
         {
            // Transmitter Mode

            // If the TDRE bit cleared, let's do a transfer
            if (!(val & 0x80))
               SCITransmitByte(sh->onchip.TDR);

            // Generate an interrupt if need be here
         }
         return;
      case 0x010:
         sh->onchip.TIER = (val & 0x8E) | 0x1;
         return;
      case 0x011:
         sh->onchip.FTCSR = (sh->onchip.FTCSR & (val & 0xFE)) | (val & 0x1);
         return;
      case 0x012:
         FrtSync(sh);
         sh->onchip.FRC.part.H = val;
         FrtMoved(sh);
         return;
      case 0x013:
         FrtSync(sh);
         sh->onchip.FRC.part.L = val;
         FrtMoved(sh);
         return;
      case 0x014:
         FrtSync(sh);
         if (!(sh->onchip.TOCR & 0x10))
            sh->onchip.OCRA = (val << 8) | (sh->onchip.OCRA & 0xFF);
         else                  
            sh->onchip.OCRB = (val << 8) | (sh->onchip.OCRB & 0xFF);
         FrtMoved(sh);
         return;
      case 0x015:
         FrtSync(sh);
         if (!(sh->onchip.TOCR & 0x10))
            sh->onchip.OCRA = (sh->onchip.OCRA & 0xFF00) | val;
         else
            sh->onchip.OCRB = (sh->onchip.OCRB & 0xFF00) | val;
         FrtMoved(sh);
         return;
      case 0x016:
         FrtSync(sh);
         sh->onchip.TCR = val & 0x83;

         switch (val & 3)
         {
            case 0:
               sh->frc.shift = 3;
               break;
            case 1:
               sh->frc.shift = 5;
               break;
            case 2:
               sh->frc.shift = 7;
               break;
            case 3:
               LOG("FRT external input clock not implemented.\n");
               break;
         }
         FrtMoved(sh);
         return;
      case 0x017:
         sh->onchip.TOCR = 0xE0 | (val & 0x13);
         return;
      case 0x060:
         sh->onchip.IPRB = (val << 8);
         return;
      case 0x061:
         return;
      case 0x062:
         sh->onchip.VCRA = ((val & 0x7F) << 8) | (sh->onchip.VCRA & 0x00FF);
         return;
      case 0x063:
         sh->onchip.VCRA = (sh->onchip.VCRA & 0xFF00) | (val & 0x7F);
         return;
      case 0x064:
         sh->onchip.VCRB = ((val & 0x7F) << 8) | (sh->onchip.VCRB & 0x00FF);
         return;
      case 0x065:
         sh->onchip.VCRB = (sh->onchip.VCRB & 0xFF00) | (val & 0x7F);
         return;
      case 0x066:
         sh->onchip.VCRC = ((val & 0x7F) << 8) | (sh->onchip.VCRC & 0x00FF);
         return;
      case 0x067:
         sh->onchip.VCRC = (sh->onchip.VCRC & 0xFF00) | (val & 0x7F);
         return;
      case 0x068:
         sh->onchip.VCRD = (val & 0x7F) << 8;
         return;
      case 0x069:
         return;
      case 0x071:
         sh->onchip.DRCR0 = val & 0x3;
         return;
      case 0x072:
         sh->onchip.DRCR1 = val & 0x3;
         return;
      case 0x091:
         sh->onchip.SBYCR = val & 0xDF;
         return;
      case 0x092:
         sh->onchip.CCR = val & 0xCF;
		 if (val & 0x10){
			 cache_clear(&sh->onchip.cache);
			 DynarecCachePurge(sh);
		 }
		 if ( (sh->onchip.CCR & 0x01)  ){
			 cache_enable(&sh->onchip.cache);
		 }
		 else{
			 cache_disable(&sh->onchip.cache);
		 }
         return;
      case 0x0E0:
         sh->onchip.ICR = ((val & 0x1) << 8) | (sh->onchip.ICR & 0xFEFF);
         return;
      case 0x0E1:
         sh->onchip.ICR = (sh->onchip.ICR & 0xFFFE) | (val & 0x1);
         return;
      case 0x0E2:
         sh->onchip.IPRA = (val << 8) | (sh->onchip.IPRA & 0x00FF);
         return;
      case 0x0E3:
         sh->onchip.IPRA = (sh->onchip.IPRA & 0xFF00) | (val & 0xF0);
         return;
      case 0x0E4:
         sh->onchip.VCRWDT = ((val & 0x7F) << 8) | (sh->onchip.VCRWDT & 0x00FF);
         return;
      case 0x0E5:
         sh->onchip.VCRWDT = (sh->onchip.VCRWDT & 0xFF00) | (val & 0x7F);
         return;
      default:
         LOG("Unhandled Onchip byte write %08X\n", (int)addr);
   }
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL OnchipWriteWord(SH2_struct *sh, u32 addr, u16 val) {
   switch(addr)
   {
      case 0x060:
         sh->onchip.IPRB = val & 0xFF00;
         return;
      case 0x062:
         sh->onchip.VCRA = val & 0x7F7F;
         return;
      case 0x064:
         sh->onchip.VCRB = val & 0x7F7F;
         return;
      case 0x066:
         sh->onchip.VCRC = val & 0x7F7F;
         return;
      case 0x068:
         sh->onchip.VCRD = val & 0x7F7F;
         return;
      case 0x080:
         // This and RSTCSR have got to be the most wackiest register
         // mappings I've ever seen

         WdtSync(sh);
         if (val >> 8 == 0xA5)
         {
            // WTCSR
            switch (val & 7)
            {
               case 0:
                  sh->wdt.shift = 1;
                  break;
               case 1:
                  sh->wdt.shift = 6;
                  break;
               case 2:
                  sh->wdt.shift = 7;
                  break;
               case 3:
                  sh->wdt.shift = 8;
                  break;
               case 4:
                  sh->wdt.shift = 9;
                  break;
               case 5:
                  sh->wdt.shift = 10;
                  break;
               case 6:
                  sh->wdt.shift = 12;
                  break;
               case 7:
                  sh->wdt.shift = 13;
                  break;
            }

            sh->wdt.isenable = (val & 0x20);
            sh->wdt.isinterval = (~val & 0x40);

            sh->onchip.WTCSR = (u8)val | 0x18;
         }
         else if (val >> 8 == 0x5A)
         {
            // WTCNT
            sh->onchip.WTCNT = (u8)val;
         }
         WdtMoved(sh);
         return;
      case 0x082:
         WdtSync(sh);
         if (val == 0xA500)
            // clear WOVF bit
            sh->onchip.RSTCSR &= 0x7F;
         else if (val >> 8 == 0x5A)
            // RSTE and RSTS bits
            sh->onchip.RSTCSR = (sh->onchip.RSTCSR & 0x80) | (val & 0x60) | 0x1F;
         WdtMoved(sh);
         return;
      case 0x092:
         sh->onchip.CCR = val & 0xCF;
		 if (val&0x10){
			 cache_clear( &sh->onchip.cache );
			 DynarecCachePurge(sh);
		 }
		 if ((sh->onchip.CCR & 0x01)){
			 cache_enable(&sh->onchip.cache);
		 }
		 else{
			 cache_disable(&sh->onchip.cache);
		 }
         return;
      case 0x0E0:
         sh->onchip.ICR = val & 0x0101;
         return;
      case 0x0E2:
         sh->onchip.IPRA = val & 0xFFF0;
         return;
      case 0x0E4:
         sh->onchip.VCRWDT = val & 0x7F7F;
         return;
      case 0x108:
      case 0x128:
         sh->onchip.DVCR = val & 0x3;
         return;
      case 0x148:
         sh->onchip.BBRA = val & 0xFF;
         return;
      case 0x178:
         sh->onchip.BRCR = val & 0xF4DC;
         return;
      default:
         LOG("Unhandled Onchip word write %08X(%04X)\n", (int)addr, val);
         return;
   }
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL OnchipWriteLong(SH2_struct *sh, u32 addr, u32 val)  {
   switch (addr)
   {
      case 0x100:
      case 0x120:
         sh->onchip.DVSR = val;
         return;
      case 0x104: // 32-bit / 32-bit divide operation
      case 0x124:
      {
         s32 divisor = (s32) sh->onchip.DVSR;
         if (divisor == 0)
         {
            // Regardless of what DVDNTL is set to, the top 3 bits
            // are used to create the new DVDNTH value
            if (val & 0x80000000)
            {
               sh->onchip.DVDNTL = 0x80000000;
               sh->onchip.DVDNTH = 0xFFFFFFFC | ((val >> 29) & 0x3);
            }
            else
            {
               sh->onchip.DVDNTL = 0x7FFFFFFF;
               sh->onchip.DVDNTH = 0 | (val >> 29);
            }
            sh->onchip.DVDNTUL = sh->onchip.DVDNTL;
            sh->onchip.DVDNTUH = sh->onchip.DVDNTH;
            sh->onchip.DVCR |= 1;

            if (sh->onchip.DVCR & 0x2)
               SH2SendInterrupt(sh, sh->onchip.VCRDIV & 0x7F, (sh->onchip.IPRA >> 12) & 0xF);
         }
         else
         {
            // -2^31 / -1 does not fit in 32 bits: the quotient is -2^31 and the
            // remainder 0, as AArch64's division gives them (x86's traps)
            s32 quotient = divisor == -1 ? (s32) (0u - val) : ((s32) val) / divisor;
            s32 remainder = divisor == -1 ? 0 : ((s32) val) % divisor;
            sh->onchip.DVDNTL = quotient;
            sh->onchip.DVDNTUL = quotient;
            sh->onchip.DVDNTH = remainder;
            sh->onchip.DVDNTUH = remainder;
         }
         return;
      }
      case 0x108:
      case 0x128:
         sh->onchip.DVCR = val & 0x3;
         return;
      case 0x10C:
      case 0x12C:
         sh->onchip.VCRDIV = val & 0xFFFF;
         return;
      case 0x110:
      case 0x130:
         sh->onchip.DVDNTH = val;
         return;
      case 0x114:
      case 0x134: { // 64-bit / 32-bit divide operation
         s32 divisor = (s32) sh->onchip.DVSR;

         if (divisor == 0)
         {
            if (sh->onchip.DVDNTH & 0x80000000)
            {
               sh->onchip.DVDNTL = 0x80000000;
               sh->onchip.DVDNTH = sh->onchip.DVDNTH << 3; // fix me
            }
            else
            {
               sh->onchip.DVDNTL = 0x7FFFFFFF;
               sh->onchip.DVDNTH = sh->onchip.DVDNTH << 3; // fix me
            }

            sh->onchip.DVDNTUL = sh->onchip.DVDNTL;
            sh->onchip.DVDNTUH = sh->onchip.DVDNTH;
            sh->onchip.DVCR |= 1;

            if (sh->onchip.DVCR & 0x2)
               SH2SendInterrupt(sh, sh->onchip.VCRDIV & 0x7F, (sh->onchip.IPRA >> 12) & 0xF);
         }
         else
         {
            // the former s64 / s32 and % (a libgcc call on 32-bit ARM), bit for bit: sh2divu.h
            u32 nl, nh;
            int overflow = SH2DivS64by32(sh->onchip.DVSR, sh->onchip.DVDNTH, val, &nl, &nh, sh->onchip.DVCR & 2);

            if (overflow)
               sh->onchip.DVCR |= 1;
            sh->onchip.DVDNTL = nl;
            sh->onchip.DVDNTH = nh;

            if (overflow && (sh->onchip.DVCR & 0x2))
               SH2SendInterrupt(sh, sh->onchip.VCRDIV & 0x7F, (sh->onchip.IPRA >> 12) & 0xF);

            sh->onchip.DVDNTUL = sh->onchip.DVDNTL;
            sh->onchip.DVDNTUH = sh->onchip.DVDNTH;
         }
         return;
      }
      case 0x118:
      case 0x138:
         sh->onchip.DVDNTUH = val;
         return;
      case 0x11C:
      case 0x13C:
         sh->onchip.DVDNTUL = val;
         return;
      case 0x140:
         sh->onchip.BARA.all = val;         
         return;
      case 0x144:
         sh->onchip.BAMRA.all = val;         
         return;
      case 0x180:
         sh->onchip.SAR0 = val;
         return;
      case 0x184:
         sh->onchip.DAR0 = val;
         return;
      case 0x188:
         sh->onchip.TCR0 = val & 0xFFFFFF;
         return;
      case 0x18C:
         sh->onchip.CHCR0 = val & 0xFFFF;

         // If the DMAOR DME bit is set and AE and NMIF bits are cleared,
         // and CHCR's DE bit is set and TE bit is cleared,
         // do a dma transfer
         if ((sh->onchip.DMAOR & 7) == 1 && (val & 0x3) == 1)
         {
            if(yabsys.use_sh2_dma_timing)
                sh->onchip.dma0_active = 1;
            else
                DMAExec(sh);
         }
         return;
      case 0x190:
         sh->onchip.SAR1 = val;
         return;
      case 0x194:
         sh->onchip.DAR1 = val;
         return;
      case 0x198:
         sh->onchip.TCR1 = val & 0xFFFFFF;
         return;
      case 0x19C:
         sh->onchip.CHCR1 = val & 0xFFFF;

         // If the DMAOR DME bit is set and AE and NMIF bits are cleared,
         // and CHCR's DE bit is set and TE bit is cleared,
         // do a dma transfer
         if ((sh->onchip.DMAOR & 7) == 1 && (val & 0x3) == 1)
         {
            if(yabsys.use_sh2_dma_timing)
                sh->onchip.dma1_active = 1;
            else
                DMAExec(sh);
         }
         return;
      case 0x1A0:
         sh->onchip.VCRDMA0 = val & 0xFFFF;
         return;
      case 0x1A8:
         sh->onchip.VCRDMA1 = val & 0xFFFF;
         return;
      case 0x1B0:
         sh->onchip.DMAOR = val & 0xF;

         // If the DMAOR DME bit is set and AE and NMIF bits are cleared,
         // and CHCR's DE bit is set and TE bit is cleared,
         // do a dma transfer
         if ((val & 7) == 1)
         {
            if(yabsys.use_sh2_dma_timing)
            {
                if((sh->onchip.CHCR0 & 0x3) == 1)
                   sh->onchip.dma0_active = 1;
                if ((sh->onchip.CHCR1 & 0x3) == 1)
                   sh->onchip.dma1_active = 1;
            }
            else
            {
                DMAExec(sh);
            }
         }
         return;
      case 0x1E0:
         sh->onchip.BCR1 &= 0x8000;
         sh->onchip.BCR1 |= val & 0x1FF7;
         return;
      case 0x1E4:
         sh->onchip.BCR2 = val & 0xFC;
         return;
      case 0x1E8:
         sh->onchip.WCR = val;
         return;
      case 0x1EC:
         sh->onchip.MCR = val & 0xFEFC;
         return;
      case 0x1F0:
         sh->onchip.RTCSR = val & 0xF8;
         return;
      case 0x1F8:
         sh->onchip.RTCOR = val & 0xFF;
         return;
      default:
         LOG("Unhandled Onchip long write %08X\n", (int)addr);
         break;
   }
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL AddressArrayReadLong(SH2_struct *sh, u32 addr) {
   if (yabsys.sh2_cache_enabled)
   {
      int way = (sh->onchip.CCR >> 6) & 3;
      int entry = (addr & 0x3FC) >> 4;
      u32 data = sh->onchip.cache.way[way][entry].tag;
      data |= sh->onchip.cache.lru[entry] << 4;
      data |= sh->onchip.cache.way[way][entry].v << 2;
      return data;
   }
   else
      return sh->AddressArray[(addr & 0x3FC) >> 2];
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL AddressArrayWriteLong(SH2_struct *sh, u32 addr, u32 val)  {
   if (yabsys.sh2_cache_enabled)
   {
      int way = (sh->onchip.CCR >> 6) & 3;
      int entry = (addr & 0x3FC) >> 4;
      sh->onchip.cache.way[way][entry].tag = addr & 0x1FFFFC00;
      sh->onchip.cache.way[way][entry].v = (addr >> 2) & 1;
      sh->onchip.cache.lru[entry] = (val >> 4) & 0x3f;
   }
   else
      sh->AddressArray[(addr & 0x3FC) >> 2] = val;
}

//////////////////////////////////////////////////////////////////////////////

// Without the cache model the data array holds no cached lines, only what was
// written to it. With the cache on in four-way mode the hardware returns
// whatever lines are cached. For the games listed in libretro.c the stand-in
// is the 4 KB at the CPU's last known PC: the BIOS, as the recompiler does not
// keep that PC. Dark Savior's map scan reads
// stray addresses there and ends on the first nonzero byte (on zeros it runs
// for hours). Other games read the buffer: Whizz waits for a zero at one such
// address (0x86053960, a pointer plus a stray index) and on the stand-in never
// gets past its loading screen.
int sh2_data_array_standin;
static INLINE int DataArrayStandIn(SH2_struct *sh)
{
   return sh2_data_array_standin && (sh->onchip.CCR & 0x09) == 0x01;
}
static INLINE u32 DataArrayStandInAddr(SH2_struct *sh, u32 addr)
{
   return (sh->regs.PC & 0x1FFFF000) | (addr & 0xFFF);
}

u8 FASTCALL DataArrayReadByte(SH2_struct *sh, u32 addr) {
   if (yabsys.sh2_cache_enabled)
   {
      int way = (addr >> 10) & 3;
      int entry = (addr >> 4) & 0x3f;
      return sh->onchip.cache.way[way][entry].data[addr & 0xf];
   }
   else if (DataArrayStandIn(sh))
      return MappedMemoryReadByteNocache(sh, DataArrayStandInAddr(sh, addr));
   else
      return T2ReadByte(sh->DataArray, addr & 0xFFF);
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL DataArrayReadWord(SH2_struct *sh, u32 addr) {
   if (yabsys.sh2_cache_enabled)
   {
      int way = (addr >> 10) & 3;
      int entry = (addr >> 4) & 0x3f;
      return ((u16)(sh->onchip.cache.way[way][entry].data[addr & 0xf]) << 8) | sh->onchip.cache.way[way][entry].data[(addr & 0xf) + 1];
   }
   else if (DataArrayStandIn(sh))
      return MappedMemoryReadWordNocache(sh, DataArrayStandInAddr(sh, addr));
   else
      return T2ReadWord(sh->DataArray, addr & 0xFFF);
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL DataArrayReadLong(SH2_struct *sh, u32 addr) {
   if (yabsys.sh2_cache_enabled)
   {
      int way = (addr >> 10) & 3;
      int entry = (addr >> 4) & 0x3f;
      u32 data = ((u32)(sh->onchip.cache.way[way][entry].data[addr & 0xf]) << 24) |
         ((u32)(sh->onchip.cache.way[way][entry].data[(addr & 0xf) + 1]) << 16) |
         ((u32)(sh->onchip.cache.way[way][entry].data[(addr & 0xf) + 2]) << 8) |
         ((u32)(sh->onchip.cache.way[way][entry].data[(addr & 0xf) + 3]) << 0);
      return data;
   }
   else if (DataArrayStandIn(sh))
      return MappedMemoryReadLongNocache(sh, DataArrayStandInAddr(sh, addr));
   else
      return T2ReadLong(sh->DataArray, addr & 0xFFF);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL DataArrayWriteByte(SH2_struct *sh, u32 addr, u8 val)  {
   if (yabsys.sh2_cache_enabled)
   {
      int way = (addr >> 10) & 3;
      int entry = (addr >> 4) & 0x3f;
      sh->onchip.cache.way[way][entry].data[addr & 0xf] = val;
   }
   else
      T2WriteByte(sh->DataArray, addr & 0xFFF, val);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL DataArrayWriteWord(SH2_struct *sh, u32 addr, u16 val)  {
   if (yabsys.sh2_cache_enabled)
   {
      int way = (addr >> 10) & 3;
      int entry = (addr >> 4) & 0x3f;
      sh->onchip.cache.way[way][entry].data[addr & 0xf] = val >> 8;
      sh->onchip.cache.way[way][entry].data[(addr & 0xf) + 1] = val;
   }
   else
      T2WriteWord(sh->DataArray, addr & 0xFFF, val);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL DataArrayWriteLong(SH2_struct *sh, u32 addr, u32 val)  {
   if (yabsys.sh2_cache_enabled)
   {
      int way = (addr >> 10) & 3;
      int entry = (addr >> 4) & 0x3f;
      sh->onchip.cache.way[way][entry].data[(addr & 0xf)] = ((val >> 24) & 0xFF);
      sh->onchip.cache.way[way][entry].data[(addr & 0xf) + 1] = ((val >> 16) & 0xFF);
      sh->onchip.cache.way[way][entry].data[(addr & 0xf) + 2] = ((val >> 8) & 0xFF);
      sh->onchip.cache.way[way][entry].data[(addr & 0xf) + 3] = ((val >> 0) & 0xFF);
   }
   else
      T2WriteLong(sh->DataArray, addr & 0xFFF, val);
}

/* The FRT and WDT run lazily. Each slice's end adds the slice's cycles to the CPU's timer clock
   (SH2TimersExec) and compares the clock with the reading at which a timer has its next event:
   a compare match or an overflow. A timer is brought up to the clock when its event is due, and
   before the CPU reads its count or writes a register that moves its next event. Bringing a
   timer up over many slices gives what one step a slice gives: the counts add up the same, and
   no event falls in the slices before the last, so the flags and interrupts come at the same
   slice's end. A slice is never empty, so a timer already at the clock has no step to take. */

/* The FRT's step over the cycles since frt_last. A compare match or an overflow comes at the end
   of the slice in which the count reaches OCRA or OCRB, or passes 0xFFFF. */
static void FrtStep(SH2_struct *sh)
{
   u32 cycles = (u32)(sh->timers.clock - sh->timers.frt_last);
   u32 frcold;
   u32 frctemp;
   u32 mask;

   sh->timers.frt_last = sh->timers.clock;

   frcold = frctemp = (u32)sh->onchip.FRC.all;
   mask = (1 << sh->frc.shift) - 1;
   
   // Increment FRC
   frctemp += ((cycles + sh->frc.leftover) >> sh->frc.shift);
   sh->frc.leftover = (cycles + sh->frc.leftover) & mask;

   // Check to see if there is or was a Output Compare A match
   if (frctemp >= sh->onchip.OCRA && frcold < sh->onchip.OCRA)
   {
      // Do we need to trigger an interrupt?
      if (sh->onchip.TIER & 0x8)
         SH2SendInterrupt(sh, sh->onchip.VCRC & 0x7F, (sh->onchip.IPRB & 0xF00) >> 8);

      // Do we need to clear the FRC?
      if (sh->onchip.FTCSR & 0x1)
      {
         frctemp = 0;
         sh->frc.leftover = 0;
      }

      // Set OCFA flag
      sh->onchip.FTCSR |= 0x8;
   }

   // Check to see if there is or was a Output Compare B match
   if (frctemp >= sh->onchip.OCRB && frcold < sh->onchip.OCRB)
   {
      // Do we need to trigger an interrupt?
      if (sh->onchip.TIER & 0x4)
         SH2SendInterrupt(sh, sh->onchip.VCRC & 0x7F, (sh->onchip.IPRB & 0xF00) >> 8);

      // Set OCFB flag
      sh->onchip.FTCSR |= 0x4;
   }

   // If FRC overflows, set overflow flag
   if (frctemp > 0xFFFF)
   {
      // Do we need to trigger an interrupt?
      if (sh->onchip.TIER & 0x2)
         SH2SendInterrupt(sh, (sh->onchip.VCRD >> 8) & 0x7F, (sh->onchip.IPRB & 0xF00) >> 8);

      sh->onchip.FTCSR |= 2;
   }

   // Write new FRC value
   sh->onchip.FRC.all = frctemp;
}

/* The clock reading at which the count first reaches the next compare value above it, or
   0x10000. The count at reading t is FRC + ((t - frt_last + leftover) >> shift). A leftover
   larger than the step, after TCR's clock was made faster, makes the event due at the next
   slice's end. */
static u64 FrtDue(const SH2_struct *sh)
{
   u32 frc = sh->onchip.FRC.all;
   u32 next = 0x10000;
   u64 cycles;

   if (sh->onchip.OCRA > frc)
      next = sh->onchip.OCRA;
   if (sh->onchip.OCRB > frc && sh->onchip.OCRB < next)
      next = sh->onchip.OCRB;
   cycles = (u64)(next - frc) << sh->frc.shift;
   return sh->timers.frt_last + (cycles > sh->frc.leftover ? cycles - sh->frc.leftover : 0);
}

static void FrtSchedule(SH2_struct *sh)
{
   sh->timers.frt_due = FrtDue(sh);
}

/* The WDT counts while it is enabled and neither overflow flag is set. */
static INLINE int WdtCounting(const SH2_struct *sh)
{
   return sh->wdt.isenable && !(sh->onchip.WTCSR & 0x80) && !(sh->onchip.RSTCSR & 0x80);
}

/* The WDT's step over the cycles since wdt_last. Stopped, it lets them pass uncounted. */
static void WdtStep(SH2_struct *sh)
{
   u32 cycles = (u32)(sh->timers.clock - sh->timers.wdt_last);
   u32 wdttemp;
   u32 mask;

   sh->timers.wdt_last = sh->timers.clock;

   if (!WdtCounting(sh))
      return;

   wdttemp = (u32)sh->onchip.WTCNT;
   mask = (1 << sh->wdt.shift) - 1;
   wdttemp += ((cycles + sh->wdt.leftover) >> sh->wdt.shift);
   sh->wdt.leftover = (cycles + sh->wdt.leftover) & mask;

   // Are we overflowing?
   if (wdttemp > 0xFF)
   {
      // Obviously depending on whether or not we're in Watchdog or Interval
      // Modes, they'll handle an overflow differently.

      if (sh->wdt.isinterval)
      {
         // Interval Timer Mode

         // Set OVF flag
         sh->onchip.WTCSR |= 0x80;

         // Trigger interrupt
         SH2SendInterrupt(sh, (sh->onchip.VCRWDT >> 8) & 0x7F, (sh->onchip.IPRA >> 4) & 0xF);
      }
      else
      {
         // Watchdog Timer Mode(untested)
         LOG("Watchdog timer(WDT mode) overflow not implemented\n");
      }
   }

   // Write new WTCNT value
   sh->onchip.WTCNT = (u8)wdttemp;
}

/* The clock reading at which WTCNT passes 0xFF; never while the WDT is stopped. */
static u64 WdtDue(const SH2_struct *sh)
{
   u64 cycles;

   if (!WdtCounting(sh))
      return ~(u64)0;
   cycles = (u64)(0x100 - sh->onchip.WTCNT) << sh->wdt.shift;
   return sh->timers.wdt_last + (cycles > sh->wdt.leftover ? cycles - sh->wdt.leftover : 0);
}

static void WdtSchedule(SH2_struct *sh)
{
   sh->timers.wdt_due = WdtDue(sh);
}

#ifndef NDEBUG
/* Debug builds: the due readings are what the registers give now. A write that changes a timer's
   count, compare registers or clock without FrtMoved or WdtMoved fails here at the next slice's end. */
void SH2TimersCheck(const SH2_struct *sh)
{
   assert(sh->timers.frt_due == FrtDue(sh));
   assert(sh->timers.wdt_due == WdtDue(sh));
}
#endif

static INLINE void TimersSchedule(SH2_struct *sh)
{
   sh->timers.due = sh->timers.frt_due < sh->timers.wdt_due ?
      sh->timers.frt_due : sh->timers.wdt_due;
}

/* The FRT brought up to the clock before its count is read or its next event moved. No event is
   due between two slices' ends, so this sets no flag. */
static INLINE void FrtSync(SH2_struct *sh)
{
   if (sh->timers.clock != sh->timers.frt_last)
      FrtStep(sh);
}

static INLINE void WdtSync(SH2_struct *sh)
{
   if (sh->timers.clock != sh->timers.wdt_last)
      WdtStep(sh);
}

/* After a write that moves a timer's next event */
static void FrtMoved(SH2_struct *sh)
{
   FrtSchedule(sh);
   TimersSchedule(sh);
}

static void WdtMoved(SH2_struct *sh)
{
   WdtSchedule(sh);
   TimersSchedule(sh);
}

/* Both timers start from the clock's reading: after a reset or a load */
static void TimersRestart(SH2_struct *sh)
{
   sh->timers.frt_last = sh->timers.wdt_last = sh->timers.clock;
   FrtSchedule(sh);
   WdtSchedule(sh);
   TimersSchedule(sh);
}

/* A slice's end found an event due (SH2TimersExec). The FRT steps before the WDT, as each slice's
   end had them. */
void SH2TimersDue(SH2_struct *sh)
{
   if (sh->timers.clock >= sh->timers.frt_due)
   {
      FrtStep(sh);
      FrtSchedule(sh);
   }
   if (sh->timers.clock >= sh->timers.wdt_due)
   {
      WdtStep(sh);
      WdtSchedule(sh);
   }
   TimersSchedule(sh);
}

//////////////////////////////////////////////////////////////////////////////

u32 sh2_dma_access(u32 addr, u32 data, int is_read, int size)
{
   addr &= 0xfffffff;

   if (addr <= 0x00fffff)
   {
      //bios
      if (is_read)
      {
         if (size == 0)
            return BiosRomMemoryReadByte(addr);
         else if (size == 1)
            return BiosRomMemoryReadWord(addr);
         else
            return BiosRomMemoryReadLong(addr);
      }
      else
      {
         if (size == 0)
            BiosRomMemoryWriteByte(addr, data);
         else if (size == 1)
            BiosRomMemoryWriteWord(addr, data);
         else
            BiosRomMemoryWriteLong(addr, data);
         return 0;
      }
   }
   else if (addr >= 0x0100000 && addr <= 0x017ffff)
   {
      //smpc
      if (is_read)
      {
         if (size == 0)
            return SmpcReadByte(MSH2, addr);
         else if (size == 1)
            return SmpcReadWord(MSH2, addr);
         else
            return SmpcReadLong(MSH2, addr);
      }
      else
      {
         if (size == 0)
            SmpcWriteByte(MSH2, addr, data);
         else if (size == 1)
            SmpcWriteWord(MSH2, addr, data);
         else
            SmpcWriteLong(MSH2, addr, data);
         return 0;
      }
   }
   else if (addr >= 0x0180000 && addr <= 0x01fffff)
   {
      //backup ram
      if (is_read)
      {
         if (size == 0)
            return BupRamMemoryReadByte(addr);
         else if (size == 1)
            return BupRamMemoryReadWord(addr);
         else
            return BupRamMemoryReadLong(addr);
      }
      else
      {
         if (size == 0)
            BupRamMemoryWriteByte(addr, data);
         else if (size == 1)
            BupRamMemoryWriteWord(addr, data);
         else
            BupRamMemoryWriteLong(addr, data);
         return 0;
      }
   }
   else if (addr >= 0x0200000 && addr <= 0x02fffff)
   {
      //low wram
      if (is_read)
      {
         if (size == 0)
            return LowWramMemoryReadByte(addr);
         else if (size == 1)
            return LowWramMemoryReadWord(addr);
         else
            return LowWramMemoryReadLong(addr);
      }
      else
      {
         if (size == 0)
            LowWramMemoryWriteByte(addr, data);
         else if (size == 1)
            LowWramMemoryWriteWord(addr, data);
         else
            LowWramMemoryWriteLong(addr, data);
         return 0;
      }
   }
   else if (addr >= 0x1000000 && addr <= 0x17fffff)
   {
      //ssh2 input capture
      if (is_read)
      {
         if (size == 0)
            return UnhandledMemoryReadByte(addr);
         else if (size == 1)
            return UnhandledMemoryReadWord(addr);
         else
            return UnhandledMemoryReadLong(addr);
      }
      else
      {
         if (size == 0)
            UnhandledMemoryWriteByte(addr, data);
         else if (size == 1)
            SSH2InputCaptureWriteWord(MSH2, addr, data);
         else
            UnhandledMemoryWriteLong(addr, data);
         return 0;
      }
   }
   else if (addr >= 0x1800000 && addr <= 0x1ffffff)
   {
      //msh2 input capture
      if (is_read)
      {
         if (size == 0)
            return UnhandledMemoryReadByte(addr);
         else if (size == 1)
            return UnhandledMemoryReadWord(addr);
         else
            return UnhandledMemoryReadLong(addr);
      }
      else
      {
         if (size == 0)
            UnhandledMemoryWriteByte(addr, data);
         else if (size == 1)
            MSH2InputCaptureWriteWord(MSH2, addr, data);
         else
            UnhandledMemoryWriteLong(addr, data);
         return 0;
      }
   }
   else if (addr >= 0x2000000 && addr <= 0x3ffffff)
   {
      //cs0
      if (is_read)
      {
         if(size == 0)
            return CartridgeArea->Cs0ReadByte(MSH2, addr);
         else if (size == 1)
            return CartridgeArea->Cs0ReadWord(MSH2, addr);
         else
            return CartridgeArea->Cs0ReadLong(MSH2, addr);
      }
      else
      {
         if(size == 0)
            CartridgeArea->Cs0WriteByte(MSH2, addr, data);
         else if (size == 1)
            CartridgeArea->Cs0WriteWord(MSH2, addr, data);
         else
            CartridgeArea->Cs0WriteLong(MSH2, addr, data);
         return 0;
      }
   }
   else if (addr >= 0x4000000 && addr <= 0x4ffffff)
   {
      if (is_read)
      {
         if (size == 0)
            return Cs1ReadByte(MSH2, addr);
         else if (size == 1)
            return Cs1ReadWord(MSH2, addr);
         else
            return Cs1ReadLong(MSH2, addr);
      }
      else
      {
         if (size == 0)
            Cs1WriteByte(MSH2, addr, data);
         else if (size == 1)
            Cs1WriteWord(MSH2, addr, data);
         else
            Cs1WriteLong(MSH2, addr, data);
         return 0;
      }
   }
   else if (addr >= 0x5000000 && addr <= 0x57fffff)
   {
      //dummy
   }
   else if (addr >= 0x5800000 && addr <= 0x58fffff)
   {
      //cs2
      {
         if (is_read)
         {
            if (size == 0)
               return Cs2ReadByte(MSH2, addr);
            else if (size == 1)
               return Cs2ReadWord(MSH2, addr);
            else
               return Cs2ReadLong(MSH2, addr);
         }
         else
         {
            if (size == 0)
               Cs2WriteByte(MSH2, addr, data);
            else if (size == 1)
               Cs2WriteWord(MSH2, addr, data);
            else
               Cs2WriteLong(MSH2, addr, data);
            return 0;
         }
      }
   }
   else if (addr >= 0x5a00000 && addr <= 0x5afffff)
   {
      //sound ram
      if (is_read)
      {
         if (size == 0)
            return SoundRamReadByte(addr);
         else if (size == 1)
            return SoundRamReadWord(addr);
         else
            return SoundRamReadLong(addr);
      }
      else
      {
         if (size == 0)
            SoundRamWriteByte(addr, data);
         else if (size == 1)
            SoundRamWriteWord(addr, data);
         else
            SoundRamWriteLong(addr, data);
         return 0;
      }
   }
   else if (addr >= 0x5b00000 && addr <= 0x5bfffff)
   {
      //scsp regs
      if (is_read)
      {
         if (size == 0)
            return ScspReadByte(addr);
         else if (size == 1)
            return ScspReadWord(addr);
         else
            return ScspReadLong(addr);
      }
      else
      {
         if (size == 0)
            ScspWriteByte(addr, data);
         else if (size == 1)
            ScspWriteWord(addr, data);
         else
            ScspWriteLong(addr, data);
         return 0;
      }
   }
   else if (addr >= 0x5c00000 && addr <= 0x5c7ffff)
   {
      //vdp1 ram
      if (is_read)
      {
         if (size == 0)
            return Vdp1RamReadByte(addr);
         else if (size == 1)
            return Vdp1RamReadWord(addr);
         else
            return Vdp1RamReadLong(addr);
      }
      else
      {
         if (size == 0)
            Vdp1RamWriteByte(addr, data);
         else if (size == 1)
            Vdp1RamWriteWord(addr, data);
         else
            Vdp1RamWriteLong(addr, data);
         return 0;
      }
   }
   else if (addr >= 0x5c80000 && addr <= 0x5cfffff)
   {
      //vdp1 framebuffer
      if (is_read)
      {
         if (size == 0)
            return Vdp1FrameBufferReadByte(addr);
         else if (size == 1)
            return Vdp1FrameBufferReadWord(addr);
         else
            return Vdp1FrameBufferReadLong(addr);
      }
      else
      {
         if (size == 0)
            Vdp1FrameBufferWriteByte(addr, data);
         else if (size == 1)
            Vdp1FrameBufferWriteWord(addr, data);
         else
            Vdp1FrameBufferWriteLong(addr, data);
         return 0;
      }
   }
   else if (addr >= 0x5d00000 && addr <= 0x5d7ffff)
   {
      //vdp1 registers
      if (is_read)
      {
         if (size == 0)
            return Vdp1ReadByte(addr);
         else if (size == 1)
            return Vdp1ReadWord(addr);
         else
            return Vdp1ReadLong(addr);
      }
      else
      {
         if (size == 0)
            Vdp1WriteByte(addr, data);
         else if (size == 1)
            Vdp1WriteWord(addr, data);
         else
            Vdp1WriteLong(addr, data);
         return 0;
      }
   }
   else if (addr >= 0x5e00000 && addr <= 0x5efffff)
   {
      //vdp2 ram
      if (is_read)
      {
         if (size == 0)
            return Vdp2RamReadByte(addr);
         else if (size == 1)
            return Vdp2RamReadWord(addr);
         else
            return Vdp2RamReadLong(addr);
      }
      else
      {
         if (size == 0)
            Vdp2RamWriteByte(addr, data);
         else if (size == 1)
            Vdp2RamWriteWord(addr, data);
         else
            Vdp2RamWriteLong(addr, data);
         return 0;
      }
   }
   else if (addr >= 0x5f00000 && addr <= 0x5f7ffff)
   {
      //vdp2 color ram
      if (is_read)
      {
         if (size == 0)
            return Vdp2ColorRamReadByte(addr);
         else if (size == 1)
            return Vdp2ColorRamReadWord(addr);
         else
            return Vdp2ColorRamReadLong(addr);
      }
      else
      {
         if (size == 0)
            Vdp2ColorRamWriteByte(addr, data);
         else if (size == 1)
            Vdp2ColorRamWriteWord(addr, data);
         else
            Vdp2ColorRamWriteLong(addr, data);
         return 0;
      }
   }
   else if (addr >= 0x5f80000 && addr <= 0x5fbffff)
   {
      //vdp2 registers
      if (is_read)
      {
         if (size == 0)
            return Vdp2ReadByte(addr);
         else if (size == 1)
            return Vdp2ReadWord(addr);
         else
            return Vdp2ReadLong(addr);
      }
      else
      {
         if (size == 0)
            Vdp2WriteByte(addr, data);
         else if (size == 1)
            Vdp2WriteWord(addr, data);
         else
            Vdp2WriteLong(addr, data);
         return 0;
      }
   }
   else if (addr >= 0x5fe0000 && addr <= 0x5feffff)
   {
      //scu registers
      if (is_read)
      {
         if (size == 0)
            return ScuReadByte(addr);
         else if (size == 1)
            return ScuReadWord(addr);
         else
            return ScuReadLong(addr);
      }
      else
      {
         if (size == 0)
            ScuWriteByte(addr, data);
         else if (size == 1)
            ScuWriteWord(addr, data);
         else
            ScuWriteLong(addr, data);
         return 0;
      }
   }
   else if (addr >= 0x6000000 && addr <= 0x7ffffff)
   {
      //scu registers
      if (is_read)
      {
         if (size == 0)
            return HighWramMemoryReadByte(addr);
         else if (size == 1)
            return HighWramMemoryReadWord(addr);
         else
            return HighWramMemoryReadLong(addr);
      }
      else
      {
         if (size == 0)
            HighWramMemoryWriteByte(addr, data);
         else if (size == 1)
            HighWramMemoryWriteWord(addr, data);
         else
            HighWramMemoryWriteLong(addr, data);
         return 0;
      }
   }
   assert(0);
   return 0;
}

void dma_tick(SH2_struct *sh, u32 *CHCR, u32 *SAR, u32 *DAR, u32 *TCR, u32 *VCRDMA, int * active)
{
   int src_increment = 0;
   int dst_increment = 0;
   u8 dest_inc_mode = (*CHCR >> 14) & 3;
   u8 src_inc_mode = (*CHCR >> 12) & 3;
   u8 size = (*CHCR >> 10) & 3;
   if (dest_inc_mode == 1)
      dst_increment = 1;
   else if (dest_inc_mode == 2)
      dst_increment = -1;

   if (src_inc_mode == 1)
      src_increment = 1;
   else if (src_inc_mode == 2)
      src_increment = -1;

   if (size == 0)
   {
      u8 source_val = sh2_dma_access(*SAR,0,1,0);
      sh2_dma_access(*DAR, source_val,0,0);
   }
   else if (size == 1)
   {
      u16 source_val = sh2_dma_access(*SAR, 0, 1, 1);
      sh2_dma_access(*DAR, source_val, 0, 1);
      src_increment *= 2;
      dst_increment *= 2;
   }
   else if (size == 2 || size == 3)
   {
      u32 source_val = sh2_dma_access(*SAR, 0, 1, 2);
      sh2_dma_access(*DAR, source_val, 0, 2);
      src_increment *= 4;
      dst_increment *= 4;
   }

   if(dst_increment > 0)
      SH2WriteNotify(*DAR, *DAR + dst_increment);
   else
      SH2WriteNotify(*DAR + dst_increment, *DAR);

   *TCR = *TCR - 1;
   *SAR = *SAR + src_increment;
   *DAR = *DAR + dst_increment;

   if (*TCR == 0)
   {
      *active = 0;

      if ((*CHCR >> 2) & 1)
         SH2SendInterrupt(sh, *VCRDMA, (sh->onchip.IPRA & 0xF00) >> 8);

      *CHCR |= 0x2;
   }
}

void tick_dma0(SH2_struct *sh)
{
   dma_tick(
      sh,
      &sh->onchip.CHCR0,
      &sh->onchip.SAR0,
      &sh->onchip.DAR0,
      &sh->onchip.TCR0,
      &sh->onchip.VCRDMA0,
      &sh->onchip.dma0_active);
}

void tick_dma1(SH2_struct *sh)
{
   dma_tick(
      sh,
      &sh->onchip.CHCR1,
      &sh->onchip.SAR1,
      &sh->onchip.DAR1,
      &sh->onchip.TCR1,
      &sh->onchip.VCRDMA1,
      &sh->onchip.dma1_active);//channel 0
}

void sh2_dma_exec(SH2_struct *sh, u32 cycles) {
   int i;

   if (!sh->onchip.dma0_active && !sh->onchip.dma1_active)
      return;

   for (i = 0; i < cycles; i++)
   {
      if ((sh->onchip.DMAOR >> 3) & 1)//round robin priority
      {
         //both channels are active, round robin
         if (sh->onchip.dma0_active && sh->onchip.dma1_active)
         {
            if (sh->onchip.dma_robin)
            {
               sh->onchip.dma_robin = 0;
               tick_dma0(sh);
            }
            else
            {
               tick_dma1(sh);//channel 1
            }
         }
         else
         {
            //only one channel is active
            if (sh->onchip.dma0_active)
               tick_dma0(sh);
            if (sh->onchip.dma1_active)
               tick_dma1(sh);
         }
      }
      else
      {
         //channel 0 > channel 1

         if(sh->onchip.dma0_active)
            tick_dma0(sh);//channel 0
         else if (sh->onchip.dma1_active)
            tick_dma1(sh);//channel 1
      }
   }
}

void DMAExec(SH2_struct *sh) {
   // If AE and NMIF bits are set, we can't continue
   if (sh->onchip.DMAOR & 0x6)
      return;

   if ( ((sh->onchip.CHCR0 & 0x3)==0x01)  && ((sh->onchip.CHCR1 & 0x3)==0x01) ) { // both channel wants DMA
      if (sh->onchip.DMAOR & 0x8) { // round robin priority
         LOG("dma\t: FIXME: two channel dma - round robin priority not properly implemented\n");
         DMATransfer(sh, &sh->onchip.CHCR0, &sh->onchip.SAR0,
		     &sh->onchip.DAR0,  &sh->onchip.TCR0,
		     &sh->onchip.VCRDMA0);
         DMATransfer(sh, &sh->onchip.CHCR1, &sh->onchip.SAR1,
		     &sh->onchip.DAR1,  &sh->onchip.TCR1,
                     &sh->onchip.VCRDMA1);
      }
      else { // channel 0 > channel 1 priority
         DMATransfer(sh, &sh->onchip.CHCR0, &sh->onchip.SAR0,
		     &sh->onchip.DAR0,  &sh->onchip.TCR0,
		     &sh->onchip.VCRDMA0);
         DMATransfer(sh, &sh->onchip.CHCR1, &sh->onchip.SAR1,
		     &sh->onchip.DAR1,  &sh->onchip.TCR1,
		     &sh->onchip.VCRDMA1);
      }
   }
   else { // only one channel wants DMA
	   if (((sh->onchip.CHCR0 & 0x3) == 0x01)) { // DMA for channel 0
         DMATransfer(sh, &sh->onchip.CHCR0, &sh->onchip.SAR0,
		     &sh->onchip.DAR0,  &sh->onchip.TCR0,
		     &sh->onchip.VCRDMA0);
         return;
      }
	   if (((sh->onchip.CHCR1 & 0x3) == 0x01)) { // DMA for channel 1
         DMATransfer(sh, &sh->onchip.CHCR1, &sh->onchip.SAR1,
		     &sh->onchip.DAR1,  &sh->onchip.TCR1,
		     &sh->onchip.VCRDMA1);
         return;
      }
   }
}

//////////////////////////////////////////////////////////////////////////////

/* set while the DMA controller copies (its bus accesses are not the CPU's) */
int sh2_dmac_active;

void DMATransfer(SH2_struct *sh, u32 *CHCR, u32 *SAR, u32 *DAR, u32 *TCR, u32 *VCRDMA)
{
   int size;
   u32 i, i2;

   if (!(*CHCR & 0x2)) { // TE is not set
      int srcInc;
      int destInc;

      sh2_dmac_active = 1;

      switch(*CHCR & 0x3000) {
         case 0x0000: srcInc = 0; break;
         case 0x1000: srcInc = 1; break;
         case 0x2000: srcInc = -1; break;
         default: srcInc = 0; break;
      }

      switch(*CHCR & 0xC000) {
         case 0x0000: destInc = 0; break;
         case 0x4000: destInc = 1; break;
         case 0x8000: destInc = -1; break;
         default: destInc = 0; break;
      }

      switch (size = ((*CHCR & 0x0C00) >> 10)) {
         case 0:
            for (i = 0; i < *TCR; i++) {
				MappedMemoryWriteByteNocache(sh, *DAR, MappedMemoryReadByteNocache(sh, *SAR));
               *SAR += srcInc;
               *DAR += destInc;
            }

            *TCR = 0;
            break;
         case 1:
            destInc *= 2;
            srcInc *= 2;

            for (i = 0; i < *TCR; i++) {
				MappedMemoryWriteWordNocache(sh, *DAR, MappedMemoryReadWordNocache(sh, *SAR));
               *SAR += srcInc;
               *DAR += destInc;
            }

            *TCR = 0;
            break;
         case 2:
            destInc *= 4;
            srcInc *= 4;

            for (i = 0; i < *TCR; i++) {
				MappedMemoryWriteLongNocache(sh, *DAR, MappedMemoryReadLongNocache(sh, *SAR));
               *DAR += destInc;
               *SAR += srcInc;
            }

            *TCR = 0;
            break;
         case 3:
            destInc *= 4;
            srcInc *= 4;

            for (i = 0; i < *TCR; i+=4) {
               for(i2 = 0; i2 < 4; i2++) {
				   MappedMemoryWriteLongNocache(sh, *DAR, MappedMemoryReadLongNocache(sh, *SAR));
                  *DAR += destInc;
                  *SAR += srcInc;
               }
            }

            *TCR = 0;
            break;
      }
      sh2_dmac_active = 0;
      SH2WriteNotify(destInc<0?*DAR:*DAR-i*destInc,i*abs(destInc));
   }

   if (*CHCR & 0x4)
      SH2SendInterrupt(sh, *VCRDMA, (sh->onchip.IPRA & 0xF00) >> 8);

   // Set Transfer End bit
   *CHCR |= 0x2;
}

//////////////////////////////////////////////////////////////////////////////
// Input Capture Specific
//////////////////////////////////////////////////////////////////////////////

void FASTCALL MSH2InputCaptureWriteWord(SH2_struct *sh, UNUSED u32 addr, UNUSED u16 data)
{
   // Set Input Capture Flag
   MSH2->onchip.FTCSR |= 0x80;

   // Copy FRC register to FICR
   FrtSync(MSH2);
   MSH2->onchip.FICR = MSH2->onchip.FRC.all;

   // Time for an Interrupt?
   if (MSH2->onchip.TIER & 0x80)
      SH2SendInterrupt(MSH2, (MSH2->onchip.VCRC >> 8) & 0x7F, (MSH2->onchip.IPRB >> 8) & 0xF);
}

//////////////////////////////////////////////////////////////////////////////

static void SSH2InputCapture(void);

/* In a game that needs it (DynarecSlaveWakeLate), the master's first input capture after SSHON
   reaches the slave at the end of the master's turn (SSH2InputCaptureFlush). */
static u32 ssh2_capture_late;
static int ssh2_capture_pending;

void SSH2InputCaptureStart(void)
{
   ssh2_capture_late = DynarecSlaveWakeLate();
}

void SSH2InputCaptureFlush(void)
{
   if (ssh2_capture_pending)
   {
      ssh2_capture_pending = 0;
      if (yabsys.IsSSH2Running)
         SSH2InputCapture();
   }
}

void FASTCALL SSH2InputCaptureWriteWord(SH2_struct *sh, UNUSED u32 addr, UNUSED u16 data)
{
   if (sh == MSH2 && ssh2_capture_late)
   {
      ssh2_capture_late = 0;
      ssh2_capture_pending = 1;
      return;
   }
   SSH2InputCapture();
}

static void SSH2InputCapture(void)
{
   // Set Input Capture Flag
   SSH2->onchip.FTCSR |= 0x80;

   // Copy FRC register to FICR
   FrtSync(SSH2);
   SSH2->onchip.FICR = SSH2->onchip.FRC.all;

   // Time for an Interrupt?
   if (SSH2->onchip.TIER & 0x80)
      SH2SendInterrupt(SSH2, (SSH2->onchip.VCRC >> 8) & 0x7F, (SSH2->onchip.IPRB >> 8) & 0xF);
}

//////////////////////////////////////////////////////////////////////////////
// SCI Specific
//////////////////////////////////////////////////////////////////////////////

void SCITransmitByte(UNUSED u8 val) {
}

//////////////////////////////////////////////////////////////////////////////

int SH2SaveState(SH2_struct *context, void ** stream)
{
   int offset;
   sh2regs_struct regs;

	// Write header
	if (context->isslave == 0)
		offset = MemStateWriteHeader(stream, "MSH2", 3);
	else
	{
		offset = MemStateWriteHeader(stream, "SSH2", 3);
		MemStateWrite((void *)&yabsys.IsSSH2Running, 1, 1, stream);
	}

   // Write registers
   SH2GetRegisters(context, &regs);
   MemStateWrite((void *)&regs, sizeof(sh2regs_struct), 1, stream);

   // Write onchip registers, the timers' counts brought up to the clock
   FrtSync(context);
   WdtSync(context);
   MemStateWrite((void *)&context->onchip, sizeof(Onchip_struct), 1, stream);

   // Write internal variables
   // FIXME: write the clock divisor rather than the shift amount for
   // backward compatibility (fix this next time the save state version
   // is updated)
   context->frc.shift = 1 << context->frc.shift;
   MemStateWrite((void *)&context->frc, sizeof(context->frc), 1, stream);
   {
      u32 div = context->frc.shift;
      context->frc.shift = 0;
      while ((div >>= 1) != 0)
         context->frc.shift++;
   }
   MemStateWrite((void *)context->interrupts, sizeof(interrupt_struct), MAX_INTERRUPTS, stream);
   MemStateWrite((void *)&context->NumberOfInterrupts, sizeof(u32), 1, stream);
   MemStateWrite((void *)context->AddressArray, sizeof(u32), 0x100, stream);
   MemStateWrite((void *)context->DataArray, sizeof(u8), 0x1000, stream);
   MemStateWrite((void *)&context->delay, sizeof(u32), 1, stream);
   MemStateWrite((void *)&context->cycles, sizeof(u32), 1, stream);
   MemStateWrite((void *)&context->isslave, sizeof(u8), 1, stream);
   MemStateWrite((void *)&context->isIdle, sizeof(u8), 1, stream);
   MemStateWrite((void *)&context->instruction, sizeof(u16), 1, stream);
   // Version 2: the recompiler's carried time
   {
      u32 carry[4] = { 0, 0, 0, 0 };
      DynarecCarryGet(context->isslave, carry);
      MemStateWrite((void *)carry, sizeof(u32), 4, stream);
   }
   // Version 3: whether the slave's first input capture is still to come late
   if (context->isslave)
      MemStateWrite((void *)&ssh2_capture_late, sizeof(u32), 1, stream);

   return MemStateFinishHeader(stream, offset);
}

//////////////////////////////////////////////////////////////////////////////

int SH2LoadState(SH2_struct *context, const void * stream, int version, int size)
{
   sh2regs_struct regs;

   if (context->isslave == 1)
      MemStateRead((void *)&yabsys.IsSSH2Running, 1, 1, stream);

   // Read registers
   MemStateRead((void *)&regs, sizeof(sh2regs_struct), 1, stream);
   SH2SetRegisters(context, &regs);

   // Read onchip registers. The WDT's own variables are not in a state: they stay as the clock
   // has them.
   WdtSync(context);
   MemStateRead((void *)&context->onchip, sizeof(Onchip_struct), 1, stream);

   // Read internal variables
   MemStateRead((void *)&context->frc, sizeof(context->frc), 1, stream);
   {  // FIXME: backward compatibility hack (see SH2SaveState() comment)
      u32 div = context->frc.shift;
      context->frc.shift = 0;
      while ((div >>= 1) != 0)
         context->frc.shift++;
   }
   TimersRestart(context);
   MemStateRead((void *)context->interrupts, sizeof(interrupt_struct), MAX_INTERRUPTS, stream);
   MemStateRead((void *)&context->NumberOfInterrupts, sizeof(u32), 1, stream);
   /* the count indexes the pending list: a state that claims more than it
      holds is refused */
   if (context->NumberOfInterrupts > MAX_INTERRUPTS)
   {
      context->NumberOfInterrupts = 0;
      return -1;
   }
   MemStateRead((void *)context->AddressArray, sizeof(u32), 0x100, stream);
   MemStateRead((void *)context->DataArray, sizeof(u8), 0x1000, stream);
   MemStateRead((void *)&context->delay, sizeof(u32), 1, stream);
   MemStateRead((void *)&context->cycles, sizeof(u32), 1, stream);
   MemStateRead((void *)&context->isslave, sizeof(u8), 1, stream);
   MemStateRead((void *)&context->isIdle, sizeof(u8), 1, stream);
   MemStateRead((void *)&context->instruction, sizeof(u16), 1, stream);
   // The recompiler's carried time: none in a version 1 state
   {
      u32 carry[4] = { 0, 0, 0, 0 };
      if (version >= 2)
         MemStateRead((void *)carry, sizeof(u32), 4, stream);
      DynarecCarrySet(context->isslave, carry);
   }
   if (context->isslave)
   {
      ssh2_capture_late = 0;
      ssh2_capture_pending = 0;
      if (version >= 3)
         MemStateRead((void *)&ssh2_capture_late, sizeof(u32), 1, stream);
   }

   // The SH2 dynarec is resynchronised in YabLoadStateStream() once work
   // RAM has been restored as well

   return size;
}

//////////////////////////////////////////////////////////////////////////////
