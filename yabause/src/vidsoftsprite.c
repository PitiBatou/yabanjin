/* Changed for Yabanjin in 2026; the git history records each change and its date. */
/*  Copyright 2003-2004 Guillaume Duhamel
    Copyright 2004-2008 Theo Berkau
    Copyright 2006 Fabien Coulon
    Copyright 2015 R. Danbrook
    (vidsoft.c, which this is derived from)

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

/*! \file vidsoftsprite.c
    \brief The software renderer's sprite layer: the VDP1 framebuffer drawn as a
    VDP2 screen, for every framebuffer mode (vidsoftsprite8.c has the lean
    loop of the common 8-bit case).
*/

#include "vidsoft.h"
#include "vidsoftquad.h"
#include "yabprof.h"
#include "vidshared.h"
#include "debug.h"
#include "vdp2.h"
#include "titan/titan.h"
#include "vidsoftkeep.h"
#include "vidsoftpriv.h"
#include "yui.h"
#include "threads.h"
#include "yabause.h"
#include <limits.h>

#include <stdlib.h>
#include <limits.h>

/* The sprite priority numbers (PRISA-PRISD) and colour calculation ratios
   (CCRSA-CCRSD) by the sprite data's priority and ratio fields */
void VidsoftSpriteTables(const Vdp2 *regs, u8 *prioritytable, u8 *colorcalctable)
{
   prioritytable[0] = regs->PRISA & 0x7;
   prioritytable[1] = (regs->PRISA >> 8) & 0x7;
   prioritytable[2] = regs->PRISB & 0x7;
   prioritytable[3] = (regs->PRISB >> 8) & 0x7;
   prioritytable[4] = regs->PRISC & 0x7;
   prioritytable[5] = (regs->PRISC >> 8) & 0x7;
   prioritytable[6] = regs->PRISD & 0x7;
   prioritytable[7] = (regs->PRISD >> 8) & 0x7;
   colorcalctable[0] = VidsoftRatioAlpha(regs->CCRSA);
   colorcalctable[1] = VidsoftRatioAlpha(regs->CCRSA >> 8);
   colorcalctable[2] = VidsoftRatioAlpha(regs->CCRSB);
   colorcalctable[3] = VidsoftRatioAlpha(regs->CCRSB >> 8);
   colorcalctable[4] = VidsoftRatioAlpha(regs->CCRSC);
   colorcalctable[5] = VidsoftRatioAlpha(regs->CCRSC >> 8);
   colorcalctable[6] = VidsoftRatioAlpha(regs->CCRSD);
   colorcalctable[7] = VidsoftRatioAlpha(regs->CCRSD >> 8);
}

/* A line's colour offset, priorities, colour calculation condition and ratios and line colour
   insertion: games change them in the HBlank (Resident Evil's title menu raises the sprite priority
   of its text's lines; Silhouette Mirage's text box blends every sprite dot) */
static void LoadLineParamsSprite(vdp2draw_struct * info, int line, Vdp2* lines, u8 *prioritytable, u8 *colorcalctable,
   int *spcccs, int *spccn)
{
   Vdp2 * regs;

   regs = Vdp2RestoreRegs(line, lines);
   if (regs == NULL) return;
   *spcccs = (regs->SPCTL >> 12) & 0x3;
   *spccn = (regs->SPCTL >> 8) & 0x7;
   ReadVdp2ColorOffset(regs, info, 0x40, 0x40);
   VidsoftSpriteTables(regs, prioritytable, colorcalctable);
   if (vidsoft_lnclen_lines)
      info->linescreen = (regs->LNCLEN >> 5) & 1;
}

//////////////////////////////////////////////////////////////////////////////

/* TitanPutPixel() for the sprite layer, writing through a per-line pointer
 * that is claimed (and cleared if stale) on the first pixel of the line */
