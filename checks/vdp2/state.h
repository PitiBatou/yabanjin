/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The VDP2 check: one state, everything the VDP2 draws a field from, in the order the bus has it.
   A file is a struct v2s; with V2S_LINES, 270 copies of the registers (one per line, as
   Yabanjin's HBlank-OUT copies) and 270 pairs of longs (the head of the vertical cell scroll
   table at each line) follow. The references draw from the frame's registers alone. */
#ifndef VDP2FUZZ_STATE_H
#define VDP2FUZZ_STATE_H
#include <stdint.h>

#define V2S_MAGIC 0x31533256u /* "V2S1" */
#define V2S_PAL   1u
#define V2S_ODD   2u          /* interlaced: the field of the picture's rows 1, 3, 5... */
#define V2S_LINES 4u
#define V2S_NREG  0x90        /* registers 0x000-0x11E as words, index = address / 2 */
#define V2S_NLINES 270

struct v2s
{
   uint32_t magic, flags;
   uint16_t tvmr, fbcr;       /* VDP1's TVMR and FBCR: how its framebuffer is read */
   uint16_t pad[2];
   uint16_t regs[V2S_NREG];
   uint8_t vram[0x80000];
   uint8_t cram[0x1000];
   uint8_t fb[0x40000];       /* VDP1's displayed framebuffer */
};

struct v2s_lines
{
   uint16_t regs[V2S_NLINES][V2S_NREG];
   uint32_t cells[V2S_NLINES][2];
};

/* A runner's picture: width, height, then width * height pixels as 0x00RRGGBB, 8 bits a
   channel (a runner with fewer bits leaves the low ones 0 and says so in `bits`). Only the
   lines of the state's field are drawn in a double-density interlaced frame; the others are 0. */
#define V2O_MAGIC 0x314F3256u /* "V2O1" */
struct v2o
{
   uint32_t magic, width, height, bits;
};
#endif
