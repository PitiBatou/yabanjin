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

#include "titan.h"
#include "../yabprof.h"
#include "../vidshared.h"
#include "../vidsoft.h"
#include "../threads.h"
#include "../memory.h"

#include <stdlib.h>
#include <string.h>

/* see TitanRenderInputsSame */
static u16 tt_render_regs[8];
static int tt_render_regs_valid;

/* see TitanSetRenderRegs */
static const Vdp2 *tt_regs;
#define TT_REGS (tt_regs ? tt_regs : Vdp2Regs)

void TitanSetRenderRegs(const void *regs)
{
   tt_regs = (const Vdp2 *)regs;
}

/* see TitanSetLinePriorities; line_prio_valid is 0 until the first frame's layers are set up */
static int line_prio[5], line_prio_vary, line_prio_valid;

/* private */
typedef u32 (*TitanBlendFunc)(u32 top, u32 bottom);
typedef int FASTCALL (*TitanTransFunc)(u32 pixel);
void TitanRenderLines(pixel_t * dispbuffer, int start_line, int end_line);
extern int vdp2_interlace;

/* rows of the VDP2 layers' buffers: both interlaced fields + one for lines
   past a field (TitanRow) */
#define TITAN_ROWS 513

int vidsoft_num_priority_threads = 0;

static struct TitanContext {
   int inited;
   struct PixelData * vdp2framebuffer[6];
   u32 * linescreen[4];
   u32 * dot_linecolor[2];   /* see TitanGetDotLineColors, allocated on first use */
   int vdp2width;
   int vdp2height;
   TitanBlendFunc blend;
   TitanTransFunc trans;
   struct PixelData * backscreen;
   int layer_priority[6];
   int layer_dirtied[6];
   /* layers drawn this frame, highest index first (TitanDigPixel order) */
   int active_layers[6];
   int num_active_layers;
   /* Layer lines are cleared lazily: a line is valid only if it was written
    * in the current frame (line_frame == frame); otherwise it reads as empty.
    * This avoids a full memset of every drawn layer each frame. */
   u32 frame;
   u32 line_frame[6][TITAN_ROWS];
   /* Double-density interlace: the VDP2 layers' lines of the odd field are kept
      in rows 256-511, apart from the even field's, so that a line kept by the
      layer-line reuse (vidsoftkeep.c) survives the other field. Row of line y
      = y + row_base[layer] (TitanRow); set by TitanErase. */
   int row_base[6];
   /* upper bound of the pixel priorities in each layer line (valid when
    * line_frame matches); 7 unless the writer said otherwise */
   u8 line_maxprio[6][TITAN_ROWS];
   int blend_mode;       /* TITAN_BLEND_*, selects blend/trans below */
   u16 line_ccctl;       /* see TitanSetLineColorCalc */
   /* see TitanSetSpriteLineShadow (valid while the sprite line's line_frame is the frame's) */
   u8 sprite_line_shadow[256];
} tt_context = {
   0,
   { NULL, NULL, NULL, NULL, NULL, NULL },
   { NULL, NULL, NULL, NULL },
   { NULL, NULL },
   320,
   224,
   NULL,NULL,NULL,
   { 0, 0, 0, 0, 0, 0 },
   { 0, 0, 0, 0, 0, 0 },
   { 0, 0, 0, 0, 0, 0 },
   0,
   1,
   { { 0 } },
   { 0, 0, 0, 0, 0, 0 },
   { { 0 } },
   TITAN_BLEND_TOP
};

/* line colour of a top pixel with linescreen != 0; pos is its layer offset */
static INLINE u32 TitanLineColor(const struct PixelData *pd, int pos, int y)
{
   if (pd->linescreen < TITAN_LINESCREEN_DOT)
      return tt_context.linescreen[pd->linescreen][y];
   return tt_context.dot_linecolor[pd->linescreen - TITAN_LINESCREEN_DOT][pos];
}

/* stands in for layer lines not written this frame */
static struct PixelData titan_empty_line[704];

/* The colour offsets compositing adds (TitanOffsetAfterCalc), or NULL when the layers' dots
   carry theirs: for each display line, what each screen's offset adds [0] and takes away [1], a
   byte a channel as in a dot, the screens by their TITAN_ number and the back screen last. */
static const u32 (*tt_line_ofs)[7][2];

/* see TitanSetLineBlendModes; tt_line_mode_on is 0 when every line takes tt_context.blend_mode */
static u8 tt_line_mode[270];
static int tt_line_mode_on;
/* see TitanSetLineExcc; tt_line_excc_on is 0 when no line has it */
static u32 tt_line_excc[270];
static int tt_line_excc_on;

/* The buffer row of a layer's line y. Lines from 256 on are never composited
   (a field has at most 256); an interlaced rotation layer draws up to the
   frame's height (448/480) anyway: those go to a row of their own (512), as
   they did beyond the field's rows before, never into another layer's. */
static INLINE int TitanRow(int layer, int y)
{
   if (layer == TITAN_SPRITE)
      return y;
   return y < 256 ? y + tt_context.row_base[layer] : TITAN_ROWS - 1;
}

static INLINE struct PixelData *TitanReadLine(int layer, int layer_y)
{
   layer_y = TitanRow(layer, layer_y);
   if (tt_context.line_frame[layer][layer_y] != tt_context.frame)
      return titan_empty_line;
   return &tt_context.vdp2framebuffer[layer][layer_y * tt_context.vdp2width];
}

struct
{
   volatile int need_draw[5];
   volatile int draw_finished[5];
   struct
   {
      volatile int start;
      volatile int end;
   }lines[5];

   pixel_t * dispbuffer;
   int use_simplified;
}priority_thread_context;

#if defined WORDS_BIGENDIAN
#ifdef USE_RGB_555
static INLINE u32 TitanFixAlpha(u32 pixel) { return (((pixel >> 27) & 0x1F) | ((pixel >> 14) & 0x7C0) | (pixel >> 1) & 0xF8); }
#elif USE_RGB_565
static INLINE u32 TitanFixAlpha(u32 pixel) { return (((pixel >> 27) & 0x1F) | ((pixel >> 13) & 0x7E0) | (pixel & 0xF8)); }
#else
static INLINE u32 TitanFixAlpha(u32 pixel) { return ((((pixel & 0x3F) << 2) + 0x03) | (pixel & 0xFFFFFF00)); }
#endif

static INLINE u8 TitanGetAlpha(u32 pixel) { return pixel & 0x3F; }
static INLINE u8 TitanGetRed(u32 pixel) { return (pixel >> 8) & 0xFF; }
static INLINE u8 TitanGetGreen(u32 pixel) { return (pixel >> 16) & 0xFF; }
static INLINE u8 TitanGetBlue(u32 pixel) { return (pixel >> 24) & 0xFF; }
static INLINE u32 TitanCreatePixel(u8 alpha, u8 red, u8 green, u8 blue) { return alpha | (red << 8) | (green << 16) | (blue << 24); }
#else
#ifdef USE_RGB_555
static INLINE u32 TitanFixAlpha(u32 pixel) { return (((pixel << 7) & 0x7C00) | ((pixel >> 6) & 0x3C0) | ((pixel >> 19) & 0x1F)); }
#elif USE_RGB_565
static INLINE u32 TitanFixAlpha(u32 pixel) { return (((pixel << 8) & 0xF800) | ((pixel >> 5) & 0x7C0) | ((pixel >> 19) & 0x1F)); }
#else
static INLINE u32 TitanFixAlpha(u32 pixel) { return ((((pixel & 0x3F000000) << 2) + 0x03000000) | (pixel & 0x00FFFFFF)); }
#endif

static INLINE u8 TitanGetAlpha(u32 pixel) { return (pixel >> 24) & 0x3F; }
static INLINE u8 TitanGetRed(u32 pixel) { return (pixel >> 16) & 0xFF; }
static INLINE u8 TitanGetGreen(u32 pixel) { return (pixel >> 8) & 0xFF; }
static INLINE u8 TitanGetBlue(u32 pixel) { return pixel & 0xFF; }
static INLINE u32 TitanCreatePixel(u8 alpha, u8 red, u8 green, u8 blue) { return (alpha << 24) | (red << 16) | (green << 8) | blue; }
#endif

void set_layer_y(const int start_line, int * layer_y)
{
   if (vdp2_interlace)
      *layer_y = start_line / 2;
   else
      *layer_y = start_line;
}

