/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  Copyright 2003-2005 Guillaume Duhamel
    Copyright 2004-2006, 2013 Theo Berkau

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

#ifndef SH2CORE_H
#define SH2CORE_H

#include "core.h"
#include "memory.h"
#include "sh2cache.h"

#define MAX_INTERRUPTS 50

#ifdef MACH
#undef MACH
#endif

typedef struct
{
   u32 R[16];

#ifdef WORDS_BIGENDIAN
  union {
    struct {
      u32 reserved1:22;
      u32 M:1;
      u32 Q:1;
      u32 I:4;
      u32 reserved0:2;
      u32 S:1;
      u32 T:1;
    } part;
    u32 all;
  } SR;
#else
  union {
    struct {
      u32 T:1;
      u32 S:1;
      u32 reserved0:2;
      u32 I:4;
      u32 Q:1;
      u32 M:1;
      u32 reserved1:22;
    } part;
    u32 all;
  } SR;
#endif

   u32 GBR;
   u32 VBR;
   u32 MACH;
   u32 MACL;
   u32 PR;
   u32 PC;
} sh2regs_struct;

typedef struct
{
   u8 SMR;     // 0xFFFFFE00
   u8 BRR;     // 0xFFFFFE01
   u8 SCR;     // 0xFFFFFE02
   u8 TDR;     // 0xFFFFFE03
   u8 SSR;     // 0xFFFFFE04
   u8 RDR;     // 0xFFFFFE05
   u8 TIER;    // 0xFFFFFE10
   u8 FTCSR;   // 0xFFFFFE11

#ifdef WORDS_BIGENDIAN
  union {
    struct {
      u16 H:8; // 0xFFFFFE12
      u16 L:8; // 0xFFFFFE13
    } part;
    u16 all;
  } FRC;
#else
  union {
    struct {
      u16 L:8; // 0xFFFFFE13
      u16 H:8; // 0xFFFFFE12
    } part;
    u16 all;
  } FRC;
#endif
   u16 OCRA;   // 0xFFFFFE14/0xFFFFFE15
   u16 OCRB;   // 0xFFFFFE14/0xFFFFFE15
   u8 TCR;     // 0xFFFFFE16
   u8 TOCR;    // 0xFFFFFE17
   u16 FICR;   // 0xFFFFFE18
               // 0xFFFFFE19
   u16 IPRB;   // 0xFFFFFE60
   u16 VCRA;   // 0xFFFFFE62
   u16 VCRB;   // 0xFFFFFE64
   u16 VCRC;   // 0xFFFFFE66
   u16 VCRD;   // 0xFFFFFE68
   u8 DRCR0;   // 0xFFFFFE71
   u8 DRCR1;   // 0xFFFFFE72
   u8 WTCSR;   // 0xFFFFFE80
   u8 WTCNT;   // 0xFFFFFE81
   u8 RSTCSR;  // 0xFFFFFE83
   u8 SBYCR;   // 0xFFFFFE91
   u8 CCR;     // 0xFFFFFE92
   u16 ICR;    // 0xFFFFFEE0
   u16 IPRA;   // 0xFFFFFEE2
   u16 VCRWDT; // 0xFFFFFEE4
   u32 DVSR;   // 0xFFFFFF00
   u32 DVDNT;  // 0xFFFFFF04
   u32 DVCR;   // 0xFFFFFF08
   u32 VCRDIV; // 0xFFFFFF0C
   u32 DVDNTH; // 0xFFFFFF10
   u32 DVDNTL; // 0xFFFFFF14
   u32 DVDNTUH; // 0xFFFFFF18
   u32 DVDNTUL; // 0xFFFFFF1C
#ifdef WORDS_BIGENDIAN
  union {
    struct {
      u32 H:16; // 0xFFFFFF40
      u32 L:16; // 0xFFFFFF42
    } part;
    u16 all;
  } BARA;

  union {
    struct {
      u32 H:16; // 0xFFFFFF44
      u32 L:16; // 0xFFFFFF46
    } part;
    u16 all;
  } BAMRA;
#else
  union {
    struct {
      u32 L:16; // 0xFFFFFF42
      u32 H:16; // 0xFFFFFF40
    } part;
    u16 all;
  } BARA;

  union {
    struct {
      u32 L:16; // 0xFFFFFF46
      u32 H:16; // 0xFFFFFF44
    } part;
    u16 all;
  } BAMRA;
#endif
   u32 BBRA;   // 0xFFFFFF48
#ifdef WORDS_BIGENDIAN
  union {
    struct {
      u32 H:16; // 0xFFFFFF60
      u32 L:16; // 0xFFFFFF62
    } part;
    u16 all;
  } BARB;

  union {
    struct {
      u32 H:16; // 0xFFFFFF64
      u32 L:16; // 0xFFFFFF66
    } part;
    u16 all;
  } BAMRB;
#else
  union {
    struct {
      u32 L:16; // 0xFFFFFF62
      u32 H:16; // 0xFFFFFF60
    } part;
    u16 all;
  } BARB;

  union {
    struct {
      u32 L:16; // 0xFFFFFF66
      u32 H:16; // 0xFFFFFF64
    } part;
    u16 all;
  } BAMRB;
#endif
   u32 BBRB;   // 0xFFFFFF68
#ifdef WORDS_BIGENDIAN
  union {
    struct {
      u32 H:16; // 0xFFFFFF70
      u32 L:16; // 0xFFFFFF72
    } part;
    u16 all;
  } BDRB;

  union {
    struct {
      u32 H:16; // 0xFFFFFF74
      u32 L:16; // 0xFFFFFF76
    } part;
    u16 all;
  } BDMRB;
#else
  union {
    struct {
      u32 L:16; // 0xFFFFFF72
      u32 H:16; // 0xFFFFFF70
    } part;
    u16 all;
  } BDRB;

  union {
    struct {
      u32 L:16; // 0xFFFFFF76
      u32 H:16; // 0xFFFFFF74
    } part;
    u16 all;
  } BDMRB;
#endif
   u32 BRCR;   // 0xFFFFFF78
   u32 SAR0;   // 0xFFFFFF80
   u32 DAR0;   // 0xFFFFFF84
   u32 TCR0;   // 0xFFFFFF88
   u32 CHCR0;  // 0xFFFFFF8C
   u32 SAR1;   // 0xFFFFFF90
   u32 DAR1;   // 0xFFFFFF94
   u32 TCR1;   // 0xFFFFFF98
   u32 CHCR1;  // 0xFFFFFF9C
   u32 VCRDMA0;// 0xFFFFFFA0
   u32 VCRDMA1;// 0xFFFFFFA8
   u32 DMAOR;  // 0xFFFFFFB0
   u16 BCR1;   // 0xFFFFFFE0
   u16 BCR2;   // 0xFFFFFFE4
   u16 WCR;    // 0xFFFFFFE8
   u16 MCR;    // 0xFFFFFFEC
   u16 RTCSR;  // 0xFFFFFFF0
   u16 RTCNT;  // 0xFFFFFFF4
   u16 RTCOR;  // 0xFFFFFFF8
   cache_enty cache;
   int dma0_active;
   int dma1_active;
   int dma_robin;
} Onchip_struct;

