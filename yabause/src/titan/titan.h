/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  Copyright 2012 Guillaume Duhamel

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

#ifndef TITAN_H
#define TITAN_H

#include "../core.h"
#include "../vidshared.h"

#define TITAN_BLEND_TOP     0
#define TITAN_BLEND_BOTTOM  1
#define TITAN_BLEND_ADD     2

#define TITAN_SPRITE 5
#define TITAN_RBG0 4
#define TITAN_NBG0 3
#define TITAN_NBG1 2
#define TITAN_NBG2 1
#define TITAN_NBG3 0
#define TITAN_BACK -1

#define TITAN_NORMAL_SHADOW 1
#define TITAN_MSB_SHADOW 2

/* One pixel of a layer buffer; `meta` packs the four byte fields so a pixel
   can be written with two stores */
struct PixelData
{
   u32 pixel;
   union {
      struct {
#if defined(WORDS_BIGENDIAN)
         u8 shadow_enabled;
         u8 shadow_type;
         u8 linescreen;
         u8 priority;
#else
         u8 priority;
         u8 linescreen;
         u8 shadow_type;
         u8 shadow_enabled;   /* bit 0: the screen's shadow; bit 1: a sprite dot of direct colour */
#endif
      };
      u32 meta;
   };
};

static INLINE u32 TitanPackMeta(int priority, int linescreen, int shadow_type, int shadow_enabled)
{
#if defined(WORDS_BIGENDIAN)
   return (u32)((priority << 24) | (linescreen << 16) | (shadow_type << 8) | shadow_enabled);
#else
   return (u32)(priority | (linescreen << 8) | (shadow_type << 16) | (shadow_enabled << 24));
#endif
}

/* Direct access for renderers that write whole lines. Layer lines are cleared
   lazily: call TitanClaimLayerLine before writing line y. If it returns 1 the
   line holds stale data from an earlier frame and every pixel of it must be
   written (zero for transparent); if it returns 0 the line was already started
   this frame and only opaque pixels should be written. */
struct PixelData *TitanGetLayerLine(int layer, int y);
int TitanClaimLayerLine(int layer, int y);
/* Optional, after a fresh claim: no pixel in the line has a priority above
   maxprio (a claim alone assumes 7). Lets the compositor skip layers. */
void TitanSetLineMaxPriority(int layer, int y, int maxprio);
/* A sprite layer line holds a dot that shadows itself: the line is composited dot by dot even
   when the frame takes the fast compositor, which knows no shadow */
void TitanSetSpriteLineShadow(int y);
/* The chip adds a dot's colour offset after its colour calculation: the two dots are mixed as
   they are, then the top dot's screen's offset is added. A layer adding its own offset to its dots
   first, which costs less, shows the same unless a dot is mixed. So for a picture with colour
   calculation on a screen and an offset that isn't zero (lines: the registers of its n display
   lines), this returns 1, the layers are to leave their dots without their offset, and
   compositing adds the offsets; for any other it returns 0 and the dots carry their offset. */
int TitanOffsetAfterCalc(const Vdp2 *lines, int n);
/* The layers' priorities as the lines they are drawn from give them (NBG0-NBG3, RBG0, at line 0),
   and whether any line gives another: compositing sorts by these, not by the live registers, which
   by VBlank-IN already hold the next frame's (a game that changes them every frame) */
void TitanSetLinePriorities(const int *prio, int vary);
/* The registers compositing reads (the drawn picture's: vidsoft.c's vidsoft_render_regs); until
   set, the live ones */
void TitanSetRenderRegs(const void *regs);
/* The frame number TitanErase advances (a layer line is valid while its stamp
   equals it) */
u32 TitanFrame(void);
/* Keep a layer's lines written in frame `from` for this frame (re-stamp them,
   no pixel work), for a layer whose inputs did not change */
void TitanKeepLayerLines(int layer, u32 from);
/* The same for one line (layer-line reuse, vidsoftkeep.c); the frame a line was
   last written or kept in; its priority bound */
void TitanKeepLayerLine(int layer, int y);
u32 TitanLineFrame(int layer, int y);
int TitanLineMaxPriority(int layer, int y);
/* Hash of a layer's lines valid this frame (check modes) */
u32 TitanLayerHash(int layer);

int TitanInit();
void TitanStopThreads(void);
void TitanReleaseMemory(void);
void TitanErase();

void TitanSetResolution(int width, int height);

void TitanSetBlendingMode(int blend_mode);
/* CCCTL of every displayed line ORed together, when colour calculation
   changes inside the display (0 otherwise): the frame then needs full
   compositing even if the register at VBlank-OUT has it off */
void TitanSetLineColorCalc(u16 ccctl);
/* The blend mode (TITAN_BLEND_*) of each layer line, when CCCTL's mode bits change inside the
   display, or NULL: the lines are then composited each with its own mode, and those past n with
   the last one's */
void TitanSetLineBlendModes(const u8 *modes, int n);
/* Extended colour calculation or gradation of each layer line (see TitanExcc*), or NULL when no line has either:
   bits 0-7 the mode (TITAN_EXCC_*), bits 8-13 the layers whose colour calculation is enabled
   and bits 16-21 those of direct colour, one bit a TITAN_* layer; past n, the last line's */
#define TITAN_GRAD 1           /* gradation: bits 24-26 the TITAN_* layer blurred */
#define TITAN_EXCC_CRAM0 2
#define TITAN_EXCC_CRAM12 3
#define TITAN_EXCC_LINE_CRAM0 4
#define TITAN_EXCC_LINE_CRAM12 5
void TitanSetLineExcc(const u32 *excc, int n);

void TitanPutBackHLine(s32 y, u32 color);

void TitanPutLineHLine(int linescreen, s32 y, u32 color);
/* Line colour per pixel instead of per line: a pixel whose linescreen is
   TITAN_LINESCREEN_DOT + n takes its line colour from
   TitanGetDotLineColors(n)[y * width + x] (same layout as the layer). */
#define TITAN_LINESCREEN_DOT 4
u32 *TitanGetDotLineColors(int n);

void TitanPutPixel(int priority, s32 x, s32 y, u32 color, int linescreen, vdp2draw_struct* info);

void TitanRender(pixel_t * dispbuffer);
/* TitanRender on the priority threads alone, returning at once; TitanRenderWait waits for it (at
   once if nothing was started). Without priority threads it is TitanRender */
void TitanRenderStart(pixel_t * dispbuffer);
void TitanRenderBandsBegin(void);
void TitanRenderBand(pixel_t * dispbuffer, int start_line, int end_line);
void TitanRenderWait(void);

#endif
