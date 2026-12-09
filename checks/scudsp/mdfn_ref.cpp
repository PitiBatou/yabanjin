// Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
// The SCU DSP check's reference: Mednafen 1.32.1's SCU DSP (ss/scu_dsp_*.cpp, compiled from its tree by
// build.sh ref; GPL-2.0-or-later) behind a C interface, for scudspcheck.c. What Mednafen keeps in
// scu.inc is here in the little the comparison needs: the DSP's state, the step loop, and the
// DMA table (random programs hold no DMA: its entries only move on to the next instruction).
#include "ss.h"
#include "scu.h"

namespace MDFN_IEN_SS
{
#include "scu_dsp_common.inc"

DSPS DSP;

void SCU_SetInt(unsigned which, bool active) {}
void DSP_FinishPRAMDMA(void) {}

template<bool looped>
static void DMAStub(void)
{
 DSP_InstrPre<looped>();
}

extern void (*const DSP_DMAFuncTable[2][8][8])(void) =
{
 { {DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>},
   {DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>},
   {DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>},
   {DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>},
   {DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>},
   {DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>},
   {DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>},
   {DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>,DMAStub<false>} },
 { {DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>},
   {DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>},
   {DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>},
   {DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>},
   {DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>},
   {DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>},
   {DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>},
   {DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>,DMAStub<true>} }
};

extern "C" {

// The state scudspmdfn.c exchanges: the registers both DSPs have
struct mdfn_scudsp
{
 uint32 prog[256];
 uint32 md[4][64];
 uint8 ct[4];
 uint32 rx, ry, ra0, wa0;
 uint64 ac, p;         // 48 bits
 uint8 pc, top;        // pc: of the instruction that runs next
 uint16 lop;
 uint8 z, s, c, v;
 uint8 running;        // out: 0 after END or ENDI
 uint32 ntrace;        // out: the instructions run, and the addresses of the first 64
 uint8 trace[64];
};

void mdfn_scudsp_run(struct mdfn_scudsp *st, unsigned steps)
{
 memset(&DSP, 0, sizeof(DSP));
 for(unsigned i = 0; i < 256; i++)
  DSP.ProgRAM[i] = DSP_DecodeInstruction(st->prog[i]);
 memcpy(DSP.DataRAM, st->md, sizeof(DSP.DataRAM));
 for(unsigned i = 0; i < 4; i++)
  DSP.CT[i] = st->ct[i];
 DSP.RX = st->rx; DSP.RY = st->ry; DSP.RAO = st->ra0; DSP.WAO = st->wa0;
 DSP.AC.T = st->ac; DSP.P.T = st->p;
 DSP.TOP = st->top; DSP.LOP = st->lop & 0xFFF;
 DSP.FlagZ = st->z; DSP.FlagS = st->s; DSP.FlagC = st->c; DSP.FlagV = st->v;
 DSP.State = DSPS::STATE_MASK_EXECUTE;
 DSP.T0_Until = 0x10000000;      // no DMA under way: T0 clear
 DSP.CycleCounter = 0;
 DSP.NextInstr = DSP.ProgRAM[st->pc];
 DSP.PC = st->pc + 1;
 // The address of the instruction about to run: the one fetched last (a repeated instruction
 // fetches none while its count lasts)
 unsigned cur = st->pc;
 st->ntrace = 0;
 for(unsigned n = 0; n < steps && DSP.State > 0; n++)
 {
  const bool looped = DSP.NextInstr == DSP_DecodeInstruction<true>(DSP.NextInstr >> 32) &&
                      DSP.NextInstr != DSP_DecodeInstruction<false>(DSP.NextInstr >> 32);
  const unsigned lop0 = DSP.LOP, pc0 = DSP.PC;
  if(st->ntrace < 64)
   st->trace[st->ntrace] = cur;
  st->ntrace++;
  ((void (*)(void))(DSP_INSTR_BASE_UIPT + (uintptr_t)(DSP_INSTR_RECOVER_TCAST)DSP.NextInstr))();
  if(DSP.CycleCounter < -(DSP_EndCCSubVal / 2))
   DSP.CycleCounter += DSP_EndCCSubVal;
  if(!(looped && lop0))
   cur = pc0;
 }
 memcpy(st->md, DSP.DataRAM, sizeof(DSP.DataRAM));
 for(unsigned i = 0; i < 4; i++)
  st->ct[i] = DSP.CT[i];
 st->rx = DSP.RX; st->ry = DSP.RY; st->ra0 = DSP.RAO; st->wa0 = DSP.WAO;
 st->ac = DSP.AC.T & 0xFFFFFFFFFFFFULL; st->p = DSP.P.T & 0xFFFFFFFFFFFFULL;
 st->top = DSP.TOP; st->lop = DSP.LOP;
 st->z = DSP.FlagZ; st->s = DSP.FlagS; st->c = DSP.FlagC; st->v = DSP.FlagV;
 st->running = DSP.State > 0;
 st->pc = (uint8)cur;   // the address of the instruction it would run next
 for(unsigned i = 0; i < 256; i++)
  st->prog[i] = DSP.ProgRAM[i] >> 32;
}

}
}