void TitanRenderLinesSimplified(pixel_t * dispbuffer, int start_line, int end_line)
{
   int x, y, i, layer, j, layer_y;
   int line_increment, interlace_line;
   int sorted_layers[8] = { 0 };
   int num_layers = 0;

   if (!tt_context.inited || (!tt_context.trans))
   {
      return;
   }

   Vdp2GetInterlaceInfo(&interlace_line, &line_increment);

   //pre-sort the layers so it doesn't have to be done per-pixel
   for (i = 7; i >= 0; i--)
   {
      for (layer = TITAN_RBG0; layer >= 0; layer--)
      {
         if (tt_context.layer_priority[layer] > 0 && tt_context.layer_priority[layer] == i)
            sorted_layers[num_layers++] = layer;
      }
   }

   //last layer is always the back screen
   sorted_layers[num_layers++] = TITAN_BACK;

   set_layer_y(start_line, &layer_y);

   struct PixelData *back_buf = tt_context.backscreen;

   for (y = start_line + interlace_line; y < end_line; y += line_increment)
   {
      pixel_t *disp_row = dispbuffer + (y * tt_context.vdp2width);
      int layer_pos = layer_y * tt_context.vdp2width;
      struct PixelData *rows[6];

      /* a line whose sprite dots shadow themselves: dot by dot */
      if (layer_y < 256 && tt_context.sprite_line_shadow[layer_y] &&
          tt_context.line_frame[TITAN_SPRITE][layer_y] == tt_context.frame)
      {
         TitanRenderLines(dispbuffer, y - interlace_line, y + 1);
         layer_y++;
         continue;
      }

      /* The layers in priority order (srow), and for each sprite priority how
       * many of them come before the sprite (kfor): a layer at or below the
       * sprite's priority is never reached, even where the sprite pixel is
       * transparent (that pixel then goes straight to the back screen), so a
       * pixel takes the first opaque one of its first kfor[] layers, else the
       * sprite pixel if opaque, else the back screen; the same as walking
       * sorted_layers. The next layer's pixel is loaded before the current
       * one is tested (the in-order Cortex-A7 stalled on each test right
       * after its load); srow[nbg] is an empty row so that stays in bounds. */
      struct PixelData *srow[8];
      int kfor[8];
      const int nbg = num_layers - 1;
      struct PixelData *sprite_row;

      for (layer = 0; layer < 6; layer++)
         rows[layer] = TitanReadLine(layer, layer_y);
      for (j = 0; j < nbg; j++)
         srow[j] = rows[sorted_layers[j]];
      srow[nbg] = titan_empty_line;
      for (i = 0; i < 8; i++)
      {
         for (j = 0; j < nbg && i < tt_context.layer_priority[sorted_layers[j]]; j++)
            ;
         kfor[i] = j;
      }
      sprite_row = rows[TITAN_SPRITE];

      for (x = 0; x < tt_context.vdp2width; x++, layer_pos++)
      {
         u32 out_pixel = 0;
         const struct PixelData sprite = sprite_row[x];
         const int k = sprite.priority > 7 ? 0 : kfor[sprite.priority];
         u32 next = srow[0][x].pixel;

         for (j = 0; j < k; j++)
         {
            const u32 bg_px = next;
            next = srow[j + 1][x].pixel;
            if (bg_px)
            {
               out_pixel = TitanFixAlpha(bg_px);
               goto done;
            }
         }
         if (sprite.pixel)
            out_pixel = TitanFixAlpha(sprite.pixel);
         else
         {
            u32 back_px = back_buf[layer_pos].pixel ? back_buf[layer_pos].pixel : back_buf[y].pixel;
            if (back_px) out_pixel = TitanFixAlpha(back_px);
         }
done:
         disp_row[x] = out_pixel;
      }
      layer_y++;
   }
}

void TitanRenderSimplifiedCheck(pixel_t * buf, int start, int end, int can_use_simplified_rendering)
{
   if (can_use_simplified_rendering)
      TitanRenderLinesSimplified(buf, start, end);
   else
      TitanRenderLines(buf, start, end);
}

#define DECLARE_PRIORITY_THREAD(FUNC_NAME, THREAD_NUMBER) \
void FUNC_NAME(void* data) \
{ \
   while (!YabThreadQuitting()) \
   { \
      if (YabFlagGet(priority_thread_context.need_draw[THREAD_NUMBER])) \
      { \
         priority_thread_context.need_draw[THREAD_NUMBER] = 0; \
         YAB_PROF_TBEGIN(PROF_T_PRIO); \
         TitanRenderSimplifiedCheck(priority_thread_context.dispbuffer, priority_thread_context.lines[THREAD_NUMBER].start, priority_thread_context.lines[THREAD_NUMBER].end, priority_thread_context.use_simplified); \
         YAB_PROF_TEND(PROF_T_PRIO); \
         YabFlagSet(priority_thread_context.draw_finished[THREAD_NUMBER], 1); \
         YabFlagNotify(); \
      } \
      YabThreadSleep(); \
   } \
}

DECLARE_PRIORITY_THREAD(VidsoftPriorityThread0, 0);
DECLARE_PRIORITY_THREAD(VidsoftPriorityThread1, 1);
DECLARE_PRIORITY_THREAD(VidsoftPriorityThread2, 2);
DECLARE_PRIORITY_THREAD(VidsoftPriorityThread3, 3);
DECLARE_PRIORITY_THREAD(VidsoftPriorityThread4, 4);

/* Colour calculation by ratio, as the chip does it: the top dot's share is k 32nds (k = 31 less
   the 5-bit ratio register, 0 to 31), the second dot's the rest, each channel cut to 8 bits.
   Red and blue are worked in one word. The alpha byte carries 2k + 1 (0x3F: no calculation).
   Out of line: inlined into every copy of the compositing loop it made the dots that aren't
   blended slower (the loops' placement). */
static __attribute__((noinline)) u32 TitanMixRatio(u32 top, u32 bottom, u32 k)
{
   const u32 j = 32 - k;
#if defined WORDS_BIGENDIAN
   const u32 t = top >> 8, b = bottom >> 8;
#else
   const u32 t = top, b = bottom;
#endif
   const u32 rb = (((t & 0xFF00FF) * k + (b & 0xFF00FF) * j) >> 5) & 0xFF00FF;
   const u32 g = (((t & 0x00FF00) * k + (b & 0x00FF00) * j) >> 5) & 0x00FF00;
#if defined WORDS_BIGENDIAN
   return (rb | g) << 8;
#else
   return rb | g;
#endif
}

static INLINE u32 TitanBlendPixelsTop(u32 top, u32 bottom)
{
   const u32 alpha = TitanGetAlpha(top);
   /* a dot that takes no part in colour calculation stays as it is (the line colour screen is
      mixed in without asking) */
   if (alpha == 0x3F)
      return top;
   return TitanMixRatio(top, bottom, alpha >> 1) | TitanCreatePixel(0x3F, 0, 0, 0);
}

static INLINE u32 TitanBlendPixelsBottom(u32 top, u32 bottom)
{
   if ((top & 0x80000000) == 0) return top;

   return TitanMixRatio(top, bottom, TitanGetAlpha(bottom) >> 1) | TitanCreatePixel(TitanGetAlpha(top), 0, 0, 0);
}

/* A shadowed dot: each channel halved, as the chip does it */
static INLINE u32 TitanBlendShadow(u32 bottom)
{
   return TitanCreatePixel(0x3F, TitanGetRed(bottom) >> 1, TitanGetGreen(bottom) >> 1, TitanGetBlue(bottom) >> 1);
}

static INLINE u32 TitanBlendPixelsAdd(u32 top, u32 bottom)
{
#if defined(__arm__)
   u32 res;
   asm("uqadd8 %0, %1, %2" : "=r"(res) : "r"(top), "r"(bottom));
   return (res & 0x00FFFFFF) | 0x3F000000;
#else
   u32 r, g, b;

   r = TitanGetRed(top) + TitanGetRed(bottom);
   if (r > 0xFF) r = 0xFF;

   g = TitanGetGreen(top) + TitanGetGreen(bottom);
   if (g > 0xFF) g = 0xFF;

   b = TitanGetBlue(top) + TitanGetBlue(bottom);
   if (b > 0xFF) b = 0xFF;

   return TitanCreatePixel(0x3F, r, g, b);
#endif
}

static INLINE int FASTCALL TitanTransAlpha(u32 pixel)
{
   return TitanGetAlpha(pixel) < 0x3F;
}

static INLINE int FASTCALL TitanTransBit(u32 pixel)
{
   return pixel & 0x80000000;
}

/* tt_context.blend / tt_context.trans for a blend mode known at compile time
 * (same pairs as TitanSetBlendingMode) */
static INLINE u32 TitanBlendM(const int mode, u32 top, u32 bottom)
{
   if (mode == TITAN_BLEND_BOTTOM)
      return TitanBlendPixelsBottom(top, bottom);
   if (mode == TITAN_BLEND_ADD)
      return TitanBlendPixelsAdd(top, bottom);
   return TitanBlendPixelsTop(top, bottom);
}

static INLINE int TitanTransM(const int mode, u32 pixel)
{
   if (mode == TITAN_BLEND_BOTTOM || mode == TITAN_BLEND_ADD)
      return TitanTransBit(pixel);
   return TitanTransAlpha(pixel);
}

/* Each byte of a with b's added, held at 255 */
static INLINE u32 TitanSatAdd8(u32 a, u32 b)
{
   const u32 low = (a & 0x7F7F7F7F) + (b & 0x7F7F7F7F);
   const u32 x = a ^ b;
   const u32 carry = ((a & b) | (x & low)) & 0x80808080;
   return (low ^ (x & 0x80808080)) | ((carry >> 7) * 0xFF);
}

/* A dot with its screen's colour offset, each channel held to 0-255: ofs[0] is what the offset
   adds and ofs[1] what it takes away, a byte a channel (the alpha byte's is 0 in both). Most
   offsets are all one way (a fade), and a screen without one has 0 in both. */
static INLINE u32 TitanOffset(u32 pixel, const u32 *ofs)
{
   if (ofs[0])
      pixel = TitanSatAdd8(pixel, ofs[0]);
   if (ofs[1])
      pixel = ~TitanSatAdd8(~pixel, ofs[1]);
   return pixel;
}