/* rgb: a dot of direct colour (extended colour calculation tells it from a palette dot) */
static INLINE void VidsoftSpritePut(struct PixelData **line, int priority, s32 x, s32 y, u32 color, int linescreen, vdp2draw_struct *info,
   int rgb)
{
   if (priority == 0)
      return;

   if (!*line)
   {
      *line = TitanGetLayerLine(TITAN_SPRITE, y);
      if (TitanClaimLayerLine(TITAN_SPRITE, y))
         memset(*line, 0, sizeof(struct PixelData) * vdp2width);
   }

   (*line)[x].pixel = color;
   (*line)[x].meta = TitanPackMeta(priority, linescreen, info->titan_shadow_type, info->titan_shadow_enabled | rgb << 1);
}

/* The sprite layer's display lines [band_y0, band_y1); the earlier lines are
 * walked for what they carry (the line window addresses, the line's colour
 * offset, which a line without registers of its own keeps from the line
 * before, the framebuffer row in interlace and the Titan row). The sprite
 * window mask is cleared by the caller: it is indexed by framebuffer
 * position, any row of which a rotated framebuffer can reach from any line. */
static void VidsoftDrawSpriteBand(Vdp2 * vdp2_regs, u8 * spr_window_mask, u8* vdp1_front_framebuffer, u8 * vdp2_ram, Vdp1* vdp1_regs, Vdp2* vdp2_lines, u8*color_ram,
                                  int band_y0, int band_y1)
{
   int i, i2;
   u16 pixel;
   u8 prioritytable[8];
   u32 vdp1coloroffset;
   int colormode = vdp2_regs->SPCTL & 0x20;
   vdp2draw_struct info = { 0 };
   int islinewindow;
   clipping_struct clip[2];
   u32 linewnd0addr, linewnd1addr;
   int wctl;
   clipping_struct colorcalcwindow[2];
   int framebuffer_readout_y = 0;
   int start_line = 0, line_increment = 0;
   int sprite_window_enabled = vdp2_regs->SPCTL & 0x10;
   int vdp1spritetype = 0;
   int post_calc = 0, clof_on = 0;
   int fast = 0, xmode = 0, ccwin_on = 0;
   u8 winline[704], ccwin[704], ccline[704];
#define SPRITE_POST(v) (post_calc == 0 ? (v) : post_calc == 1 ? DoColorOffset(&info, (v)) : info.PostPixelFetchCalc(&info, (v)))

   // Figure out whether to draw vdp1 framebuffer or vdp2 framebuffer pixels
   // based on priority
   if (Vdp1External.disptoggle && (vdp2_regs->TVMD & 0x8000))
   {
      int SPCCCS = (vdp2_regs->SPCTL >> 12) & 0x3;
      int SPCCN = (vdp2_regs->SPCTL >> 8) & 0x7;
      /* A shadow dot darkens the screens SDCTL enables it on. With none enabled it shows nothing,
         and a transparent dot with its top bit set is a shadow only when TPSDSL says so. */
      const int shadow_any = (vdp2_regs->SDCTL & 0x3F) != 0;
      const int shadow_tp = shadow_any && (vdp2_regs->SDCTL & 0x100);
      /* the line being drawn holds a dot that shadows itself (TitanSetSpriteLineShadow) */
      int self_shadow = 0;
      u8 colorcalctable[8];
      vdp2rotationparameterfp_struct p;
      int x, y;
      /* the ratios are the second screen's (CCRTMD): every dot carries its own */
      const int ratio_second = (vdp2_regs->CCCTL & 0x200) != 0;
      int output_y = 0;

      VidsoftSpriteTables(vdp2_regs, prioritytable, colorcalctable);

      vdp1coloroffset = (vdp2_regs->CRAOFB & 0x70) << 4;
      vdp1spritetype = vdp2_regs->SPCTL & 0xF;

      ReadVdp2ColorOffset(vdp2_regs, &info, 0x40, 0x40);
      /* the offset is on for the frame if enabled now; its value can change
       * per line (LoadLineParamsSprite), so a zero is skipped line by line */
      clof_on = !vidsoft_ofs_late && (vdp2_regs->CLOFEN & 0x40) != 0;

      wctl = vdp2_regs->WCTLC >> 8;
      clip[0].xstart = clip[0].ystart = clip[0].xend = clip[0].yend = 0;
      clip[1].xstart = clip[1].ystart = clip[1].xend = clip[1].yend = 0;
      ReadWindowData(wctl, clip, vdp2_regs);
      linewnd0addr = linewnd1addr = 0;
      ReadLineWindowData(&islinewindow, wctl, &linewnd0addr, &linewnd1addr, vdp2_regs);

      /* color calculation window: in => no color calc, out => color calc */
      ReadWindowData(vdp2_regs->WCTLD >> 8, colorcalcwindow, vdp2_regs);

      if (vdp1_regs->TVMR & 2)
         Vdp2ReadRotationTableFP(0, &p, vdp2_regs, vdp2_ram);

      info.titan_which_layer = TITAN_SPRITE;

      info.linescreen = (vdp2_regs->LNCLEN >> 5) & 1;

      Vdp2GetInterlaceInfo(&start_line, &line_increment);

      /* The common case gets a lean loop (identical output): 16-bit
       * framebuffer, not rotated, the sprite window in no window of the
       * layer's own. The window tests become per-line tables, the
       * framebuffer readout step is fixed per frame, and empty pixels cost a
       * load and a compare. With the sprite window on, a dot's top bit goes
       * to the mask, and the layer's window hides palette dots only. */
      fast = vdp1pixelsize == 2 && !(vdp1_regs->TVMR & 2) &&
             !(wctl & 0x20) && !((vdp2_regs->WCTLD >> 8) & 0x20) && vdp2width <= 704;
      if (fast)
      {
         if (vdp1width == 512 && vdp2_x_hires)
            xmode = 1;                  /* x = i / 2 */
         else if (vdp1width == 1024 && !vdp2_x_hires)
            xmode = 2;                  /* x = i * 2 */
         else
            xmode = 0;                  /* x = i */
         /* except for a 512-wide framebuffer on a low-res screen (x = i),
            the generic loop advances its readout position only for pixels
            that pass the window test: with a window that isn't the same */
         if (!sprite_window_enabled && !(vdp1width == 512 && !vdp2_x_hires) && (wctl & 0x2a))
            fast = 0;
         ccwin_on = (vdp2_regs->CCCTL & 0x40) != 0;
         VidsoftWindowLine(vdp2_regs->WCTLD >> 8, colorcalcwindow, 0, vdp2width, ccwin);
      }

      for (i2 = start_line; i2 < vdp2height && i2 < band_y1; i2 += line_increment)
      {
         float framebuffer_readout_pos = 0;
         struct PixelData *sprite_line = NULL; // claimed on the first pixel written

         ReadLineWindowClip(islinewindow, clip, &linewnd0addr, &linewnd1addr, vdp2_ram, vdp2_regs);

         if (vdp2_interlace)
            LoadLineParamsSprite(&info, i2 / 2, vdp2_lines, prioritytable, colorcalctable, &SPCCCS, &SPCCN);
         else
            LoadLineParamsSprite(&info, i2, vdp2_lines, prioritytable, colorcalctable, &SPCCCS, &SPCCN);
         post_calc = clof_on && (info.cor | info.cog | info.cob);

         if (vdp2_interlace)
         {
            y = framebuffer_readout_y;
            framebuffer_readout_y += 1;
         }
         else
         {
            y = i2;
         }

         /* another band's line */
         if (i2 < band_y0)
         {
            output_y++;
            continue;
         }

         /* a line with no framebuffer row behind it has no sprite dots: the
            row is read only below the framebuffer's height (a rotated
            framebuffer finds its rows per dot, masked) */
         if (!(vdp1_regs->TVMR & 2) && (unsigned)y >= (unsigned)vdp1height)
         {
            output_y++;
            continue;
         }

         if (fast)
         {
            const u16 *row = (const u16 *)vdp1_front_framebuffer + y * vdp1width;
            const u8 *cc = ccwin;
            int wall = (wctl & 0x2a) == 0, wval = !((wctl & 0x80) == 0x80);
            if (!wall)
               VidsoftWindowLine(wctl, clip, i2, vdp2width, winline);
            /* the colour calc window: rectangles only (no line window), but its
               y range matters, so it is per line too when enabled */
            if ((vdp2_regs->WCTLD >> 8) & 0x0a)
            {
               VidsoftWindowLine(vdp2_regs->WCTLD >> 8, colorcalcwindow, i2, vdp2width, ccline);
               cc = ccline;
            }
            if (wall && !wval && !sprite_window_enabled)
            {
               output_y++;
               continue;
            }
            for (i = 0; i < vdp2width; i++)
            {
               x = xmode == 0 ? i : xmode == 1 ? i >> 1 : i << 1;
               pixel = row[x];
               if (pixel == 0 || (!sprite_window_enabled && !wall && !winline[i]))
                  continue;
               info.titan_shadow_type = 0;
               if (pixel & 0x8000 && colormode)
               {
                  u8 alpha = ratio_second ? colorcalctable[0] : 0x3F;
                  if (cc[i] && ccwin_on)
                  {
                     switch (SPCCCS) {
                     case 0: if (prioritytable[0] <= SPCCN) { alpha = colorcalctable[0]; if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80; } break;
                     case 1: if (prioritytable[0] == SPCCN) { alpha = colorcalctable[0]; if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80; } break;
                     case 2: if (prioritytable[0] >= SPCCN) { alpha = colorcalctable[0]; if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80; } break;
                     case 3: alpha = colorcalctable[0]; if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80; break;
                     }
                  }
                  /* 0x8000 is drawn for sprite types below 8, or below 2 with the sprite
                     window on */
                  if (pixel != 0x8000 || vdp1spritetype < (sprite_window_enabled ? 2 : 8))
                     VidsoftSpritePut(&sprite_line, prioritytable[0], i, output_y, SPRITE_POST(COLSAT2YAB16(alpha, pixel)), info.linescreen, &info, 1);
               }
               else
               {
                  spritepixelinfo_struct spi;
                  u8 alpha = 0x3F;
                  u32 dot;
                  const u16 raw = pixel;

                  Vdp1GetSpritePixelInfo(vdp1spritetype, &pixel, &spi);
                  /* with the ratios the second screen's, the dot carries its own whether or not it
                     takes part in colour calculation itself */
                  if (ratio_second)
                     alpha = colorcalctable[spi.colorcalc];
                  if (spi.normalshadow)
                  {
                     if (!shadow_any)
                        continue;
                     info.titan_shadow_type = TITAN_NORMAL_SHADOW;
                     VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, COLSAT2YAB16(0x3f, 0), info.linescreen, &info, 0);
                     continue;
                  }
                  dot = Vdp2ColorRamGetColor(vdp1coloroffset + pixel, color_ram);
                  if (cc[i] && ccwin_on)
                  {
                     int transparent = 0;
                     switch (SPCCCS) {
                     case 0: if (prioritytable[spi.priority] <= SPCCN) transparent = 1; break;
                     case 1: if (prioritytable[spi.priority] == SPCCN) transparent = 1; break;
                     case 2: if (prioritytable[spi.priority] >= SPCCN) transparent = 1; break;
                     case 3: if (dot & 0x80000000) transparent = 1; break;
                     }
                     if (vdp2_regs->CCCTL & 0x200) {
                        alpha = colorcalctable[spi.colorcalc];
                        if (transparent) alpha |= 0x80;
                     }
                     else if (transparent) {
                        alpha = colorcalctable[spi.colorcalc];
                        if (vdp2_regs->CCCTL & 0x100) alpha |= 0x80;
                     }
                  }
                  if (spi.msbshadow)
                  {
                     /* the top bit is the sprite window's where that is on, and no shadow; alone,
                        it leaves the dot transparent */
                     if (sprite_window_enabled)
                     {
                        spr_window_mask[(y*vdp2width) + x] = 1;
                        if (!(raw & 0x7FFF))
                           continue;
                     }
                     /* the top bit alone: a transparent shadow, where TPSDSL has those */
                     else if (!(raw & 0x7FFF))
                     {
                        info.titan_shadow_type = TITAN_NORMAL_SHADOW;
                        if (shadow_tp)
                           VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, COLSAT2YAB16(0x3f, 0), info.linescreen, &info, 0);
                        continue;
                     }
                     else
                     {
                        info.titan_shadow_type = TITAN_MSB_SHADOW;
                        self_shadow = 1;
                     }
                  }
                  if (sprite_window_enabled && !(wall ? wval : winline[i]))
                     continue;
                  VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, SPRITE_POST(COLSAT2YAB32(alpha, dot)), info.linescreen, &info, 0);
               }
            }
            /* (after the line's dots: its first dot is what resets the mark) */
            if (self_shadow && sprite_line)
               TitanSetSpriteLineShadow(output_y);
            self_shadow = 0;
            output_y++;
            continue;
         }

         for (i = 0; i < vdp2width; i++)
         {

            info.titan_shadow_type = 0;

            // See if screen position is clipped, if it isn't, continue
            if (!(vdp2_regs->SPCTL & 0x10))
            {
               if (!TestBothWindow(wctl, clip, i, i2))
               {
                  continue;
               }
            }

            if (vdp1_regs->TVMR & 2) {
               x = (touint(p.Xst + i * p.deltaX + i2 * p.deltaXst)) & (vdp1width - 1);
               y = (touint(p.Yst + i * p.deltaY + i2 * p.deltaYst)) & (vdp1height - 1);
            }
            else
            {
               if (vdp1width == 1024 && vdp2_x_hires)
               {
                  //hi res vdp1 and hi res vdp2
                  //pixels 1:1
                  x = (int)framebuffer_readout_pos;
                  framebuffer_readout_pos += 1;
               }
               else if (vdp1width == 512 && vdp2_x_hires)
               {
                  //low res vdp1,hi res vdp2
                  //vdp1 pixel doubling
                  x = (int)framebuffer_readout_pos;
                  framebuffer_readout_pos += .5;
               }
               else if (vdp1width == 1024 && (!vdp2_x_hires))
               {
                  //hi res vdp1, low res vdp2
                  //the vdp1 framebuffer is read out at half-res
                  x = (int)framebuffer_readout_pos;
                  framebuffer_readout_pos += 2;
               }
               else
                  x = i;
            }

            if (vdp1pixelsize == 2)
            {
               // 16-bit pixel size
               pixel = ((u16 *)vdp1_front_framebuffer)[(y * vdp1width) + x];

               if (pixel == 0)
                  ;
               else if (pixel & 0x8000 && colormode)
               {
                  // 16 BPP               
                  u8 alpha = ratio_second ? colorcalctable[0] : 0x3F;
                  if (TestBothWindow(vdp2_regs->WCTLD >> 8, colorcalcwindow, i, i2) && (vdp2_regs->CCCTL & 0x40))
                  {
                     switch (SPCCCS) {
                     case 0:
                        if (prioritytable[0] <= SPCCN)
                        {
                           alpha = colorcalctable[0];
                           if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80;
                        }
                        break;
                     case 1:
                        if (prioritytable[0] == SPCCN)
                        {
                           alpha = colorcalctable[0];
                           if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80;
                        }
                        break;
                     case 2:
                        if (prioritytable[0] >= SPCCN)
                        {
                           alpha = colorcalctable[0];
                           if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80;
                        }
                        break;
                     case 3:
                        alpha = colorcalctable[0];
                        if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80;
                        break;
                     }
                  }

                  // if pixel is 0x8000, only draw pixel if sprite window
                  // is disabled/sprite type 2-7. sprite types 0 and 1 are
                  // -always- drawn and sprite types 8-F are always
                  // transparent.
                  if (pixel != 0x8000 || vdp1spritetype < 2 || (vdp1spritetype < 8 && !(vdp2_regs->SPCTL & 0x10)))
                     VidsoftSpritePut(&sprite_line, prioritytable[0], i, output_y, SPRITE_POST(COLSAT2YAB16(alpha, pixel)), info.linescreen, &info, 1);
               }
               else
               {
                  // Color bank
                  spritepixelinfo_struct spi;
                  u8 alpha = 0x3F;
                  u32 dot;
                  const u16 raw = pixel;

                  Vdp1GetSpritePixelInfo(vdp1spritetype, &pixel, &spi);
                  /* with the ratios the second screen's, the dot carries its own whether or not it
                     takes part in colour calculation itself */
                  if (ratio_second)
                     alpha = colorcalctable[spi.colorcalc];
                  if (spi.normalshadow)
                  {
                     if (!shadow_any)
                        continue;
                     info.titan_shadow_type = TITAN_NORMAL_SHADOW;
                     VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, COLSAT2YAB16(0x3f, 0), info.linescreen, &info, 0);
                     continue;
                  }

                  dot = Vdp2ColorRamGetColor(vdp1coloroffset + pixel,color_ram);

                  if (TestBothWindow(vdp2_regs->WCTLD >> 8, colorcalcwindow, i, i2) && (vdp2_regs->CCCTL & 0x40))
                  {
                     int transparent = 0;

                     /* Sprite color calculation */
                     switch (SPCCCS) {
                     case 0:
                        if (prioritytable[spi.priority] <= SPCCN)
                           transparent = 1;
                        break;
                     case 1:
                        if (prioritytable[spi.priority] == SPCCN)
                           transparent = 1;
                        break;
                     case 2:
                        if (prioritytable[spi.priority] >= SPCCN)
                           transparent = 1;
                        break;
                     case 3:
                        if (dot & 0x80000000)
                           transparent = 1;
                        break;
                     }

                     if (vdp2_regs->CCCTL & 0x200) {
                        /* "bottom" mode, the alpha channel will be used by another layer,
                        so we set it regardless of whether sprites are transparent or not.
                        The highest priority bit is only set if the sprite is transparent
                        (in this case, it's the alpha channel of the lower priority layer
                        that will be used. */
                        alpha = colorcalctable[spi.colorcalc];
                        if (transparent) alpha |= 0x80;
                     }
                     else if (transparent) {
                        alpha = colorcalctable[spi.colorcalc];
                        if (vdp2_regs->CCCTL & 0x100) alpha |= 0x80;
                     }
                  }
                  if (spi.msbshadow)
                  {
                     /* the top bit is the sprite window's where that is on, and no shadow; alone,
                        it leaves the dot transparent */
                     if (sprite_window_enabled)
                     {
                        spr_window_mask[(y*vdp2width) + x] = 1;
                        if (!(raw & 0x7FFF))
                           continue;
                     }
                     /* the top bit alone: a transparent shadow, where TPSDSL has those */
                     else if (!(raw & 0x7FFF))
                     {
                        info.titan_shadow_type = TITAN_NORMAL_SHADOW;
                        if (shadow_tp)
                           VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, COLSAT2YAB16(0x3f, 0), info.linescreen, &info, 0);
                        continue;
                     }
                     else
                     {
                        info.titan_shadow_type = TITAN_MSB_SHADOW;
                        self_shadow = 1;
                     }
                  }

                  if ((sprite_window_enabled))
                  {
                     if (!TestBothWindow(wctl, clip, i, i2))
                     {
                        continue;
                     }
                  }

                  VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, SPRITE_POST(COLSAT2YAB32(alpha, dot)), info.linescreen, &info, 0);
               }
            }
            else
            {
               // 8-bit pixel size
               pixel = vdp1_front_framebuffer[(y * vdp1width) + x];

               if (pixel != 0)
               {
                  // Color bank(fix me)
                  spritepixelinfo_struct spi;
                  u8 alpha = 0x3F;
                  u32 dot;

                  Vdp1GetSpritePixelInfo(vdp1spritetype, &pixel, &spi);
                  /* with the ratios the second screen's, the dot carries its own whether or not it
                     takes part in colour calculation itself */
                  if (ratio_second)
                     alpha = colorcalctable[spi.colorcalc];
                  if (spi.normalshadow)
                  {
                     if (!shadow_any)
                        continue;
                     info.titan_shadow_type = TITAN_NORMAL_SHADOW;
                     VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, COLSAT2YAB16(0x3f, 0), info.linescreen, &info, 0);
                     continue;
                  }

                  dot = Vdp2ColorRamGetColor(vdp1coloroffset + pixel, color_ram);

                  if (TestBothWindow(vdp2_regs->WCTLD >> 8, colorcalcwindow, i, i2) && (vdp2_regs->CCCTL & 0x40))
                  {
                     int transparent = 0;

                     /* Sprite color calculation */
                     switch (SPCCCS) {
                     case 0:
                        if (prioritytable[spi.priority] <= SPCCN)
                           transparent = 1;
                        break;
                     case 1:
                        if (prioritytable[spi.priority] == SPCCN)
                           transparent = 1;
                        break;
                     case 2:
                        if (prioritytable[spi.priority] >= SPCCN)
                           transparent = 1;
                        break;
                     case 3:
                        if (dot & 0x80000000)
                           transparent = 1;
                        break;
                     }

                     if (vdp2_regs->CCCTL & 0x200) {
                        /* "bottom" mode, the alpha channel will be used by another layer,
                        so we set it regardless of whether sprites are transparent or not.
                        The highest priority bit is only set if the sprite is transparent
                        (in this case, it's the alpha channel of the lower priority layer
                        that will be used. */
                        alpha = colorcalctable[spi.colorcalc];
                        if (transparent) alpha |= 0x80;
                     }
                     else if (transparent) {
                        alpha = colorcalctable[spi.colorcalc];
                        if (vdp2_regs->CCCTL & 0x100) alpha |= 0x80;
                     }
                  }

                  VidsoftSpritePut(&sprite_line, prioritytable[spi.priority], i, output_y, SPRITE_POST(COLSAT2YAB32(alpha, dot)), info.linescreen, &info, 0);
               }
            }
         }

         if (self_shadow && sprite_line)
            TitanSetSpriteLineShadow(output_y);
         self_shadow = 0;
         output_y++;
      }
   }
}
#undef SPRITE_POST

void VidsoftDrawSprite(Vdp2 * vdp2_regs, u8 * spr_window_mask, u8* vdp1_front_framebuffer, u8 * vdp2_ram, Vdp1* vdp1_regs, Vdp2* vdp2_lines, u8*color_ram)
{
   int y0 = -1, y1, last;
   /* in band order, once a frame before the bands */
   if ((vdp2_regs->SPCTL & 0x10) && vidsoft_band_y0 < 0)
      memset(spr_window_mask, 0, 704 * 512);
   if (vidsoft_band_y0 < 0 && VidsoftBandTest() <= 0)
   {
      VidsoftDrawSpriteBand(vdp2_regs, spr_window_mask, vdp1_front_framebuffer, vdp2_ram, vdp1_regs, vdp2_lines, color_ram, 0, INT_MAX);
      return;
   }
   while (VidsoftNextBand(vdp2height, &y0, &y1, &last))
      VidsoftDrawSpriteBand(vdp2_regs, spr_window_mask, vdp1_front_framebuffer, vdp2_ram, vdp1_regs, vdp2_lines, color_ram, y0, y1);
}
