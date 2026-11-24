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

/* The SCSP's effect DSP recompiled for AArch64 hosts: the decoded program (scspdsp.c's
   dsp_steps) becomes one run of ARM64 code a sample, the same steps as dsp_fast_exec with the
   registers in host registers and each step's memory hand-over known from the step before. */

#ifndef SCSP_DSP_A64_H
#define SCSP_DSP_A64_H

#include "scspdsp.h"

#if defined(__aarch64__) && !defined(NO_SCSP_DSP_A64)
#define SCSP_DSP_A64 1
#endif

/* Runs one sample of the compiled program on dsp, with sound RAM as 16-bit words */
typedef void (*ScspDspJitFn)(struct ScspDsp *dsp, u16 *ram16);

/* 0 runs dsp_fast_exec instead (YAB_SCSP_DSP_JIT=0 in the environment, which also leaves
   the code buffer unmapped; the fuzzer switches it per run) */
extern int scsp_dsp_jit_on;

/* The program compiled (the last one again when the steps are the same), or NULL */
ScspDspJitFn ScspDspJitCompile(const struct DspStep *steps, int n);

#endif