/* Extended colour calculation (Mednafen's rules): the second screen's colour is mixed half and half
   with the third's before the top dot is mixed with it. Only when the second screen's colour
   calculation is enabled, and with colour RAM mode 1 or 2 only when the third dot is of direct
   colour. With the line colour inserted under the top dot, the line colour takes the second place:
   with colour RAM mode 0 it is mixed with the dot under (halved when that one's colour calculation
   is on); with mode 1 or 2 only when that dot is of direct colour, itself mixed first with the one
   under it when its colour calculation is on and that one is of direct colour too. */
static INLINE u32 TitanAvgRgb(u32 a, u32 b)
{
#if defined WORDS_BIGENDIAN
   a >>= 8; b >>= 8;
#else
   a &= 0xFFFFFF; b &= 0xFFFFFF;
#endif
   a = ((a + b) - ((a ^ b) & 0x010101)) >> 1;
#if defined WORDS_BIGENDIAN
   return a << 8;
#else
   return a;
#endif
}

static INLINE u32 TitanWithRgb(u32 pixel, u32 rgb)
{
#if defined WORDS_BIGENDIAN
   return (pixel & 0xFF) | rgb;
#else
   return (pixel & 0xFF000000) | rgb;
#endif
}

static INLINE u32 TitanHalfRgb(u32 pixel)
{
#if defined WORDS_BIGENDIAN
   return (pixel >> 1) & 0x7F7F7F00;
#else
   return (pixel >> 1) & 0x7F7F7F;
#endif
}

/* Gradation (Mednafen's rules): where the top dot or the one under it is of the blurred screen, the
   second screen's colour is that screen's line at x mixed with its two dots before (the line's first
   dot standing in for those before it): the two before half and half, then with the dot at x. */
static INLINE u32 TitanGradRgb(const struct PixelData *src, int x)
{
   const u32 a = src[x > 1 ? x - 2 : 0].pixel, b = src[x > 0 ? x - 1 : 0].pixel;
   return TitanAvgRgb(TitanWithRgb(0, TitanAvgRgb(a, b)), src[x].pixel);
}

/* row: a row of rows[], or num_rows for the back screen (no colour calculation, direct colour) */
static INLINE int TitanExccCce(u32 excc, const u8 *row_layer, int row, int num_rows)
{
   return row < num_rows && ((excc >> 8) >> row_layer[row]) & 1;
}

static INLINE int TitanExccRgb(u32 excc, const u8 *row_layer, int row, int num_rows, const struct PixelData *pd)
{
   if (row >= num_rows)
      return 1;
   if (row_layer[row] == TITAN_SPRITE)
      return (pd->shadow_enabled >> 1) & 1;
   return ((excc >> 16) >> row_layer[row]) & 1;
}

/* The highest dot at x but a, b and c, a normal shadow skipped (it shows nothing), and its row
   (num_rows for the back screen's) */
static struct PixelData *TitanDigBelow(struct PixelData **rows, int num_rows, int x, const struct PixelData *a,
   const struct PixelData *b, const struct PixelData *c, struct PixelData *back, int *row)
{
   struct PixelData *p = back;
   int prio = 0, i;
   *row = num_rows;
   for (i = 0; i < num_rows; i++)
   {
      struct PixelData *pd = &rows[i][x];
      if (pd != a && pd != b && pd != c && pd->priority > prio && pd->shadow_type != TITAN_NORMAL_SHADOW)
      {
         p = pd;
         prio = pd->priority;
         *row = i;
      }
   }
   return p;
}

/* The second screen's dot as extended colour calculation shows it, p1 on top and p2 (row i2)
   under it, neither inserting line colour */
static u32 TitanExccSecond(u32 excc, const u8 *row_layer, struct PixelData **rows, int num_rows, int x,
   const struct PixelData *p1, struct PixelData *p2, int i2, struct PixelData *back)
{
   const int special = excc & 0xFF;
   int i3;
   struct PixelData *p3;
   if (!TitanExccCce(excc, row_layer, i2, num_rows))
      return p2->pixel;
   p3 = TitanDigBelow(rows, num_rows, x, p1, p2, NULL, back, &i3);
   if (special == TITAN_EXCC_CRAM0 || special == TITAN_EXCC_LINE_CRAM0 || TitanExccRgb(excc, row_layer, i3, num_rows, p3))
      return TitanWithRgb(p2->pixel, TitanAvgRgb(p2->pixel, p3->pixel));
   return p2->pixel;
}

/* The line colour (line) as the second screen under p1, the dot under it being p2 (row i2) */
static u32 TitanExccLine(u32 excc, const u8 *row_layer, struct PixelData **rows, int num_rows, int x,
   const struct PixelData *p1, struct PixelData *p2, int i2, struct PixelData *back, u32 line)
{
   const int special = excc & 0xFF;
   u32 third;
   if (special == TITAN_EXCC_LINE_CRAM0)
   {
      third = p2->pixel;
      if (TitanExccCce(excc, row_layer, i2, num_rows))
         third = TitanHalfRgb(third);
      return TitanWithRgb(line, TitanAvgRgb(line, third));
   }
   if (special == TITAN_EXCC_LINE_CRAM12 && TitanExccRgb(excc, row_layer, i2, num_rows, p2))
   {
      third = p2->pixel;
      if (TitanExccCce(excc, row_layer, i2, num_rows))
      {
         int i3;
         struct PixelData *p3 = TitanDigBelow(rows, num_rows, x, p1, p2, NULL, back, &i3);
         if (TitanExccRgb(excc, row_layer, i3, num_rows, p3))
            third = TitanWithRgb(third, TitanAvgRgb(third, p3->pixel));
      }
      return TitanWithRgb(line, TitanAvgRgb(line, third));
   }
   return line;
}

/* The dot under the two on top (a, b) at x: the back screen's where the rows hold no other */
static struct PixelData *TitanDigThird(struct PixelData **rows, int num_rows, int x, const struct PixelData *a,
   const struct PixelData *b, struct PixelData *back)
{
   struct PixelData *p3 = back;
   int prio3 = 0;
   int i;

   for (i = 0; i < num_rows; i++)
   {
      struct PixelData *pd = &rows[i][x];
      if (pd != a && pd != b && pd->priority > prio3)
      {
         p3 = pd;
         prio3 = pd->priority;
      }
   }
   return p3;
}

/* late: the colour offset is added here, after colour calculation: ofs holds each row's and, after
   the last row's, the back screen's. A constant of each of the two copies below. */
static INLINE __attribute__((always_inline)) u32 TitanDigPixelL(const int mode, const int late, int sprite_window,
   struct PixelData **rows, int num_rows, int x, int pos, int y, const u32 (*ofs)[2], u32 excc, const u8 *row_layer,
   const struct PixelData *grad)
{
   struct PixelData *p1 = NULL;
   struct PixelData *p2 = NULL;
   int prio1 = 0;
   int prio2 = 0;
   /* the rows of p1 and p2 (the back screen's place in ofs until a row gives one) */
   int i1 = num_rows, i2 = num_rows;
   int i;

   /* Layers/lines not drawn this frame read as empty (priority 0) and can
    * never be picked, so only the ones written this frame are visited */
   for (i = 0; i < num_rows; i++)
   {
      struct PixelData *pd = &rows[i][x];
      int p = pd->priority;
      if (p > prio1)
      {
         p2 = p1;
         prio2 = prio1;
         i2 = i1;
         p1 = pd;
         prio1 = p;
         i1 = i;
      }
      else if (p > prio2)
      {
         p2 = pd;
         prio2 = p;
         i2 = i;
      }
   }

   struct PixelData *back = &tt_context.backscreen[pos];
   int p2_shadow;
   if (!p1) p1 = back;
   if (!p2) p2 = back;
   /* is the dot under a shadow one of a screen with its shadow enabled? (the back screen's is
      SDCTL's BKSDEN; the others carry theirs) */
   p2_shadow = p2 == back ? (TT_REGS->SDCTL >> 5) & 1 : p2->shadow_enabled & 1;

   u32 pixel = p1->pixel;

   /* (gradation leaves out the line colour) */
   if (p1->linescreen && (excc & 0xFF) != TITAN_GRAD)
   {
      u32 line = TitanLineColor(p1, pos, y);
      if ((excc & 0xFF) >= TITAN_EXCC_LINE_CRAM0 && p1->shadow_type == 0)
      {
         int i2x;
         struct PixelData *p2x = TitanDigBelow(rows, num_rows, x, p1, NULL, NULL, back, &i2x);
         line = TitanExccLine(excc, row_layer, rows, num_rows, x, p1, p2x, i2x, back, line);
      }
      /* the line colour is mixed only into a dot that takes part in colour calculation (the
         add mode's mix doesn't ask) */
      if (TitanTransM(mode, pixel))
         pixel = TitanBlendM(mode, pixel, line);
   }

   if (p1->shadow_type == TITAN_MSB_SHADOW)
   {
      if (TitanTransM(mode, pixel))
      {
         pixel = TitanBlendM(mode, pixel, p2->pixel);
      }
      if (late)
         pixel = TitanOffset(pixel, ofs[i1]);

      /* the sprite dot shadows itself, whatever its colour (the sprite layer gives a dot
         this type only with the sprite window off) */
      pixel = TitanBlendShadow(pixel);
   }
   else if (p1->shadow_type == TITAN_NORMAL_SHADOW)
   {
      /* The dot under a shadow shows as it would without it, its line colour and its
         colour calculation with the dot under itself included, then darkened. */
      pixel = p2->pixel;
      if (p2 != back)
      {
         if (p2->linescreen && TitanTransM(mode, pixel))
            pixel = TitanBlendM(mode, pixel, TitanLineColor(p2, pos, y));
         if (TitanTransM(mode, pixel))
            pixel = TitanBlendM(mode, pixel, TitanDigThird(rows, num_rows, x, p1, p2, back)->pixel);
      }
      /* the offset is the shown dot's screen's, and comes before the darkening */
      if (late)
         pixel = TitanOffset(pixel, ofs[i2]);
      if (p2_shadow)
         pixel = TitanBlendShadow(pixel);
   }
   else
   {
      if (TitanTransM(mode, pixel))
      {
         /* a shadow dot under the top dot shows nothing and takes no part: the colour
            calculation is with the dot under it */
         if (p2->shadow_type == TITAN_NORMAL_SHADOW)
            p2 = TitanDigBelow(rows, num_rows, x, p1, p2, NULL, back, &i2);
         if ((excc & 0xFF) == TITAN_GRAD)
         {
            const int src = (excc >> 24) & 7;
            const int g = (i1 < num_rows && row_layer[i1] == src) || (i2 < num_rows && row_layer[i2] == src);
            pixel = TitanBlendM(mode, pixel, g && grad ? TitanWithRgb(p2->pixel, TitanGradRgb(grad, x)) : p2->pixel);
         }
         else if ((excc & 0xFF) && !p1->linescreen)
            pixel = TitanBlendM(mode, pixel, TitanExccSecond(excc, row_layer, rows, num_rows, x, p1, p2, i2, back));
         else
            pixel = TitanBlendM(mode, pixel, p2->pixel);
      }
      if (late)
         pixel = TitanOffset(pixel, ofs[i1]);
   }

   return pixel;
}

