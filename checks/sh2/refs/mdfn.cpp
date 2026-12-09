/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The SH-2 check, a reference: Mednafen 1.32.1's SH-2 (ss/sh7095.inc and its tables, GPL-2.0-or-later,
   included from Mednafen's tree at build time; nothing of it is copied here). The CPU is built as
   ss.cpp builds it, without the instruction cache's emulation and in its debugger's mode (which
   keeps the address of the instruction about to run), on a bus that holds the check's three
   windows and refuses the rest.

   mdfn CASES OUT [-only ID]   one result per case; -only prints that case's end state as text

   A case is refused (its status says why) when the program reads or writes outside the windows
   (the cache's own address ranges and the on-chip registers included) or at a misaligned address, writes over its own code without saying so (SH2C_F_SMC), runs
   outside its code, or does not reach its end address within its step limit. */
#include <mednafen/mednafen.h>
#include <mednafen/state.h>
#include <bitset>
#include <xmmintrin.h>
#include <emmintrin.h>
#include <algorithm>
using namespace Mednafen;
#include "ss.h"
#include "case.h"

namespace MDFN_IEN_SS
{
uint32 ss_horrible_hacks;
event_list_entry events[SS_EVENT__COUNT];
void SS_SetEventNT(event_list_entry* e, const sscpu_timestamp_t next_timestamp) { e->event_time = next_timestamp; }
unsigned wb_frame;   /* the local Mednafen's interrupt log reads these two */
namespace VDP2 { static INLINE int PeekLine(void) { return 0; } }

#define private public   /* the pipeline's addresses are private */
#include "sh7095.h"
#undef private

static uint8 NoVector(void) { return 0; }
SH7095 CPU[2]{ {"SH2-M", SS_EVENT_SH2_M_DMA, NoVector}, {"SH2-S", SS_EVENT_SH2_S_DMA, NoVector} };

#define SH7095_EXT_MAP_GRAN_BITS 16
static uintptr_t SH7095_FastMap[1U << (32 - SH7095_EXT_MAP_GRAN_BITS)];
int32 SH7095_mem_timestamp;
static uint32 SH7095_BusLock;
static uint32 SH7095_DB;
static std::bitset<1U << (27 - SH7095_EXT_MAP_GRAN_BITS)> FMIsWriteable;
static uint16 fmap_dummy[(1U << SH7095_EXT_MAP_GRAN_BITS) / sizeof(uint16)];

static INLINE void DBG_AddBranchTrace(unsigned which, uint32 to, int exception, unsigned vecnum = 0) { }
template<unsigned which> static INLINE void DBG_CPUHandler(void) { }

/* The windows, each in a 64 KB piece of memory as Mednafen keeps RAM: 16-bit words in host order */
static uint16 win16[SH2C_NWIN][0x10000 / 2];
static unsigned bad;           /* why the running case is refused, or 0 */
static const struct sh2case* running;

/* A store over an instruction the CPU has already fetched (the two after the one running) is
   not seen on the chip's pipeline, which Mednafen models and Ymir does not: such a case is
   refused, with a margin. */
static INLINE bool InFetchWindow(uint32 A);

static INLINE uint16* WinAt(uint32 A, unsigned size, uint32* off, bool IsWrite)
{
 const int w = sh2c_window(A);

 if(w < 0 || (A & (size - 1)) || (IsWrite && (sh2c_code_write(running, A) || InFetchWindow(A))))
 {
  if(!bad)
   bad = S_BADACCESS;
  return nullptr;
 }
 *off = A & 0xFFFF;
 return win16[w];
}

template<typename T, bool IsWrite>
static INLINE void BusRW_DB_CS0(const uint32 A, uint32& DB, const bool BurstHax, int32* SH2DMAHax)
{
 uint32 off;
 uint16* const m = WinAt(A, sizeof(T), &off, IsWrite);

 if(!m)
  return;

 if(IsWrite)
  ne16_wbo_be<T>(m, off, DB >> (((A & 1) ^ (2 - sizeof(T))) << 3));
 else
  DB = (DB & 0xFFFF0000) | ne16_rbo_be<uint16>(m, off & 0xFFFE);
}

template<typename T, bool IsWrite>
static INLINE void BusRW_DB_CS3(const uint32 A, uint32& DB, const bool BurstHax, int32* SH2DMAHax)
{
 uint32 off;
 uint16* const m = WinAt(A, sizeof(T), &off, IsWrite);

 if(!m)
  return;

 if(!IsWrite || sizeof(T) == 4)
  ne16_rwbo_be<uint32, IsWrite>(m, off & 0xFFFC, &DB);
 else
  ne16_wbo_be<T>(m, off, DB >> (((A & 3) ^ (4 - sizeof(T))) << 3));
}

template<typename T, bool IsWrite>
static INLINE void BusRW_DB_CS12(const uint32 A, uint32& DB, const bool BurstHax, int32* SH2DMAHax)
{
 if(!IsWrite)
  DB = 0;
 BusRW_DB_CS3<T, IsWrite>(A, DB, BurstHax, SH2DMAHax);
}

#include "sh7095.inc"

static INLINE bool InFetchWindow(uint32 A)
{
 return ((A & 0x1FFFFFFF) | 3) - (CPU[0].PC_ID & 0x1FFFFFFE) < 8;
}

/* Data accesses outside the external bus (the cache's purge, address and data areas, the
   on-chip registers) refuse the case: what a read there returns is the cache's state or
   undefined, and the references model it differently. The divider's registers are let through
   for the cases that say they use them. */
static uint8 (MDFN_FASTCALL *in_r8[8])(uint32);
static uint16 (MDFN_FASTCALL *in_r16[8])(uint32);
static uint32 (MDFN_FASTCALL *in_r32[8])(uint32);
static void (MDFN_FASTCALL *in_w8[8])(uint32, uint8);
static void (MDFN_FASTCALL *in_w16[8])(uint32, uint16);
static void (MDFN_FASTCALL *in_w32[8])(uint32, uint32);

static INLINE void Internal(uint32 A)
{
 if((running->flags & SH2C_F_DIVU) && A >= 0xFFFFFF00 && A <= 0xFFFFFF3F)
  return;
 if(!bad)
  bad = S_BADACCESS;
}
template<unsigned r> static uint8 MDFN_FASTCALL InR8(uint32 A) { Internal(A); return in_r8[r](A); }
template<unsigned r> static uint16 MDFN_FASTCALL InR16(uint32 A) { Internal(A); return in_r16[r](A); }
template<unsigned r> static uint32 MDFN_FASTCALL InR32(uint32 A) { Internal(A); return in_r32[r](A); }
template<unsigned r> static void MDFN_FASTCALL InW8(uint32 A, uint8 V) { Internal(A); in_w8[r](A, V); }
template<unsigned r> static void MDFN_FASTCALL InW16(uint32 A, uint16 V) { Internal(A); in_w16[r](A, V); }
template<unsigned r> static void MDFN_FASTCALL InW32(uint32 A, uint32 V) { Internal(A); in_w32[r](A, V); }
template<unsigned r> static void WatchRegion(SH7095& c)
{
 in_r8[r] = c.MRFP8[r]; in_r16[r] = c.MRFP16[r]; in_r32[r] = c.MRFP32[r];
 in_w8[r] = c.MWFP8[r]; in_w16[r] = c.MWFP16[r]; in_w32[r] = c.MWFP32[r];
 c.MRFP8[r] = InR8<r>; c.MRFP16[r] = InR16<r>; c.MRFP32[r] = InR32<r>;
 c.MWFP8[r] = InW8<r>; c.MWFP16[r] = InW16<r>; c.MWFP32[r] = InW32<r>;
}
static void WatchInternal(SH7095& c)
{
 WatchRegion<2>(c); WatchRegion<3>(c); WatchRegion<4>(c); WatchRegion<5>(c); WatchRegion<6>(c); WatchRegion<7>(c);
}

static void Start(SH7095& c, const struct sh2case* cs)
{
 for(unsigned w = 0; w < SH2C_NWIN; w++)
 {
  uint16* const m = win16[w] + ((sh2c_win[w].base & 0xFFFF) >> 1);

  for(uint32 i = 0; i < sh2c_win[w].len; i += 2)
   m[i >> 1] = (cs->mem[w][i] << 8) | cs->mem[w][i + 1];
 }
 SH7095_mem_timestamp = 0;
 SH7095_BusLock = 0;
 SH7095_DB = 0;
 c.timestamp = 0;
 c.TruePowerOn();
 c.Reset(true);
 c.EPending = 0;
 for(unsigned i = 0; i < 16; i++)
  c.R[i] = cs->reg[i];
 c.SR = cs->reg[C_SR] & 0x3F3;
 c.GBR = cs->reg[C_GBR];
 c.VBR = cs->reg[C_VBR];
 c.MACH = cs->reg[C_MACH];
 c.MACL = cs->reg[C_MACL];
 c.PR = cs->reg[C_PR];
 c.RecalcPendingIntPEX();
 /* The pipeline as a branch to the starting address leaves it */
 {
  const uint32 pc = cs->reg[C_PC];
  const uint16 i0 = *(uint16*)(SH7095_FastMap[pc >> SH7095_EXT_MAP_GRAN_BITS] + pc);
  const uint16 i1 = *(uint16*)(SH7095_FastMap[(pc + 2) >> SH7095_EXT_MAP_GRAN_BITS] + pc + 2);

  c.PC_ID = pc;
  c.Pipe_ID = i0 | ((uint32)InstrDecodeTab[i0] << 24);
  c.PC_IF = pc + 2;
  c.Pipe_IF = i1;
  c.PC = pc + 4;
 }
}

static void Run(const struct sh2case* cs, struct sh2res* o, bool show)
{
 SH7095& c = CPU[0];
 uint32 n;

 bad = 0;
 running = cs;
 Start(c, cs);
 for(n = 0; n < cs->steps && c.PC_ID != cs->end_pc && !bad; n++)
 {
  if((c.PC_ID & 1) || c.PC_ID - sh2c_win[0].base >= SH2C_CODE_LEN)
  {
   bad = S_BADPC;
   break;
  }
  c.Step<0, false, true>();
  if(c.EPending & (0xFFU << SH7095::EPENDING_PEXBITS_SHIFT) & ~(1U << (SH7095::PEX_INT + SH7095::EPENDING_PEXBITS_SHIFT)))
   bad = S_BADACCESS;   /* an address error is pending */
 }
 o->id = cs->id;
 o->status = bad ? bad : (c.PC_ID == cs->end_pc ? S_OK : S_TIMEOUT);
 o->steps = n;
 for(unsigned i = 0; i < 16; i++)
  o->reg[i] = c.R[i];
 o->reg[C_SR] = c.SR; o->reg[C_GBR] = c.GBR; o->reg[C_VBR] = c.VBR;
 o->reg[C_MACH] = c.MACH; o->reg[C_MACL] = c.MACL; o->reg[C_PR] = c.PR; o->reg[C_PC] = c.PC_ID;
 for(unsigned w = 0; w < SH2C_NWIN; w++)
 {
  static uint8 buf[0x4000];
  const uint16* const m = win16[w] + ((sh2c_win[w].base & 0xFFFF) >> 1);

  for(uint32 i = 0; i < sh2c_win[w].len; i += 2)
  {
   buf[i] = m[i >> 1] >> 8;
   buf[i + 1] = m[i >> 1];
  }
  o->hash[w] = sh2c_hash(buf, sh2c_win[w].len);
 }
 if(show)
 {
  sh2r_print("mdfn", o);
  for(unsigned w = 0; w < SH2C_NWIN; w++)
  {
   const uint16* const m = win16[w] + ((sh2c_win[w].base & 0xFFFF) >> 1);

   for(uint32 i = 0; i < sh2c_win[w].len; i++)
   {
    const uint8 b = (i & 1) ? (uint8)m[i >> 1] : (uint8)(m[i >> 1] >> 8);

    if(b != cs->mem[w][i])
     printf(" %08X: %02X -> %02X\n", sh2c_win[w].base + i, cs->mem[w][i], b);
   }
  }
 }
}

}

int main(int argc, char** argv)
{
 using namespace MDFN_IEN_SS;
 static uint8 mem[SH2C_NWIN][0x4000];
 struct sh2case c;
 struct sh2res o;
 uint32 count;
 long only = -1;

 if(argc < 3)
 {
  fprintf(stderr, "mdfn CASES OUT [-only ID]\n");
  return 2;
 }
 for(int i = 3; i < argc; i++)
  if(!strcmp(argv[i], "-only") && i + 1 < argc)
   only = atol(argv[++i]);

 for(uint64 A = 0; A < 1ULL << 32; A += (1U << SH7095_EXT_MAP_GRAN_BITS))
  SH7095_FastMap[A >> SH7095_EXT_MAP_GRAN_BITS] = (uintptr_t)fmap_dummy - A;
 for(unsigned w = 0; w < SH2C_NWIN; w++)
 {
  for(uint32 hi = 0; hi < 0x40000000; hi += 0x20000000)
  {
   const uint32 A = (sh2c_win[w].base & ~0xFFFFU) + hi;
   SH7095_FastMap[A >> SH7095_EXT_MAP_GRAN_BITS] = (uintptr_t)win16[w] - A;
  }
  c.mem[w] = mem[w];
 }
 CPU[0].Init(false, false);
 CPU[0].SetDebugMode(true);
 WatchInternal(CPU[0]);

 FILE* in = sh2c_open(argv[1], &count);
 FILE* out = only < 0 ? sh2r_create(argv[2], count) : nullptr;

 for(uint32 k = 0; k < count && sh2c_next(in, &c); k++)
 {
  if(only >= 0 && c.id != (uint32)only)
   continue;
  memset(&o, 0, sizeof(o));
  Run(&c, &o, only >= 0);
  if(out)
   fwrite(&o, sizeof(o), 1, out);
 }
 if(out)
  fclose(out);
 return 0;
}
