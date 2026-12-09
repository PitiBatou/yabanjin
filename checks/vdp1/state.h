/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The VDP1 check: a VDP1 state (what a command list is drawn from) and a runner's result.
   v1s: the registers, VRAM (as on the bus, big-endian words) and the draw framebuffer before
   the list (as on the bus: 256 KB). v1o: that framebuffer after the list. */
#ifndef VDP1FUZZ_STATE_H
#define VDP1FUZZ_STATE_H
#include <stdint.h>

#define V1S_MAGIC 0x32533156u   /* "V1S2" */
#define V1O_MAGIC 0x314F3156u   /* "V1O1" */

struct v1s
{
   uint32_t magic;
   uint16_t tvmr, fbcr, ptmr, ewdr, ewlr, ewrr;
   /* what the list starts with (a list need not set them): local coordinates, the system
      clip's corner and the user clip's two */
   int16_t localx, localy;
   uint16_t sysclipx, sysclipy, uclipx0, uclipy0, uclipx1, uclipy1;
   uint8_t vram[0x80000];
   uint8_t fb[0x40000];
};

struct v1o
{
   uint32_t magic;
   uint16_t edsr, lopr, copr, pad;
   uint8_t fb[0x40000];
};
#endif