static INLINE u32 TitanDigPixel(const int mode, int sprite_window, struct PixelData **rows, int num_rows, int x, int pos, int y,
   u32 excc, const u8 *row_layer, const struct PixelData *grad)
{
   return TitanDigPixelL(mode, 0, sprite_window, rows, num_rows, x, pos, y, NULL, excc, row_layer, grad);
}

static INLINE u32 TitanDigPixelOffset(const int mode, int sprite_window, struct PixelData **rows, int num_rows, int x, int pos, int y,
   const u32 (*ofs)[2], u32 excc, const u8 *row_layer, const struct PixelData *grad)
{
   return TitanDigPixelL(mode, 1, sprite_window, rows, num_rows, x, pos, y, ofs, excc, row_layer, grad);
}

/* rows of a layer buffer: the VDP2 layers keep both interlaced fields (row_base) */
static int TitanLayerRows(int layer)
{
   return layer == TITAN_SPRITE ? 256 : TITAN_ROWS;
}

/* public */
int TitanInit()
{
   int i;
   const int reinit = tt_context.inited;

   tt_render_regs_valid = 0;
   line_prio_valid = 0;
   tt_line_ofs = NULL;

   if (! tt_context.inited)
   {
      for(i = 0;i < 6;i++)
      {
         if ((tt_context.vdp2framebuffer[i] = (struct PixelData *)calloc(704 * TitanLayerRows(i), sizeof(struct PixelData))) == NULL)
            return -1;
      }

      /* linescreen 0 is not initialized as it's not used... */
      for(i = 1;i < 4;i++)
      {
         if ((tt_context.linescreen[i] = (u32 *)calloc(512, sizeof(u32))) == NULL)
            return -1;
      }

      if ((tt_context.backscreen = (struct PixelData  *)calloc(704 * 512, sizeof(struct PixelData))) == NULL)
         return -1;

      tt_context.inited = 1;
   }

   /* the priority threads: started here again after TitanStopThreads (a
      running one is left as it is) */
   for (i = 0; i < 5; i++)
   {
      priority_thread_context.draw_finished[i] = 1;
      priority_thread_context.need_draw[i] = 0;
   }
   YabThreadStart(YAB_THREAD_VIDSOFT_PRIORITY_0, VidsoftPriorityThread0, NULL);
   YabThreadStart(YAB_THREAD_VIDSOFT_PRIORITY_1, VidsoftPriorityThread1, NULL);
   YabThreadStart(YAB_THREAD_VIDSOFT_PRIORITY_2, VidsoftPriorityThread2, NULL);
   YabThreadStart(YAB_THREAD_VIDSOFT_PRIORITY_3, VidsoftPriorityThread3, NULL);
   YabThreadStart(YAB_THREAD_VIDSOFT_PRIORITY_4, VidsoftPriorityThread4, NULL);

   /* Freshly calloc()ed buffers are already zero; a memset would make all
    * six resident, while a normal-resolution game only ever touches the
    * first half of each. Re-inits zero the old contents by handing the pages
    * back, which keeps them out of memory until they are drawn to again. */
   for(i = 0;i < 6;i++)
   {
      if (reinit)
         YabReleasePages(tt_context.vdp2framebuffer[i], sizeof(struct PixelData) * 704 * TitanLayerRows(i));
      tt_context.layer_dirtied[i] = 0;
   }

   for(i = 1;i < 4;i++)
      memset(tt_context.linescreen[i], 0, sizeof(u32) * 512);

   return 0;
}

void TitanErase()
{
   int i = 0;

   int height = tt_context.vdp2height;

   if (vdp2_interlace)
      height /= 2;

   (void)height;
   // lines are cleared on first write (see TitanClaimLayerLine)
   tt_context.frame++;
   for (i = 0; i < 6; i++)
   {
      tt_context.layer_dirtied[i] = 0;
      tt_context.row_base[i] = vdp2_interlace && vdp2_is_odd_frame && i != TITAN_SPRITE ? 256 : 0;
   }
}

/* Titan keeps its buffers and threads from one game to the next (TitanInit
   allocates them once); between games their contents are dead, so their
   memory goes back to the system. The render threads must be idle */
void TitanReleaseMemory(void)
{
   int i;

   if (!tt_context.inited)
      return;
   for(i = 0;i < 6;i++)
      YabReleasePages(tt_context.vdp2framebuffer[i], sizeof(struct PixelData) * 704 * TitanLayerRows(i));
   YabReleasePages(tt_context.backscreen, sizeof(struct PixelData) * 704 * 512);
}

/* The priority threads end (VIDSoftDeInit, once nothing is drawing) */
void TitanStopThreads(void)
{
   int i;
   for (i = YAB_THREAD_VIDSOFT_PRIORITY_0; i <= YAB_THREAD_VIDSOFT_PRIORITY_4; i++)
      YabThreadStop(i);
}

void TitanSetResolution(int width, int height)
{
   int i;
   tt_context.vdp2width = width;
   tt_context.vdp2height = height;
   for (i = 0; i < 6; i++)
      tt_context.layer_dirtied[i] = 1;
}

void TitanSetLineColorCalc(u16 ccctl)
{
   tt_context.line_ccctl = ccctl;
}

void TitanSetLineExcc(const u32 *excc, int n)
{
   int i;
   tt_line_excc_on = excc != NULL && n > 0;
   if (!tt_line_excc_on)
      return;
   if (n > 270)
      n = 270;
   memcpy(tt_line_excc, excc, n * sizeof(u32));
   for (i = n; i < 270; i++)
      tt_line_excc[i] = excc[n - 1];
}

void TitanSetLineBlendModes(const u8 *modes, int n)
{
   int i;
   tt_line_mode_on = modes != NULL && n > 0;
   if (!tt_line_mode_on)
      return;
   if (n > 270)
      n = 270;
   memcpy(tt_line_mode, modes, n);
   for (i = n; i < 270; i++)
      tt_line_mode[i] = modes[n - 1];
}

int TitanOffsetAfterCalc(const Vdp2 *l, int n)
{
   /* CLOFEN's bit of each screen as the table has them */
   static const u8 bit[7] = { 3, 2, 1, 0, 4, 6, 5 };
   static u32 line_ofs[270][7][2];
   u16 cc = 0, en = 0;
   u32 any = 0;
   int i, s, k;

   tt_line_ofs = NULL;
   if (n > 270)
      n = 270;
   for (i = 0; i < n; i++)
   {
      cc |= l[i].CCCTL;
      en |= l[i].CLOFEN;
   }
   if (!(cc & 0x5F) || !(en & 0x7F))
      return 0;
   for (i = 0; i < n; i++)
   {
      if (i && !memcmp(&l[i].CLOFEN, &l[i - 1].CLOFEN, 8 * sizeof(u16)))
      {
         memcpy(line_ofs[i], line_ofs[i - 1], sizeof(line_ofs[0]));
         continue;
      }
      for (s = 0; s < 7; s++)
      {
         u32 pos = 0, neg = 0;
         if ((l[i].CLOFEN >> bit[s]) & 1)
         {
            /* the registers hold 9 bits, signed: red, green, blue (the Saturn's red is the byte
               the functions here name blue, and its blue their red) */
            const u16 *reg = (l[i].CLOFSL >> bit[s]) & 1 ? &l[i].COBR : &l[i].COAR;
            for (k = 0; k < 3; k++)
            {
               const int co = (reg[k] & 0xFF) - (reg[k] & 0x100);
               const u32 part = TitanCreatePixel(0, k == 2 ? 0xFF : 0, k == 1 ? 0xFF : 0, k == 0 ? 0xFF : 0) & 0x01010101;
               if (co > 0)
                  pos |= part * (u32)co;
               else if (co < 0)
                  neg |= part * (u32)(co < -0xFF ? 0xFF : -co);
            }
         }
         line_ofs[i][s][0] = pos;
         line_ofs[i][s][1] = neg;
         any |= pos | neg;
      }
   }
   for (; i < 270; i++)
      memcpy(line_ofs[i], line_ofs[n - 1], sizeof(line_ofs[0]));
   if (!any)
      return 0;
   tt_line_ofs = line_ofs;
   return 1;
}

