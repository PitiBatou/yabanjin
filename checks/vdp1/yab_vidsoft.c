/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The VDP1 check: Yabanjin's vidsoftvdp1.c with what the runner needs from its statics */
#include "vidsoftvdp1.c"

void yabfuzz_vdp1_mode(const Vdp1 *regs)
{
   VidsoftVdp1SetMode(regs);
}
void yabfuzz_vdp1_info(int *w, int *h, int *pixelsize)
{
   *w = vdp1width; *h = vdp1height; *pixelsize = vdp1pixelsize;
}
