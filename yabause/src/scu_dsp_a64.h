/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  This file is part of Yabause.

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
    Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
*/

/* The SCU DSP recompiler for AArch64 hosts: each program in program RAM becomes one body of ARM64
   code with an entry point per instruction. The interpreter in scu.c stays the reference; the two
   hand over at any instruction boundary, as the state stays in scudspregs_struct. */

#ifndef SCU_DSP_A64_H
#define SCU_DSP_A64_H

#include "scu.h"

#if defined(__aarch64__) && !defined(NO_SCU_DSP_A64)
#define SCU_DSP_A64 1
#endif

typedef struct
{
   const int *dma0_status;        /* scu_dma_queue[0].status */
   int dma_active;                /* its value while that DMA runs */
   void (*dma[8])(scudspregs_struct *, u32);   /* dsp_dma01 ... dsp_dma08 */
   void (*send_end)(void);        /* ScuSendDSPEnd */
   /* Runs the interpreter alone for that many steps (the lockstep check) */
   void (*interpret)(scudspregs_struct *, u32);
} ScuDspJitHooks;

/* Bumped on every write to program RAM: the next run looks the program up again */
extern u32 scu_dsp_prog_gen;
/* Slices the lockstep check (YAB_DSPJIT_CHECK=1) found different */
extern u32 scu_dsp_check_failures;
/* The state before the first slice it found different */
extern scudspregs_struct scu_dsp_check_before;

void ScuDspJitInit(const ScuDspJitHooks *hooks);
void ScuDspJitDeInit(void);
/* 1 when compiled code runs (YAB_SCU_DSP_JIT=0 in the environment turns it off) */
int ScuDspJitEnabled(void);

/* Turns the compiled code off (0) or back on: the interpreter alone runs while it is off.
   The SCU DSP fuzzer's replay steps through a program this way. */
void ScuDspJitSetEnabled(int on);
/* The lockstep check on or off (the compiled programs are dropped) */
/* Runs the program from dsp->PC for at most `timing` steps, called with no jump pending, no SCU
   DMA running and no breakpoints. Returns the steps left: 0 when the slice is over (budget spent,
   END, the idle loop); otherwise the interpreter runs the next instruction. */
u32 ScuDspJitRun(scudspregs_struct *dsp, u32 timing);

#endif