void TitanSetBlendingMode(int blend_mode)
{
   tt_context.blend_mode = (blend_mode == TITAN_BLEND_BOTTOM || blend_mode == TITAN_BLEND_ADD) ? blend_mode : TITAN_BLEND_TOP;
   if (blend_mode == TITAN_BLEND_BOTTOM)
   {
      tt_context.blend = TitanBlendPixelsBottom;
      tt_context.trans = TitanTransBit;
   }
   else if (blend_mode == TITAN_BLEND_ADD)
   {
      tt_context.blend = TitanBlendPixelsAdd;
      tt_context.trans = TitanTransBit;
   }
   else
   {
      tt_context.blend = TitanBlendPixelsTop;
      tt_context.trans = TitanTransAlpha;
   }
}

/* The colour each back screen line was last filled with, at width
 * back_fill_width: refilling a line with the same colour is skipped. Only
 * TitanPutBackHLine writes the back screen, and most games keep the same
 * back colour frame after frame; the fill (8 bytes a pixel, 675 KB at
 * 352x240) took ~11% of the emulation thread on the Miyoo. */
static u32 back_fill_color[512];
static u8 back_fill_valid[512];
static int back_fill_width = -1;

void TitanPutBackHLine(s32 y, u32 color)
{
   struct PixelData* buffer = &tt_context.backscreen[(y * tt_context.vdp2width)];
   int i;

   if (back_fill_width != tt_context.vdp2width)
   {
      memset(back_fill_valid, 0, sizeof(back_fill_valid));
      back_fill_width = tt_context.vdp2width;
   }
   if (y >= 0 && y < 512)
   {
      if (back_fill_valid[y] && back_fill_color[y] == color)
         return;
      back_fill_valid[y] = 1;
      back_fill_color[y] = color;
   }

   for (i = 0; i < tt_context.vdp2width; i++)
      buffer[i].pixel = color;
}

void TitanPutLineHLine(int linescreen, s32 y, u32 color)
{
   if (linescreen == 0) return;

   {
      u32 * buffer = tt_context.linescreen[linescreen] + y;
      *buffer = color;
   }
}

u32 *TitanGetDotLineColors(int n)
{
   if (!tt_context.dot_linecolor[n])
      tt_context.dot_linecolor[n] = (u32 *)calloc(sizeof(u32), 704 * 256);
   return tt_context.dot_linecolor[n];
}

struct PixelData *TitanGetLayerLine(int layer, int y)
{
   return &tt_context.vdp2framebuffer[layer][TitanRow(layer, y) * tt_context.vdp2width];
}

int TitanClaimLayerLine(int layer, int y)
{
   y = TitanRow(layer, y);
   /* every band worker claims lines of the same layers: the flag is written
      once, not by each line of each worker (one cache line between the cores) */
   if (!__atomic_load_n(&tt_context.layer_dirtied[layer], __ATOMIC_RELAXED))
      __atomic_store_n(&tt_context.layer_dirtied[layer], 1, __ATOMIC_RELAXED);
   tt_context.line_maxprio[layer][y] = 7;
   if (tt_context.line_frame[layer][y] == tt_context.frame)
      return 0;
   tt_context.line_frame[layer][y] = tt_context.frame;
   if (layer == TITAN_SPRITE)
      tt_context.sprite_line_shadow[y & 255] = 0;
   return 1;
}

void TitanSetSpriteLineShadow(int y)
{
   tt_context.sprite_line_shadow[y & 255] = 1;
}

void TitanSetLineMaxPriority(int layer, int y, int maxprio)
{
   tt_context.line_maxprio[layer][TitanRow(layer, y)] = maxprio;
}

u32 TitanFrame(void)
{
   return tt_context.frame;
}

void TitanKeepLayerLines(int layer, u32 from)
{
   int y;
   for (y = 0; y < 512; y++)
      if (tt_context.line_frame[layer][y] == from)
      {
         tt_context.line_frame[layer][y] = tt_context.frame;
         tt_context.layer_dirtied[layer] = 1;
      }
}

void TitanKeepLayerLine(int layer, int y)
{
   tt_context.line_frame[layer][TitanRow(layer, y)] = tt_context.frame;
   /* band workers keep lines of the same layers (TitanClaimLayerLine) */
   if (!__atomic_load_n(&tt_context.layer_dirtied[layer], __ATOMIC_RELAXED))
      __atomic_store_n(&tt_context.layer_dirtied[layer], 1, __ATOMIC_RELAXED);
}

u32 TitanLineFrame(int layer, int y)
{
   return tt_context.line_frame[layer][TitanRow(layer, y)];
}

int TitanLineMaxPriority(int layer, int y)
{
   return tt_context.line_maxprio[layer][TitanRow(layer, y)];
}

u32 TitanLayerHash(int layer)
{
   u32 h = 0x811C9DC5u ^ tt_context.layer_dirtied[layer];
   int x, y;
   for (y = 0; y < tt_context.vdp2height && y + tt_context.row_base[layer] < 512; y++)
   {
      const int r = y + tt_context.row_base[layer];
      const struct PixelData *pd = &tt_context.vdp2framebuffer[layer][r * tt_context.vdp2width];
      if (tt_context.line_frame[layer][r] != tt_context.frame)
         continue;
      h = (h ^ (y | (u32)tt_context.line_maxprio[layer][r] << 16)) * 0x01000193u;
      for (x = 0; x < tt_context.vdp2width; x++)
         h = (h ^ pd[x].pixel ^ (u32)pd[x].meta << 7) * 0x01000193u;
   }
   return h;
}

void TitanPutPixel(int priority, s32 x, s32 y, u32 color, int linescreen, vdp2draw_struct* info)
{
   if (priority == 0) return;

   {
      int layer = info->titan_which_layer;
      struct PixelData *row = TitanGetLayerLine(layer, y);
      struct PixelData *pd = &row[x];
      if (TitanClaimLayerLine(layer, y))
         memset(row, 0, sizeof(struct PixelData) * tt_context.vdp2width);
      pd->pixel = color;
      pd->meta = TitanPackMeta(priority, linescreen, info->titan_shadow_type, info->titan_shadow_enabled);
   }
}

/* How many pixels ahead the compositing loop prefetches each row (0 = off).
 * Device, NiGHTS: 16..128 all alike, 32 chosen. */
#ifndef TITAN_PLD
#define TITAN_PLD 32
#endif

#if defined(__aarch64__) && !defined(WORDS_BIGENDIAN)
#include <arm_neon.h>
#define TITAN_MIX8 1
/* One row's four dots, taken where their key is above the best so far. A key is the priority in
   the top byte and the row's tie under it: TitanLineM's order. */
static INLINE __attribute__((always_inline)) void TitanPick4(uint32x4_t tie, const u32 *s, uint32x4_t *best, uint32x4_t *px, uint32x4_t *mt,
   const int late, const u32 *row_ofs, uint32x4_t *up, uint32x4_t *down)
{
   const uint32x4x2_t v2 = vld2q_u32(s);
   const uint32x4_t p = v2.val[0], m = v2.val[1];
   const uint32x4_t key = vsliq_n_u32(tie, m, 24);
   const uint32x4_t over = vcgtq_u32(key, *best);
   *best = vmaxq_u32(*best, key);
   *px = vbslq_u32(over, p, *px);
   *mt = vbslq_u32(over, m, *mt);
   if (late)
   {
      *up = vbslq_u32(over, vdupq_n_u32(row_ofs[0]), *up);
      *down = vbslq_u32(over, vdupq_n_u32(row_ofs[1]), *down);
   }
}

/* Four dots' finish: blended with the dot under them where they take part, offset, written. excc: a
   line with extended colour calculation or gradation, whose blended dots TitanDigPixel does */
