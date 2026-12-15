/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The VDP2 check's runner: Yabanjin's VDP2 renderer (vidsoft.c, titan.c) on the PC, linked with the objects of
   a build of the core (build.sh). One field per state, drawn as the core draws it: the
   registers and RAM set, VIDSoftVdp2DrawStart, DrawScreens, DrawEnd.

   yab [-t N] [-time N] OUTDIR STATE...   OUTDIR/<name>.yab per state (state.h's v2o, 5 bits a
                                          channel: the core's 16-bit picture is RGB565 with
                                          green's low bit 0; its 32-bit one is cut to 5 bits)
   yab -convert RAW OUT.v2s               a capture (capture.patch's .raw) as a state
   yab -rawpic OUT RAWPIC.v2o             a capture's .out as a v2o

   -t N: the render threads, as the core's Number of Threads (0: none, the default);
   band workers by YAB_BAND_WORKERS, bands on one thread by YAB_BAND_TEST and YAB_BAND_MAJOR, as
   in the core. -time N: each state drawn N times after two warm-ups, the median and the least
   time printed in ns, then the instructions one draw executes (0 where the kernel gives no counter) (no pictures written unless OUTDIR is not "-"). The layer-line reuse is off
   (every state is drawn whole) unless YAB_LNKEEP is set. YABFUZZ_FLAT=1: a state's per-line
   registers are left out, as the references draw it. */
#define _GNU_SOURCE
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <linux/perf_event.h>
#include "vdp2.h"
#include "vdp1.h"
#include "vidsoft.h"
#include "yabause.h"
#include "threads.h"
#include "titan/titan.h"
#include "state.h"

extern pixel_t *dispbuffer;
extern int vdp2width, vdp2height, vdp2_interlace;
extern u8 *vdp1frontframebuffer;
extern u8 vdp2_vram_changed, vdp2_cram_changed;
void yabfuzz_vdp1_mode(const Vdp1 *regs);
void yabfuzz_vdp1_info(int *w, int *h, int *pixelsize);
int VIDSoftInit(void);
void VIDSoftVdp2DrawStart(void);
void VIDSoftVdp2ResolutionAtStart(void) __attribute__((weak));
void VIDSoftVdp2SetResolution(u16 TVMD);
void VIDSoftVdp2DrawScreens(void);
void VIDSoftVdp2DrawEnd(void);
/* the render threads' setters: one in a checkout without layer threads, two before (weak, so
   either links) */
void VIDSoftSetThreads(int on) __attribute__((weak));
void VIDSoftSetNumLayerThreads(int num) __attribute__((weak));
void VIDSoftSetNumPriorityThreads(int num) __attribute__((weak));
static void set_render_threads(int n)
{
   if (VIDSoftSetThreads) VIDSoftSetThreads(n > 0);
   if (VIDSoftSetNumLayerThreads) VIDSoftSetNumLayerThreads(n);
   if (VIDSoftSetNumPriorityThreads) VIDSoftSetNumPriorityThreads(n);
}
void VIDSoftSetVdp1ThreadEnable(int b);

/* the core's frontend side */
void YuiSwapBuffers(void) {}
void YuiErrorMsg(const char *s) { fprintf(stderr, "%s\n", s); }
/* the frontend's core lists and CD stand-in, which nothing here reaches */
void *CDCoreList[1], *M68KCoreList[1], *PERCoreList[1], *SH2CoreList[1], *SNDCoreList[1], *VIDCoreList[1];
char DummyCD[256];
/* the libretro port's side, which a checkout after Yabanjin's core-list removal keeps in libretro.c
   (left out of the link): weak, so a checkout that still has them elsewhere keeps its own */
__attribute__((weak)) int YuiInputInit(void) { return 0; }
__attribute__((weak)) void YuiInputDeInit(void) {}
__attribute__((weak)) int YuiAudioInit(void) { return 0; }
__attribute__((weak)) void YuiAudioDeInit(void) {}
__attribute__((weak)) int YuiAudioChangeVideoFormat(int vertfreq) { (void)vertfreq; return 0; }
__attribute__((weak)) u32 YuiAudioSpace(void) { return 0; }
__attribute__((weak)) void YuiAudioUpdate(u32 *l, u32 *r, u32 n) { (void)l; (void)r; (void)n; }
__attribute__((weak)) void YuiLogDebug(const char *line) { (void)line; }
__attribute__((weak)) char ISOCD[256];

static int slot_of[V2S_NREG];   /* u16 index in Vdp2 of each register, -1 if none */

static void slots_init(void)
{
   Vdp2 tmp, *save = Vdp2Regs;
   int a, i;
   Vdp2Regs = &tmp;
   for (a = 0; a < V2S_NREG; a++)
   {
      memset(&tmp, 0, sizeof(tmp));
      Vdp2WriteWord(a * 2, 0xFFFF);
      slot_of[a] = -1;
      for (i = 0; i < (int)(sizeof(tmp) / 2); i++)
         if (((u16 *)&tmp)[i])
            slot_of[a] = i;
   }
   slot_of[0x004 / 2] = offsetof(Vdp2, TVSTAT) / 2;
   slot_of[0x008 / 2] = offsetof(Vdp2, HCNT) / 2;
   slot_of[0x00A / 2] = offsetof(Vdp2, VCNT) / 2;
   Vdp2Regs = save;
}

static void words_to_regs(Vdp2 *r, const u16 *w)
{
   int a;
   for (a = 0; a < V2S_NREG; a++)
      if (slot_of[a] >= 0)
         ((u16 *)r)[slot_of[a]] = w[a];
}

static void regs_to_words(u16 *w, const Vdp2 *r)
{
   int a;
   for (a = 0; a < V2S_NREG; a++)
      w[a] = slot_of[a] >= 0 ? ((const u16 *)r)[slot_of[a]] : 0;
}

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

/* the framebuffer between the bus's order and the renderer's: 16-bit pixels as host words;
   8-bit pixels as they are, but the rotated 512x512 one, whose rows 256-511 the bus has
   beside rows 0-255 (in the second half of each 1024-byte row) */
static void fb_from_bus(u8 *dst, const u8 *src, int w, int h, int pixelsize)
{
   int i, y;
   if (pixelsize == 2)
      for (i = 0; i < 0x20000; i++)
         ((u16 *)dst)[i] = (u16)(src[i * 2] << 8 | src[i * 2 + 1]);
   else if (w == 512 && h == 512)
      for (y = 0; y < 512; y++)
         memcpy(dst + y * 512, src + (y & 255) * 1024 + (y & 256 ? 512 : 0), 512);
   else
      memcpy(dst, src, 0x40000);
}

static void fb_to_bus(u8 *dst, const u8 *src, int w, int h, int pixelsize)
{
   int i, y;
   if (pixelsize == 2)
      for (i = 0; i < 0x20000; i++)
      {
         dst[i * 2] = ((const u16 *)src)[i] >> 8;
         dst[i * 2 + 1] = ((const u16 *)src)[i] & 0xFF;
      }
   else if (w == 512 && h == 512)
      for (y = 0; y < 512; y++)
         memcpy(dst + (y & 255) * 1024 + (y & 256 ? 512 : 0), src + y * 512, 512);
   else
      memcpy(dst, src, 0x40000);
}

static int convert(const char *raw, const char *out)
{
   size_t n;
   u8 *p = slurp(raw, &n), *q;
   u32 *hdr = (u32 *)p;
   struct v2s *s = calloc(1, sizeof(*s));
   struct v2s_lines *l = calloc(1, sizeof(*l));
   Vdp2 *regs, *lines;
   struct CellScrollData *cells;
   Vdp1 v1 = { 0 };
   int i, w, h, ps;
   FILE *f;

   if (hdr[0] != 0x52433256 || hdr[1] != sizeof(Vdp2) || hdr[14] != sizeof(struct CellScrollData))
   {
      fprintf(stderr, "%s: not a capture of this core\n", raw);
      return 1;
   }
   q = p + 64;
   regs = (Vdp2 *)q; q += sizeof(Vdp2);
   lines = (Vdp2 *)q; q += sizeof(Vdp2) * 270;
   cells = (struct CellScrollData *)q; q += sizeof(struct CellScrollData) * 270;
   s->magic = V2S_MAGIC;
   s->flags = V2S_LINES | (hdr[9] ? V2S_PAL : 0) | (hdr[10] ? V2S_ODD : 0);
   s->tvmr = hdr[2];
   s->fbcr = hdr[3];
   regs_to_words(s->regs, regs);
   s->regs[0x004 / 2] = (hdr[10] ? 2 : 0) | (hdr[9] ? 1 : 0);
   memcpy(s->vram, q, 0x80000); q += 0x80000;
   for (i = 0; i < 0x800; i++)
   {
      s->cram[i * 2] = ((u16 *)q)[i] >> 8;
      s->cram[i * 2 + 1] = ((u16 *)q)[i] & 0xFF;
   }
   q += 0x1000;
   v1.TVMR = hdr[2]; v1.FBCR = hdr[3];
   yabfuzz_vdp1_mode(&v1);
   yabfuzz_vdp1_info(&w, &h, &ps);
   if (w != (int)hdr[4] || h != (int)hdr[5] || ps != (int)hdr[6])
      fprintf(stderr, "%s: framebuffer drawn as %ux%u/%u, TVMR %04x says %dx%d/%d\n", raw, hdr[4], hdr[5], hdr[6], hdr[2], w, h, ps);
   fb_to_bus(s->fb, q, hdr[4], hdr[5], hdr[6]);
   for (i = 0; i < 270; i++)
   {
      regs_to_words(l->regs[i], &lines[i]);
      l->cells[i][0] = cells[i].data[0];
      l->cells[i][1] = cells[i].data[1];
   }
   if (!(f = fopen(out, "wb"))) { perror(out); return 1; }
   fwrite(s, sizeof(*s), 1, f);
   fwrite(l, sizeof(*l), 1, f);
   fclose(f);
   return 0;
}

static void pic_write(const char *path, const pixel_t *px, int w, int h, int interlace, int odd)
{
   struct v2o o = { V2O_MAGIC, w, h, 5 };
   u32 *out = calloc(w * h, 4);
   FILE *f;
   int x, y;
   for (y = 0; y < h; y++)
   {
      if (interlace && (y & 1) != odd)
         continue;
      for (x = 0; x < w; x++)
      {
         const pixel_t p = px[y * w + x];
#ifdef USE_16BPP
         out[y * w + x] = (u32)(p >> 11) << 19 | (u32)((p >> 6) & 0x1F) << 11 | (u32)(p & 0x1F) << 3;
#else
         out[y * w + x] = p & 0xF8F8F8;
#endif
      }
   }
   if (!(f = fopen(path, "wb"))) { perror(path); exit(1); }
   fwrite(&o, sizeof(o), 1, f);
   fwrite(out, 4, w * h, f);
   fclose(f);
   free(out);
}

/* A captured RGB565 picture, every line, as a v2o */
static void pic_write16(const char *path, const u16 *px, int w, int h)
{
   struct v2o o = { V2O_MAGIC, w, h, 5 };
   u32 *out = calloc(w * h, 4);
   FILE *f;
   int i;
   for (i = 0; i < w * h; i++)
      out[i] = (u32)(px[i] >> 11) << 19 | (u32)((px[i] >> 6) & 0x1F) << 11 | (u32)(px[i] & 0x1F) << 3;
   if (!(f = fopen(path, "wb"))) { perror(path); exit(1); }
   fwrite(&o, sizeof(o), 1, f);
   fwrite(out, 4, w * h, f);
   fclose(f);
   free(out);
}

static int rawpic(const char *raw, const char *out)
{
   size_t n;
   u32 *hdr = slurp(raw, &n);
   if (hdr[0] != 0x4F433256 || hdr[3] != 2) { fprintf(stderr, "%s: not a captured picture\n", raw); return 1; }
   /* every line: the capture's other field is the frame before's */
   pic_write16(out, (const u16 *)(hdr + 4), hdr[1], hdr[2]);
   return 0;
}

/* -seq: the states are fields drawn one after the other with the layer-line reuse told of each
   (VidsoftKeepFrame), as the core draws them; a state whose RAM is the last one's leaves it
   unwritten (seq_same), so that only its registers changed */
static int seq, seq_same;
void VidsoftKeepFrame(void);
void VidsoftKeepFrameEnd(void);

static void load(const struct v2s *s, const struct v2s_lines *l)
{
   Vdp1 v1 = { 0 };
   int i, w, h, ps;

   words_to_regs(Vdp2Regs, s->regs);
   Vdp2Regs->TVSTAT = (s->flags & V2S_ODD ? 2 : 0) | (s->flags & V2S_PAL ? 1 : 0);
   for (i = 0; i < 270; i++)
   {
      u32 a;
      if (l)
      {
         words_to_regs(&Vdp2Lines[i], l->regs[i]);
         cell_scroll_data[i].data[0] = l->cells[i][0];
         cell_scroll_data[i].data[1] = l->cells[i][1];
         continue;
      }
      Vdp2Lines[i] = *Vdp2Regs;
      a = (Vdp2Regs->VCSTA.all & 0x7FFFE) << 1;
      cell_scroll_data[i].data[0] = (u32)s->vram[a & 0x7FFFF] << 24 | s->vram[(a + 1) & 0x7FFFF] << 16 | s->vram[(a + 2) & 0x7FFFF] << 8 | s->vram[(a + 3) & 0x7FFFF];
      cell_scroll_data[i].data[1] = (u32)s->vram[(a + 4) & 0x7FFFF] << 24 | s->vram[(a + 5) & 0x7FFFF] << 16 | s->vram[(a + 6) & 0x7FFFF] << 8 | s->vram[(a + 7) & 0x7FFFF];
   }
   yabsys.IsPal = (s->flags & V2S_PAL) != 0;
   yabsys.VBlankLineCount = 225 + (Vdp2Regs->TVMD & 0x30);
   Vdp2Internal.ColorMode = (Vdp2Regs->RAMCTL >> 12) & 3;
   vdp2_is_odd_frame = (s->flags & V2S_ODD) != 0;
   if (seq_same)
      return;
   memcpy(Vdp2Ram, s->vram, 0x80000);
   for (i = 0; i < 0x800; i++)
      ((u16 *)Vdp2ColorRam)[i] = (u16)(s->cram[i * 2] << 8 | s->cram[i * 2 + 1]);
   VDP2_RAM_MARK_ALL();
   memset(vdp2_cram_vchg, 0xFF, sizeof(vdp2_cram_vchg));
   vdp2_vram_changed = 1;
   vdp2_cram_changed = 3;
   v1.TVMR = s->tvmr;
   v1.FBCR = s->fbcr;
   yabfuzz_vdp1_mode(&v1);
   yabfuzz_vdp1_info(&w, &h, &ps);
   Vdp1Regs->TVMR = s->tvmr;
   Vdp1Regs->FBCR = s->fbcr | 2;   /* manual change: the field's end swaps nothing */
   fb_from_bus(vdp1frontframebuffer, s->fb, w, h, ps);
}

static void draw(void)
{
   /* the picture's size as a field after the first at this resolution has it (the core drew the
      back screen before it set the size); YABFUZZ_NORES=1 leaves the first field as the core has it */
   if (!getenv("YABFUZZ_NORES"))
      VIDSoftVdp2SetResolution(Vdp2Regs->TVMD);
   else if (VIDSoftVdp2ResolutionAtStart)
      VIDSoftVdp2ResolutionAtStart();   /* as the core calls it ahead of the draw start, where it has it */
   vdp2_frame_number++;
   VIDSoftVdp2DrawStart();
   if (seq)
      VidsoftKeepFrame();
   VIDSoftVdp2DrawScreens();
   VIDSoftVdp2DrawEnd();
   if (seq)
      VidsoftKeepFrameEnd();
}

static int cmp_u64(const void *a, const void *b)
{
   const u64 x = *(const u64 *)a, y = *(const u64 *)b;
   return x < y ? -1 : x > y;
}

/* The user-mode instructions this thread executes, by the kernel's counter: a measure of work
   that does not move with where the code lies. -1 where the counter can't be had. */
static int icount_fd = -1;

static void icount_open(void)
{
   struct perf_event_attr pe;
   memset(&pe, 0, sizeof(pe));
   pe.type = PERF_TYPE_HARDWARE;
   pe.size = sizeof(pe);
   pe.config = PERF_COUNT_HW_INSTRUCTIONS;
   pe.exclude_kernel = 1;
   pe.exclude_hv = 1;
   icount_fd = (int)syscall(SYS_perf_event_open, &pe, 0, -1, -1, 0);
}

static u64 icount_read(void)
{
   u64 v = 0;
   if (icount_fd < 0 || read(icount_fd, &v, sizeof(v)) != sizeof(v))
      return 0;
   return v;
}

int main(int argc, char **argv)
{
   int threads = 0, ntime = 0, i = 1;
   const char *outdir;

   if (!getenv("YAB_LNKEEP"))
      setenv("YAB_LNKEEP", "0", 1);
   icount_open();
   if (Vdp2Init() || Vdp1Init()) return 1;
   Vdp1External.disptoggle = 1;
   slots_init();
   if (argc == 4 && !strcmp(argv[1], "-rawpic"))
      return rawpic(argv[3], argv[2]);
   if (argc > 1 && !strcmp(argv[1], "-t") && argc > 3) { threads = atoi(argv[2]); i = 3; }
   if (argc > i && !strcmp(argv[i], "-time") && argc > i + 2) { ntime = atoi(argv[i + 1]); i += 2; }
   if (argc > i && !strcmp(argv[i], "-seq")) { seq = 1; i++; }
   yabsys.UseThreads = threads > 0;
   yabsys.NumThreads = threads;
#ifdef YAB_VIDCORE
   VIDCore = &VIDSoft;   /* a checkout with the renderer table (before Yabanjin f5612272) */
#endif
   if (VIDSoftInit()) return 1;
   VIDSoftSetVdp1ThreadEnable(0);
   set_render_threads(threads);
   if (argc == 4 && !strcmp(argv[1], "-convert"))
      return convert(argv[2], argv[3]);
   if (argc < i + 2)
   {
      fprintf(stderr, "yab [-t N] [-time N | -seq] OUTDIR STATE... | -convert RAW OUT | -rawpic OUT RAWPIC\n");
      return 2;
   }
   outdir = argv[i++];
   for (; i < argc; i++)
   {
      size_t n;
      struct v2s *s = slurp(argv[i], &n);
      const struct v2s_lines *l = (s->flags & V2S_LINES) && n >= sizeof(*s) + sizeof(*l) ? (const struct v2s_lines *)(s + 1) : NULL;
      const char *base = strrchr(argv[i], '/');
      char path[1024];

      if (n < sizeof(*s) || s->magic != V2S_MAGIC) { fprintf(stderr, "%s: not a state\n", argv[i]); return 1; }
      if (getenv("YABFUZZ_FLAT")) l = NULL;
      base = base ? base + 1 : argv[i];
      if (seq)
      {
         /* each field drawn; the last one's picture, and the instructions its draw took */
         static u8 last_vram[0x80000], last_cram[0x1000];
         static int have;
         u64 c0;
         seq_same = have && !memcmp(last_vram, s->vram, 0x80000) && !memcmp(last_cram, s->cram, 0x1000);
         memcpy(last_vram, s->vram, 0x80000);
         memcpy(last_cram, s->cram, 0x1000);
         have = 1;
         load(s, l);
         c0 = icount_read();
         draw();
         if (i < argc - 1)
         {
            free(s);
            continue;
         }
         printf("%s\t%llu\n", base, (unsigned long long)(icount_fd < 0 ? 0 : icount_read() - c0));
      }
      else
      load(s, l);
      if (ntime)
      {
         u64 *t = malloc(sizeof(u64) * ntime);
         u64 ic = ~0ull;
         int k;
         for (k = -2; k < ntime; k++)
         {
            struct timespec a, b;
            /* everything is drawn again: the write notes as after a frame that changed it all */
            VDP2_RAM_MARK_ALL();
            vdp2_vram_changed = 1;
            if (k < 0)
            {
               /* the warm-up draws are counted: the least of the two (an interrupt's return adds a few) */
               const u64 c0 = icount_read();
               draw();
               if (icount_read() - c0 < ic)
                  ic = icount_read() - c0;
               continue;
            }
            clock_gettime(CLOCK_MONOTONIC, &a);
            draw();
            clock_gettime(CLOCK_MONOTONIC, &b);
            t[k] = (b.tv_sec - a.tv_sec) * 1000000000ull + b.tv_nsec - a.tv_nsec;
         }
         qsort(t, ntime, sizeof(u64), cmp_u64);
         printf("%s\t%llu\t%llu\t%llu\n", base, (unsigned long long)t[ntime / 2], (unsigned long long)t[0],
                (unsigned long long)(icount_fd < 0 ? 0 : ic));
         free(t);
      }
      else if (!seq)
         draw();
      if (strcmp(outdir, "-"))
      {
         snprintf(path, sizeof(path), "%s/%.*s.yab", outdir, (int)(strrchr(base, '.') ? strrchr(base, '.') - base : (long)strlen(base)), base);
         pic_write(path, dispbuffer, vdp2width, vdp2height, vdp2_interlace, vdp2_is_odd_frame);
      }
      free(s);
   }
   fflush(stdout);
   if (seq)
      exit(0);   /* (the reuse's counts are printed at exit) */
   _exit(0);
}
