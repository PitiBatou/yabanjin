// Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
// Mednafen 1.32.1's SCSP (ss/scsp.h and ss/scsp.inc, included from a local copy of its source by
// build.sh ref) behind a C interface for scspcheck.c: reset, a register write, the sound RAM and
// one sample.
#include <mednafen/mednafen.h>
#include "ss.h"

namespace MDFN_IEN_SS
{
#include "scsp.h"

static INLINE void SCSP_SoundIntChanged(SS_SCSP* s, unsigned level) {}
static INLINE void SCSP_MainIntChanged(SS_SCSP* s, bool state) {}

#include "scsp.inc"

static SS_SCSP SCSP;

extern "C" {

void mdfn_scsp_reset(void) { SCSP.Reset(true); }
uint16* mdfn_scsp_ram(void) { return SCSP.GetRAMPtr(); }
void mdfn_scsp_write(uint32 a, uint16 v) { SCSP.RW<uint16, true>(0x100000 + (a & 0xFFE), v); }
void mdfn_scsp_sample(int16* lr) { SCSP.RunSample(lr); }

}
}