static INLINE __attribute__((always_inline)) int TitanFinish4(const int mode, const int late, const int N, pixel_t *out,
   struct PixelData *const *sorted, const uint32x4_t *tie, int x, uint32x4_t back_px, uint32x4_t best, uint32x4_t px, uint32x4_t mt,
   uint32x4_t up, uint32x4_t down, int excc)
{
   const uint32x4_t none = vdupq_n_u32(0x00FFFFFF), full = vdupq_n_u32(0x3F000000);
   const uint32x4_t odd = vandq_u32(mt, vdupq_n_u32(0x00FFFF00));
   uint32x4_t trans, f;
   int i;

   if (mode == TITAN_BLEND_TOP)
      trans = vcgtq_u32(full, vandq_u32(px, full));
   else
      trans = vreinterpretq_u32_s32(vshrq_n_s32(vreinterpretq_s32_u32(px), 31));
   f = vorrq_u32(odd, trans);
   if (vgetq_lane_u64(vreinterpretq_u64_u32(vpmaxq_u32(f, f)), 0))
   {
      uint32x4_t best2 = none, px2 = back_px, mt2 = vdupq_n_u32(0), mixed;
      if (vmaxvq_u32(odd) || excc)
         return 0;
      for (i = 0; i < N; i++)
      {
         const u32 *s = (const u32 *)&sorted[i][x];
         const uint32x4x2_t v2 = vld2q_u32(s);
         const uint32x4_t p = v2.val[0], m = v2.val[1];
         const uint32x4_t key = vsliq_n_u32(tie[i], m, 24);
         const uint32x4_t over = vandq_u32(vcgtq_u32(key, best2), vcgtq_u32(best, key));
         best2 = vbslq_u32(over, key, best2);
         px2 = vbslq_u32(over, p, px2);
         mt2 = vbslq_u32(over, m, mt2);
      }
      /* (a shadow dot under a blended one) */
      if (vmaxvq_u32(vandq_u32(trans, vceqq_u32(vandq_u32(mt2, vdupq_n_u32(0x00FF0000)), vdupq_n_u32(TITAN_NORMAL_SHADOW << 16)))))
         return 0;
      if (mode == TITAN_BLEND_ADD)
         mixed = vorrq_u32(vandq_u32(vreinterpretq_u32_u8(vqaddq_u8(vreinterpretq_u8_u32(px), vreinterpretq_u8_u32(px2))), vdupq_n_u32(0x00FFFFFF)), full);
      else
      {
         const uint32x4_t k = vandq_u32(vshrq_n_u32(mode == TITAN_BLEND_BOTTOM ? px2 : px, 25), vdupq_n_u32(0x1F));
         const uint8x16_t kb = vreinterpretq_u8_u32(vmulq_n_u32(k, 0x00010101));
         const uint8x16_t jb = vsubq_u8(vreinterpretq_u8_u32(vdupq_n_u32(0x00202020)), kb);
         const uint8x16_t t = vreinterpretq_u8_u32(px), u = vreinterpretq_u8_u32(px2);
         const uint16x8_t lo = vmlal_u8(vmull_u8(vget_low_u8(t), vget_low_u8(kb)), vget_low_u8(u), vget_low_u8(jb));
         const uint16x8_t hi = vmlal_high_u8(vmull_high_u8(t, kb), u, jb);
         mixed = vreinterpretq_u32_u8(vshrn_high_n_u16(vshrn_n_u16(lo, 5), hi, 5));
         /* (the alpha byte came out 0) */
         mixed = vorrq_u32(mixed, mode == TITAN_BLEND_BOTTOM ? vandq_u32(px, full) : full);
      }
      px = vbslq_u32(trans, mixed, px);
   }
   if (late)
      px = vreinterpretq_u32_u8(vqsubq_u8(vqaddq_u8(vreinterpretq_u8_u32(px), vreinterpretq_u8_u32(up)), vreinterpretq_u8_u32(down)));
#ifdef USE_RGB_565
   {
      /* R, G and B, a byte each, to the top 16 bits: 5, 5 with a 0 under it, and 5 */
      uint32x4_t v = vshlq_n_u32(px, 24);
      v = vsriq_n_u32(v, vshlq_n_u32(px, 16), 5);
      v = vsriq_n_u32(v, vshlq_n_u32(px, 8), 11);
      vst1_u16(out, vand_u16(vshrn_n_u32(v, 16), vdup_n_u16(0xFFDF)));
   }
#elif defined(USE_RGB_555)
   {
      uint32x4_t v = vandq_u32(vshlq_n_u32(px, 7), vdupq_n_u32(0x7C00));
      v = vorrq_u32(v, vandq_u32(vshrq_n_u32(px, 6), vdupq_n_u32(0x3C0)));
      v = vorrq_u32(v, vandq_u32(vshrq_n_u32(px, 19), vdupq_n_u32(0x1F)));
      vst1_u16(out, vmovn_u32(v));
   }
#else
   {
      const uint32x4_t v = vaddq_u32(vorrq_u32(vshlq_n_u32(vandq_u32(px, full), 2), vandq_u32(px, vdupq_n_u32(0x00FFFFFF))), vdupq_n_u32(0x03000000));
      vst1q_u32(out, vandq_u32(v, vtstq_u32(px, px)));
   }
#endif
   return 1;
}

/* Eight dots at once, for the in-order cores (Cortex-A55): no test from dot to dot, so nothing waits
   on a load. Every row is compared in turn, and after each row one test stops where every dot's best
   is above what the rows left can hold. Colour calculation and the late colour offset are done here
   too. Returns which fours are done (bit 0, bit 1): a four with a dot that needs the line colour or a
   shadow isn't, nor on an excc line one with a dot that blends, and TitanLineM's loop does it.
   tie, max: each row's tie, and its highest key, in every lane; the rest as TitanLineM's. */
static INLINE __attribute__((always_inline)) int TitanMix8(const int mode, const int late, const int N, pixel_t *out,
   struct PixelData *const *sorted, const uint32x4_t *tie, const u32 *max, int x, const struct PixelData *back,
   const u32 (*sorted_ofs)[2], const u32 *back_ofs, int excc)
{
   const uint32x4_t none = vdupq_n_u32(0x00FFFFFF);
   uint32x4_t best0 = none, best1 = none, px0, px1, mt0, mt1, up0, up1, down0, down1, back0, back1;
   int i, done;

   {
      const uint32x4_t a = vld1q_u32((const u32 *)back), b = vld1q_u32((const u32 *)(back + 2));
      const uint32x4_t c = vld1q_u32((const u32 *)(back + 4)), d = vld1q_u32((const u32 *)(back + 6));
      px0 = back0 = vuzp1q_u32(a, b); mt0 = vuzp2q_u32(a, b);
      px1 = back1 = vuzp1q_u32(c, d); mt1 = vuzp2q_u32(c, d);
   }
   up0 = up1 = vdupq_n_u32(late ? back_ofs[0] : 0);
   down0 = down1 = vdupq_n_u32(late ? back_ofs[1] : 0);
   for (i = 0; i < N; i++)
   {
      const u32 *s = (const u32 *)&sorted[i][x];
      TitanPick4(tie[i], s, &best0, &px0, &mt0, late, late ? sorted_ofs[i] : NULL, &up0, &down0);
      TitanPick4(tie[i], s + 8, &best1, &px1, &mt1, late, late ? sorted_ofs[i] : NULL, &up1, &down1);
      if (i < N - 1 && vminvq_u32(vminq_u32(best0, best1)) > max[i + 1])
         break;
   }
   done = TitanFinish4(mode, late, N, out, sorted, tie, x, back0, best0, px0, mt0, up0, down0, excc);
   done |= TitanFinish4(mode, late, N, out + 4, sorted, tie, x + 4, back1, best1, px1, mt1, up1, down1, excc) << 1;
   return done;
}
#endif

/* One line of TitanRenderLinesM() for N rows (N constant per copy): find the
 * top pixel, stopping once no remaining row can beat it, with the next row's
 * priority loaded before the current one is compared. On the Miyoo's
 * in-order Cortex-A7 a compare right after its load stalled for the load;
 * now the load overlaps the previous compare. sorted[N] is an empty row, so
 * reading one row ahead is always valid. late: the colour offset is added
 * here, the top dot's screen's after its colour calculation (sorted_ofs: each
 * sorted row's; ofs: TitanDigPixelL's). */
