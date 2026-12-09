/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The VDP1 check's runner: Yabanjin's VDP1 (vdp1.c's command list walk and the software
   renderer's drawing).

   yab OUTDIR STATE...   OUTDIR/<name>.yab per state (state.h's v1o)

   The state's registers and VRAM are set, the draw framebuffer filled from the state (no erase),
   and the list drawn at once on this thread (Vdp1DrawCommands). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "vdp2.h"
#include "vdp1.h"
#include "vidsoft.h"
#include "yabause.h"
#include "threads.h"
#include "state.h"

extern u8 *vdp1backframebuffer;
void yabfuzz_vdp1_mode(const Vdp1 *regs);
void yabfuzz_vdp1_info(int *w, int *h, int *pixelsize);
int VIDSoftInit(void);
void VIDSoftSetThreads(int on);
void VIDSoftSetVdp1ThreadEnable(int b);

/* the core's frontend side */
void YuiSwapBuffers(void) {}
void YuiErrorMsg(const char *s) { fprintf(stderr, "%s\n", s); }
void *CDCoreList[1], *M68KCoreList[1], *PERCoreList[1], *SH2CoreList[1], *SNDCoreList[1], *VIDCoreList[1];
char DummyCD[256];
/* the libretro port's side, in libretro.c, which stays out of the link */
__attribute__((weak)) int YuiInputInit(void) { return 0; }
__attribute__((weak)) void YuiInputDeInit(void) {}
__attribute__((weak)) int YuiAudioInit(void) { return 0; }
__attribute__((weak)) void YuiAudioDeInit(void) {}
__attribute__((weak)) int YuiAudioChangeVideoFormat(int vertfreq) { (void)vertfreq; return 0; }
__attribute__((weak)) u32 YuiAudioSpace(void) { return 0; }
__attribute__((weak)) void YuiAudioUpdate(u32 *l, u32 *r, u32 n) { (void)l; (void)r; (void)n; }
__attribute__((weak)) void YuiLogDebug(const char *line) { (void)line; }
__attribute__((weak)) char ISOCD[256];

static void *slurp(const char *path, size_t *n)
{
   FILE *f = fopen(path, "rb");
   void *p;
   if (!f) { perror(path); exit(1); }
   fseek(f, 0, SEEK_END);
   *n = ftell(f);
   fseek(f, 0, SEEK_SET);
   p = malloc(*n);
   if (fread(p, 1, *n, f) != *n) { perror(path); exit(1); }
   fclose(f);
   return p;
}

/* The framebuffer between the bus's layout (256 KB as the CPU addresses it) and the core's:
   16-bit pixels in host order; 8-bit pixels as they are (the rotated 512x512 one too: 512
   bytes a row on the bus) */
static void fb_from_bus(u8 *dst, const u8 *src, int w, int h, int pixelsize)
{
   int i;
   (void)w; (void)h;
   if (pixelsize == 2)
      for (i = 0; i < 0x20000; i++)
         ((u16 *)dst)[i] = (u16)(src[i * 2] << 8 | src[i * 2 + 1]);
   else
      memcpy(dst, src, 0x40000);
}

static void fb_to_bus(u8 *dst, const u8 *src, int w, int h, int pixelsize)
{
   int i;
   (void)w; (void)h;
   if (pixelsize == 2)
      for (i = 0; i < 0x20000; i++)
      {
         dst[i * 2] = ((const u16 *)src)[i] >> 8;
         dst[i * 2 + 1] = ((const u16 *)src)[i] & 0xFF;
      }
   else
      memcpy(dst, src, 0x40000);
}

int main(int argc, char **argv)
{
   const char *outdir, *prog = strrchr(argv[0], '/') ? strrchr(argv[0], '/') + 1 : argv[0];
   int i;

   if (Vdp2Init() || Vdp1Init()) return 1;
   Vdp1External.disptoggle = 1;
   yabsys.UseThreads = 0;
   yabsys.NumThreads = 0;
   if (VIDSoftInit()) return 1;
   VIDSoftSetVdp1ThreadEnable(0);
   VIDSoftSetThreads(0);
   if (argc < 3)
   {
      fprintf(stderr, "yab OUTDIR STATE...\n");
      return 2;
   }
   outdir = argv[1];
   for (i = 2; i < argc; i++)
   {
      size_t n;
      struct v1s *s = slurp(argv[i], &n);
      struct v1o *o = calloc(1, sizeof(*o));
      const char *base = strrchr(argv[i], '/');
      char path[1024];
      int w, h, ps;
      FILE *f;

      if (n < sizeof(*s) || s->magic != V1S_MAGIC) { fprintf(stderr, "%s: not a state\n", argv[i]); return 1; }
      base = base ? base + 1 : argv[i];
      memcpy(Vdp1Ram, s->vram, 0x80000);
      memset(Vdp1Regs, 0, sizeof(*Vdp1Regs));
      Vdp1Regs->TVMR = s->tvmr;
      Vdp1Regs->FBCR = s->fbcr;
      Vdp1Regs->PTMR = s->ptmr;
      Vdp1Regs->EWDR = s->ewdr;
      Vdp1Regs->EWLR = s->ewlr;
      Vdp1Regs->EWRR = s->ewrr;
      Vdp1Regs->localX = s->localx;
      Vdp1Regs->localY = s->localy;
      Vdp1Regs->systemclipX2 = s->sysclipx;
      Vdp1Regs->systemclipY2 = s->sysclipy;
      Vdp1Regs->userclipX1 = s->uclipx0;
      Vdp1Regs->userclipY1 = s->uclipy0;
      Vdp1Regs->userclipX2 = s->uclipx1;
      Vdp1Regs->userclipY2 = s->uclipy1;
      yabfuzz_vdp1_mode(Vdp1Regs);
      yabfuzz_vdp1_info(&w, &h, &ps);
      fb_from_bus(vdp1backframebuffer, s->fb, w, h, ps);
      Vdp1Regs->addr = 0;
      Vdp1DrawCommands(Vdp1Ram, Vdp1Regs, vdp1backframebuffer);
      o->magic = V1O_MAGIC;
      o->edsr = Vdp1Regs->EDSR;
      o->lopr = Vdp1Regs->LOPR;
      o->copr = (u16)(Vdp1Regs->addr >> 3);
      fb_to_bus(o->fb, vdp1backframebuffer, w, h, ps);
      snprintf(path, sizeof(path), "%s/%.*s.%s", outdir, (int)(strrchr(base, '.') ? strrchr(base, '.') - base : (long)strlen(base)), base, prog);
      f = fopen(path, "wb");
      if (!f || fwrite(o, sizeof(*o), 1, f) != 1) { perror(path); return 1; }
      fclose(f);
      free(o);
      free(s);
   }
   fflush(stdout);
   _exit(0);
}