typedef struct
{
   u8 vector;
   u8 level;
} interrupt_struct;

enum SHMODELTYPE
{
   SHMT_SH1,
   SHMT_SH2
};

typedef struct SH2Interface_struct SH2Interface_struct;

struct SH2_struct
{
   enum SHMODELTYPE model;

   void *opcodes[0x10000];
   void *fetchlist[0x100];

   writebytefunc WriteByteList[0x1000];
   writewordfunc WriteWordList[0x1000];
   writelongfunc WriteLongList[0x1000];

   readbytefunc ReadByteList[0x1000];
   readwordfunc ReadWordList[0x1000];
   readlongfunc ReadLongList[0x1000];

   writebytefunc MappedMemoryWriteByte;
   writewordfunc MappedMemoryWriteWord;
   writelongfunc MappedMemoryWriteLong;

   readbytefunc MappedMemoryReadByte;
   readwordfunc MappedMemoryReadWord;
   readlongfunc MappedMemoryReadLong;

   sh2regs_struct regs;
   Onchip_struct onchip;

   struct
   {
      u32 leftover;
      u32 shift;
   } frc;

   struct
   {
        int isenable;
        int isinterval;
        u32 leftover;
        u32 shift;
   } wdt;

   /* The FRT and WDT run lazily (sh2core.c, SH2TimersDue). clock: the cycles the frame loop has
      given this CPU's timers, one slice at a time. due: the clock reading of the next event
      either timer has. frt_last and wdt_last: the reading each timer's count stands at. None of
      it is saved: a load starts both timers from the clock's reading. */
   struct
   {
      u64 clock;
      u64 due;
      u64 frt_last;
      u64 frt_due;
      u64 wdt_last;
      u64 wdt_due;
   } timers;

   interrupt_struct interrupts[MAX_INTERRUPTS];
   u32 NumberOfInterrupts;
   u32 AddressArray[0x100];
   u8 DataArray[0x1000];
   u32 delay;
   u32 cycles;
   u8 isslave;
   u8 isIdle;
   u8 isSleeping;
   u16 instruction;

};

/* An SH-2 engine: the interpreter (sh2int.c) or the recompiler
   (sh2_dynarec/), chosen at start (SH2Init). What the two do differently;
   interrupts are the interpreter's in both. The recompiler runs whole frames
   itself (YabauseDynarecOneFrameExecC), so its Exec is never called. */
struct SH2Interface_struct
{
   int (*Init)(enum SHMODELTYPE model, SH2_struct *msh, SH2_struct *ssh);
   void (*DeInit)();
   void (*Reset)(SH2_struct *context);
   void FASTCALL (*Exec)(SH2_struct *context, u32 cycles);