static INLINE __attribute__((always_inline)) void TitanLineM(const int mode, const int late, const int N, pixel_t *disp_row,
   struct PixelData *const *sorted_in, const int *sorted_tie_in, const int *sorted_max_in, struct PixelData **rows, int num_rows,
   int layer_pos, int y, int sprite_window, int width, const u32 (*sorted_ofs)[2], const u32 (*ofs)[2],
   u32 excc, const u8 *row_layer, const struct PixelData *grad)
{
   struct PixelData *sorted[7];
   int tie[6], smax[6];
   int i, x;
#ifdef TITAN_MIX8
   uint32x4_t tiev[6];
   u32 maxk[6];
   int done = 0;
   /* an excc line: after a four left undone (a blended dot), the next 32 dots skip TitanMix8, which
      would do them twice where the line's blended dots are many */
   int mix_from = 0;
#endif

   for (i = 0; i < N; i++)
   {
      sorted[i] = sorted_in[i];
      tie[i] = sorted_tie_in[i];
      smax[i] = sorted_max_in[i];
   }
   sorted[N] = titan_empty_line;
#ifdef TITAN_MIX8
   for (i = 0; i < N; i++)
   {
      tiev[i] = vdupq_n_u32(tie[i]);
      maxk[i] = ((u32)(smax[i] >> 3) << 24) | tie[i];
   }
#endif

   for (x = 0; x < width; x++, layer_pos++)
   {
      struct PixelData *top = NULL;
      int topi = 0;
      u32 dot;

#ifdef TITAN_MIX8
      /* eight dots; a four left undone goes through the loop, the next one over it */
      if ((x & 7) == 0 && x + 8 <= width && x >= mix_from)
      {
         done = TitanMix8(mode, late, N, disp_row + x, sorted, tiev, maxk, x, &tt_context.backscreen[layer_pos], sorted_ofs, late ? ofs[num_rows] : NULL, excc != 0);
         if (excc && done != 3)
            mix_from = x + 40;
      }
      if ((x & 3) == 0 && done)
      {
         const int skip = done & 1;
         done >>= 1;
         if (skip)
         {
            x += 3;
            layer_pos += 3;
            continue;
         }
      }
#endif

#if TITAN_PLD
      /* Once per cache line (8 pixels) of each row: the rows are written by
       * other threads a frame's work earlier and are out of the cache, and
       * the in-order Cortex-A7 stalled on every line it first read. */
      if ((x & 7) == 0)
         for (i = 0; i < N; i++)
            __builtin_prefetch(&sorted[i][x + TITAN_PLD]);
#endif

      if (N > 0)
      {
         int best = 0;
         int pn = sorted[0][x].priority;
         for (i = 0; i < N && best < smax[i]; i++)
         {
            const int p = pn;
            pn = sorted[i + 1][x].priority;
            if (p)
            {
               const int key = p * 8 + tie[i];
               if (key > best)
               {
                  best = key;
                  top = &sorted[i][x];
                  topi = i;
               }
            }
         }
      }

      /* If the top pixel is opaque and has no shadow, nothing below it
       * matters. Otherwise TitanDigPixel does the full job. */
      if (top && !top->shadow_type)
      {
         u32 pixel = top->pixel;
         /* (extended colour calculation with the line colour: TitanDigPixel) */
         if (excc && top->linescreen)
            goto dig;
         if (top->linescreen && TitanTransM(mode, pixel))
            pixel = TitanBlendM(mode, pixel, TitanLineColor(top, layer_pos, y));
         if (!TitanTransM(mode, pixel))
         {
            if (late)
               pixel = TitanOffset(pixel, sorted_ofs[topi]);
            disp_row[x] = pixel ? TitanFixAlpha(pixel) : 0;
            continue;
         }

         /* (extended colour calculation: TitanDigPixel) */
         if (excc)
            goto dig;

         /* The pixel is blended with the one below it: the best of the other
          * rows (what TitanDigPixel would pick as p2), found the same way as
          * the top one, stopping once no remaining row can beat it, else the
          * back screen. */
         {
            struct PixelData *p2 = NULL;
            int best2 = 0;
            for (i = 0; i < N && best2 < smax[i]; i++)
            {
               const int p = sorted[i][x].priority;
               if (p && i != topi)
               {
                  const int key = p * 8 + tie[i];
                  if (key > best2)
                  {
                     best2 = key;
                     p2 = &sorted[i][x];
                  }
               }
            }
            if (!p2) p2 = &tt_context.backscreen[layer_pos];
            /* (a shadow dot under the top one: TitanDigPixel looks under it) */
            if (p2->shadow_type != TITAN_NORMAL_SHADOW)
            {
               pixel = TitanBlendM(mode, pixel, p2->pixel);
               if (late)
                  pixel = TitanOffset(pixel, sorted_ofs[topi]);
               disp_row[x] = pixel ? TitanFixAlpha(pixel) : 0;
               continue;
            }
         }
      }

dig:
      dot = late ? TitanDigPixelOffset(mode, sprite_window, rows, num_rows, x, layer_pos, y, ofs, excc, row_layer, grad) :
                   TitanDigPixel(mode, sprite_window, rows, num_rows, x, layer_pos, y, excc, row_layer, grad);
      disp_row[x] = dot ? TitanFixAlpha(dot) : 0;
   }
}

static void TitanRenderLinesPlain(int mode, pixel_t * dispbuffer, int start_line, int end_line);

/* The lines of a picture: late, with the colour offsets added after colour calculation
   (TitanOffsetAfterCalc); a constant of each of its two copies below. */
static INLINE __attribute__((always_inline)) void TitanRenderLinesML(const int mode, const int late, pixel_t * dispbuffer,
   int start_line, int end_line)
{
   int y, layer_y;
   int line_increment, interlace_line;
   const int sprite_window = (TT_REGS->SPCTL & 0x10) != 0;

   Vdp2GetInterlaceInfo(&interlace_line, &line_increment);

   set_layer_y(start_line, &layer_y);
   
   for (y = start_line + interlace_line; y < end_line; y += line_increment)
   {
      pixel_t *disp_row = dispbuffer + (y * tt_context.vdp2width);
      int layer_pos = layer_y * tt_context.vdp2width;
      struct PixelData *rows[6];
      u8 row_layer[6];
      const u32 excc = tt_line_excc_on ? tt_line_excc[layer_y < 270 ? layer_y : 269] : 0;
      /* gradation: the blurred screen's row, when it is drawn on this line */
      const struct PixelData *grad = NULL;
      /* The same rows ordered by the highest key any of their pixels can
       * have, where key = priority * 8 + tie and tie prefers earlier rows,
       * exactly as TitanDigPixel picks the top pixel */
      struct PixelData *sorted[6];
      int sorted_tie[6], sorted_max[6];
      int i, j, num_rows = 0;
      /* late: the line's colour offsets, of the rows as sorted and as TitanDigPixel has them */
      const u32 (*const line_ofs)[2] = late ? tt_line_ofs[layer_y < 270 ? layer_y : 269] : NULL;
      u32 sorted_ofs[6][2], ofs[7][2];

      if (late)
      {
         u32 any = line_ofs[6][0] | line_ofs[6][1];
         for (i = 0; i < tt_context.num_active_layers; i++)
         {
            const int layer = tt_context.active_layers[i];
            if (tt_context.line_frame[layer][TitanRow(layer, layer_y)] == tt_context.frame)
               any |= line_ofs[layer][0] | line_ofs[layer][1];
         }
         /* a line none of whose screens has an offset */
         if (!any)
         {
            TitanRenderLinesPlain(mode, dispbuffer, y - interlace_line, y + 1);
            layer_y++;
            continue;
         }
      }

      for (i = 0; i < tt_context.num_active_layers; i++)
      {
         int layer = tt_context.active_layers[i];
         const int ly = TitanRow(layer, layer_y);
         if (tt_context.line_frame[layer][ly] == tt_context.frame)
         {
            int tie = 7 - num_rows;
            int max = tt_context.line_maxprio[layer][ly] * 8 + tie;
            for (j = num_rows; j > 0 && sorted_max[j - 1] < max; j--)
            {
               sorted[j] = sorted[j - 1];
               sorted_tie[j] = sorted_tie[j - 1];
               sorted_max[j] = sorted_max[j - 1];
               if (late)
               {
                  sorted_ofs[j][0] = sorted_ofs[j - 1][0];
                  sorted_ofs[j][1] = sorted_ofs[j - 1][1];
               }
            }
            sorted[j] = &tt_context.vdp2framebuffer[layer][ly * tt_context.vdp2width];
            sorted_tie[j] = tie;
            sorted_max[j] = max;
            if (late)
            {
               sorted_ofs[j][0] = ofs[num_rows][0] = line_ofs[layer][0];
               sorted_ofs[j][1] = ofs[num_rows][1] = line_ofs[layer][1];
            }
            row_layer[num_rows] = (u8)layer;
            if ((excc & 0xFF) == TITAN_GRAD && layer == (int)((excc >> 24) & 7))
               grad = &tt_context.vdp2framebuffer[layer][ly * tt_context.vdp2width];
            rows[num_rows++] = &tt_context.vdp2framebuffer[layer][ly * tt_context.vdp2width];
         }
      }
      if (late)
      {
         ofs[num_rows][0] = line_ofs[6][0];
         ofs[num_rows][1] = line_ofs[6][1];
      }

      switch (num_rows)
      {
#define LINE_N(N) case N: TitanLineM(mode, late, N, disp_row, sorted, sorted_tie, sorted_max, rows, num_rows, layer_pos, y, sprite_window, tt_context.vdp2width, sorted_ofs, ofs, excc & 0xFF ? excc : 0, row_layer, grad); break;
      LINE_N(0) LINE_N(1) LINE_N(2) LINE_N(3) LINE_N(4) LINE_N(5) LINE_N(6)
#undef LINE_N
      }

      layer_y++;
   }
}

static INLINE void TitanRenderLinesM(const int mode, pixel_t * dispbuffer, int start_line, int end_line)
{
   TitanRenderLinesML(mode, 0, dispbuffer, start_line, end_line);
}

/* (apart from TitanRenderLinesM, whose loops stay as they were) */
static __attribute__((noinline)) void TitanRenderLinesOffsetM(const int mode, pixel_t * dispbuffer, int start_line, int end_line)
{
   TitanRenderLinesML(mode, 1, dispbuffer, start_line, end_line);
}

static void TitanRenderLinesPlain(int mode, pixel_t * dispbuffer, int start_line, int end_line)
{
   switch (mode)
   {
   case TITAN_BLEND_BOTTOM: TitanRenderLinesM(TITAN_BLEND_BOTTOM, dispbuffer, start_line, end_line); break;
   case TITAN_BLEND_ADD:    TitanRenderLinesM(TITAN_BLEND_ADD, dispbuffer, start_line, end_line); break;
   default:                 TitanRenderLinesM(TITAN_BLEND_TOP, dispbuffer, start_line, end_line); break;
   }
}

void TitanRenderLines(pixel_t * dispbuffer, int start_line, int end_line)
{
   if (!tt_context.inited || (!tt_context.trans))
   {
      return;
   }

   if (tt_line_mode_on)
   {
      /* runs of lines with one mode; a layer line is two display rows when interlaced */
      const int unit = vdp2_interlace ? 2 : 1;
      int a = start_line;
      while (a < end_line)
      {
         const int ly = a / unit, mode = tt_line_mode[ly < 270 ? ly : 269];
         int b = (ly + 1) * unit;
         while (b < end_line && tt_line_mode[b / unit < 270 ? b / unit : 269] == mode)
            b += unit;
         if (b > end_line)
            b = end_line;
         if (tt_line_ofs)
            TitanRenderLinesOffsetM(mode, dispbuffer, a, b);
         else
            TitanRenderLinesPlain(mode, dispbuffer, a, b);
         a = b;
      }
      return;
   }

   if (tt_line_ofs)
      TitanRenderLinesOffsetM(tt_context.blend_mode, dispbuffer, start_line, end_line);
   else
      TitanRenderLinesPlain(tt_context.blend_mode, dispbuffer, start_line, end_line);
}

//num + 1 needs to be an even number to avoid issues with interlace modes
void VIDSoftSetNumPriorityThreads(int num)
{
   vidsoft_num_priority_threads = num > 5 ? 5 : num;

   if (num == 2)
      vidsoft_num_priority_threads = 1;

   if (num == 4)
      vidsoft_num_priority_threads = 3;
}

void TitanStartPriorityThread(int which)
{
   priority_thread_context.draw_finished[which] = 0;
   YabFlagSet(priority_thread_context.need_draw[which], 1);
   YabThreadWake(YAB_THREAD_VIDSOFT_PRIORITY_0 + which);
}

void TitanWaitForPriorityThread(int which)
{
   YabFlagWait(&priority_thread_context.draw_finished[which]);
}

/* Compositing started by TitanRenderStart, not yet waited for */
static int titan_threads_pending;

/* The lines split between the priority threads and, unless the main thread
   goes on with other work (async), the main thread; async returns at once
   (TitanRenderWait) */
static void TitanRenderThreads(pixel_t * dispbuffer, int can_use_simplified, int async)
{
   int i;
   const int main_job = !async;
   int total_jobs = vidsoft_num_priority_threads + main_job;
   /* an even number of lines a job: an interlaced picture's job starts on its first field's line
      (set_layer_y) */
   int num_lines_per_job = (tt_context.vdp2height / total_jobs) & ~1;
   int remainder = tt_context.vdp2height - num_lines_per_job * total_jobs;
   int starts[6] = { 0 }; 
   int ends[6] = { 0 };

   priority_thread_context.dispbuffer = dispbuffer;
   priority_thread_context.use_simplified = can_use_simplified;

   for (i = 0; i < total_jobs; i++)
   {
      starts[i] = num_lines_per_job * i;
      ends[i] = ((i + 1) * num_lines_per_job);
   }

   for (i = 0; i < vidsoft_num_priority_threads; i++)
   {
      priority_thread_context.lines[i].start = starts[i + main_job];
      priority_thread_context.lines[i].end = ends[i + main_job];
   }

   //put any remaining lines on the last thread
   priority_thread_context.lines[vidsoft_num_priority_threads - 1].end += remainder;

   for (i = 0; i < vidsoft_num_priority_threads; i++)
   {
      TitanStartPriorityThread(i);
   }

   if (async)
   {
      titan_threads_pending = 1;
      return;
   }

   TitanRenderSimplifiedCheck(dispbuffer, starts[0], ends[0], can_use_simplified);

   for (i = 0; i < vidsoft_num_priority_threads; i++)
   {
      TitanWaitForPriorityThread(i);
   }
}

void TitanRenderWait(void)
{
   int i;
   if (!titan_threads_pending)
      return;
   {
      YAB_PROF_BEGIN(PROF_TITAN);
      for (i = 0; i < vidsoft_num_priority_threads; i++)
         TitanWaitForPriorityThread(i);
      YAB_PROF_END(PROF_TITAN);
   }
   titan_threads_pending = 0;
}

/* What TitanRender and the line renderers read at VBlank-IN (the live
   registers, and the layers' priorities from TitanSetLinePriorities), as they
   were at its last run: the exact skip (vdp2.c) asks whether compositing the
   kept layers again would read the same. Anything they come to read from
   Vdp2Regs must be added here, as it is read. */
static void TitanReadRenderRegs(u16 *r)
{
   r[0] = TT_REGS->SPCTL & 0x10;
   r[1] = ((TT_REGS->CCCTL | tt_context.line_ccctl) & 0x807f) != 0;
   r[2] = (TT_REGS->SFPRMD & 0x3ff) != 0;
   r[3] = (TT_REGS->LNCLEN & 0x1f) != 0;
   r[4] = ((TT_REGS->SDCTL & 0x13F) != 0) | (TT_REGS->SDCTL & 0x20);
   if (line_prio_valid)
   {
      r[5] = (u16)(line_prio[TITAN_NBG0] | (line_prio[TITAN_NBG1] << 8));
      r[6] = (u16)(line_prio[TITAN_NBG2] | (line_prio[TITAN_NBG3] << 8));
      r[7] = (u16)(line_prio[TITAN_RBG0] | (line_prio_vary << 8));
   }
   else
   {
      r[5] = TT_REGS->PRINA & 0x707;
      r[6] = TT_REGS->PRINB & 0x707;
      r[7] = TT_REGS->PRIR & 0x7;
   }
}

void TitanSetLinePriorities(const int *prio, int vary)
{
   int i;
   for (i = 0; i < 5; i++)
      line_prio[i] = prio[i];
   line_prio_vary = vary;
   line_prio_valid = 1;
}

int TitanRenderInputsSame(void)
{
   u16 r[8];
   if (!tt_render_regs_valid)
      return 0;
   TitanReadRenderRegs(r);
   return !memcmp(r, tt_render_regs, sizeof(r));
}

static void TitanRenderAll(pixel_t * dispbuffer, int async);
void TitanRender(pixel_t * dispbuffer) { YAB_PROF_BEGIN(PROF_TITAN); TitanRenderAll(dispbuffer, 0); YAB_PROF_END(PROF_TITAN); }
void TitanRenderStart(pixel_t * dispbuffer) { YAB_PROF_BEGIN(PROF_TITAN); TitanRenderAll(dispbuffer, 1); YAB_PROF_END(PROF_TITAN); }

/* The frame's compositing setup: the registers, whether the simplified path
   applies (returned), the layers' priorities and the active layers, those
   written this frame or, with all_layers, every layer (one with nothing
   written reads as empty rows). -1: nothing to composite with. */
static int TitanRenderSetup(int all_layers)
{
#ifdef TITAN_MIX8
   /* the eight-dot mixer does the per-pixel path's work faster than the fast compositor its own */
   const int simple_allowed = 0;
#else
   const int simple_allowed = 1;
#endif
   int can_use_simplified_rendering = simple_allowed;
   int i;

   if (!tt_context.inited || (!tt_context.trans))
   {
      return -1;
   }
   TitanReadRenderRegs(tt_render_regs);
   tt_render_regs_valid = 1;

   //using color calculation (on any line, when it changes inside the display)
   if (((TT_REGS->CCCTL | tt_context.line_ccctl) & 0x807f) != 0)
      can_use_simplified_rendering = 0;

   //colour offsets to add after colour calculation
   if (tt_line_ofs)
      can_use_simplified_rendering = 0;

   //using special priority
   if ((TT_REGS->SFPRMD & 0x3ff) != 0)
      can_use_simplified_rendering = 0;

   //using line screen
   if ((TT_REGS->LNCLEN & 0x1f) != 0)
      can_use_simplified_rendering = 0;

   //using shadow
   if ((TT_REGS->SDCTL & 0x13F) != 0)
      can_use_simplified_rendering = 0;

   if (line_prio_valid)
   {
      for (i = 0; i < 5; i++)
         tt_context.layer_priority[i] = line_prio[i];
      //priorities that change inside the display: the per-pixel path, which reads each pixel's
      if (line_prio_vary)
         can_use_simplified_rendering = 0;
   }
   else
   {
      tt_context.layer_priority[TITAN_NBG0] = TT_REGS->PRINA & 0x7;
      tt_context.layer_priority[TITAN_NBG1] = ((TT_REGS->PRINA >> 8) & 0x7);
      tt_context.layer_priority[TITAN_NBG2] = (TT_REGS->PRINB & 0x7);
      tt_context.layer_priority[TITAN_NBG3] = ((TT_REGS->PRINB >> 8) & 0x7);
      tt_context.layer_priority[TITAN_RBG0] = (TT_REGS->PRIR & 0x7);
   }

   tt_context.num_active_layers = 0;
   for (i = TITAN_SPRITE; i >= 0; i--)
      if (all_layers || tt_context.layer_dirtied[i])
         tt_context.active_layers[tt_context.num_active_layers++] = i;
   return can_use_simplified_rendering;
}

/* Band-major compositing (vidsoft.c, YAB_BAND_MAJOR): the frame's setup once,
   before any band is drawn, so with every layer active; then each band's
   lines as soon as its layers are drawn */
static int titan_band_simplified = -1;
void TitanRenderBandsBegin(void)
{
   titan_band_simplified = TitanRenderSetup(1);
}
void TitanRenderBand(pixel_t * dispbuffer, int start_line, int end_line)
{
   if (titan_band_simplified < 0)
      return;
   if (end_line > tt_context.vdp2height)
      end_line = tt_context.vdp2height;
   if (start_line < end_line)
      TitanRenderSimplifiedCheck(dispbuffer, start_line, end_line, titan_band_simplified);
}

static void TitanRenderAll(pixel_t * dispbuffer, int async)
{
   int can_use_simplified_rendering = TitanRenderSetup(0);

   if (can_use_simplified_rendering < 0)
      return;

   if (vidsoft_num_priority_threads > 0)
   {
      TitanRenderThreads(dispbuffer, can_use_simplified_rendering, async);
   }
   else
   {
      TitanRenderSimplifiedCheck(dispbuffer, 0, tt_context.vdp2height, can_use_simplified_rendering);
   }
}