   void (*GetRegisters)(SH2_struct *context, sh2regs_struct *regs);
   u32 (*GetVBR)(SH2_struct *context);
   u32 (*GetPC)(SH2_struct *context);

   void (*SetRegisters)(SH2_struct *context, const sh2regs_struct *regs);
   void (*SetGPR)(SH2_struct *context, int num, u32 value);
   void (*SetSR)(SH2_struct *context, u32 value);
   void (*SetGBR)(SH2_struct *context, u32 value);
   void (*SetVBR)(SH2_struct *context, u32 value);
   void (*SetMACH)(SH2_struct *context, u32 value);
   void (*SetMACL)(SH2_struct *context, u32 value);
   void (*SetPR)(SH2_struct *context, u32 value);
   void (*SetPC)(SH2_struct *context, u32 value);

   /* Code written over in RAM (SCU DMA, cheats); NULL where it needs nothing */
   void (*WriteNotify)(u32 start, u32 length);
};

extern SH2_struct *MSH2;
extern SH2_struct *SSH2;
extern int sh2_dmac_active;
extern SH2Interface_struct *SH2Core;

int SH2Init(int coreid);
void SH2DeInit(void);
void SH2Reset(SH2_struct *context);
void SH2PowerOn(SH2_struct *context);
void FASTCALL SH2Exec(SH2_struct *context, u32 cycles);
void SH2TimersDue(SH2_struct *sh);
#ifndef NDEBUG
void SH2TimersCheck(const SH2_struct *sh);
#endif
/* A slice's end: its cycles go to the CPU's FRT and WDT. The timers run only when one has an
   event due by then; the slices before it count through the clock alone. */
static INLINE void SH2TimersExec(SH2_struct *sh, u32 cycles)
{
#ifndef NDEBUG
   SH2TimersCheck(sh);
#endif
   sh->timers.clock += cycles;
   if (UNLIKELY(sh->timers.clock >= sh->timers.due))
      SH2TimersDue(sh);
}
void SH2SendInterrupt(SH2_struct *context, u8 vector, u8 level);
void SH2NMI(SH2_struct *context);

void SH2GetRegisters(SH2_struct *context, sh2regs_struct * r);
void SH2SetRegisters(SH2_struct *context, sh2regs_struct * r);
void SH2WriteNotify(u32 start, u32 length);

void DMAExec(SH2_struct *sh);
void DMATransfer(SH2_struct *sh, u32 *CHCR, u32 *SAR, u32 *DAR, u32 *TCR, u32 *VCRDMA);
void sh2_dma_exec(SH2_struct *sh, u32 cycles);

u8 FASTCALL OnchipReadByte(SH2_struct *sh, u32 addr);
u16 FASTCALL OnchipReadWord(SH2_struct *sh, u32 addr);
u32 FASTCALL OnchipReadLong(SH2_struct *sh, u32 addr);
void FASTCALL OnchipWriteByte(SH2_struct *sh, u32 addr, u8 val);
void FASTCALL OnchipWriteWord(SH2_struct *sh, u32 addr, u16 val);
void FASTCALL OnchipWriteLong(SH2_struct *sh, u32 addr, u32 val);

u32 FASTCALL AddressArrayReadLong(SH2_struct *sh, u32 addr);
void FASTCALL AddressArrayWriteLong(SH2_struct *sh, u32 addr, u32 val);

/* Set for the games whose reads of the data array, with the cache on in
   four-way mode, need nonzero contents (sh2core.c, DataArrayStandIn) */
extern int sh2_data_array_standin;
u8 FASTCALL DataArrayReadByte(SH2_struct *sh, u32 addr);
u16 FASTCALL DataArrayReadWord(SH2_struct *sh, u32 addr);
u32 FASTCALL DataArrayReadLong(SH2_struct *sh, u32 addr);
void FASTCALL DataArrayWriteByte(SH2_struct *sh, u32 addr, u8 val);
void FASTCALL DataArrayWriteWord(SH2_struct *sh, u32 addr, u16 val);
void FASTCALL DataArrayWriteLong(SH2_struct *sh, u32 addr, u32 val);

void FASTCALL MSH2InputCaptureWriteWord(SH2_struct *sh, u32 addr, u16 data);
void FASTCALL SSH2InputCaptureWriteWord(SH2_struct *sh, u32 addr, u16 data);

int SH2SaveState(SH2_struct *context, void ** stream);
int SH2LoadState(SH2_struct *context, const void * stream, int version, int size);

u32 sh2_dma_access(u32 addr, u32 data, int is_read, int size);

/* Whether the recompiler runs the SH-2s, rather than the interpreter */
#if defined(SH2_DYNAREC)
extern SH2Interface_struct SH2Dynarec;
#define SH2IsRecompiled() (SH2Core == &SH2Dynarec)
#else
#define SH2IsRecompiled() 0
#endif

#endif
