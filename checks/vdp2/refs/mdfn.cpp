/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The VDP2 check's reference: Mednafen 1.32.1's VDP2 (ss/vdp2_render.cpp, the renderer, and
   ss/vdp2.cpp, its line counters, window Y state and rotation parameters; GPL-2.0-or-later),
   both included from Mednafen's tree at build time, with VDP1's framebuffer readout
   (ss/vdp1.cpp's GetLine, lifted by build.sh ref into mdfn_getline.inc). Nothing of Mednafen is
   copied here.

   mdfn OUTDIR STATE...   OUTDIR/<name>.mdfn per state (state.h's v2o, 8 bits a channel)

   A state's registers, VRAM, colour RAM and framebuffer are set as the CPU would write them
   (the registers first: colour RAM's layout follows RAMCTL), then the VDP2's counters run two
   frames, or three to reach the state's field, and the last one's lines are kept. In colour
   RAM mode 0 only the first 1,024 words are written (a write there lands in both halves). */
#include <mednafen/mednafen.h>
#include <mednafen/state.h>
#include <algorithm>
#include <array>
using namespace Mednafen;
#include "ss.h"
#include "vdp1.h"
#include "vdp2.h"
#include "scu.h"
#include "smpc.h"
#include "vdp2_common.h"
#include "vdp2_render.h"
#include "state.h"

namespace MDFN_IEN_SS
{
uint32 ss_horrible_hacks;
event_list_entry events[SS_EVENT__COUNT];
void SS_SetEventNT(event_list_entry* e, const sscpu_timestamp_t next_timestamp) { }
void SS_RequestMLExit(void) { }
void SMPC_SetVBVS(sscpu_timestamp_t event_timestamp, bool vb_status, bool vsync_status) { }
void SMPC_LineHook(sscpu_timestamp_t event_timestamp, int32 out_line, int32 div, int32 coord_adj) { }
int32 SCU_SetHBVB(int32 pclocks, bool hblank_in, bool vblank_in) { return 0x7FFFFFFF; }
int32 SH7095_mem_timestamp;
unsigned wb_frame;
uint32 wb_cpu_reg(int, int) { return 0; }

namespace VDP1
{
enum { TVMR_8BPP = 0x1, TVMR_ROTATE = 0x2 };
static uint8 TVMR;
uint16 FB[2][0x20000];
static bool FBDrawWhich = true;   /* the displayed buffer is FB[0] */
void SetHBVB(const sscpu_timestamp_t event_timestamp, const bool new_hb_status, const bool new_vb_status) { }
#include "mdfn_getline.inc"
}
}

/* the renderer's queue to its thread is not used: lines are drawn as they are asked for */
#define VDP2REND_DrawLine VDP2REND_DrawLine_queued
#define VDP2REND_EndFrame VDP2REND_EndFrame_queued
#include "vdp2_render.cpp"
#undef VDP2REND_DrawLine
#undef VDP2REND_EndFrame

namespace MDFN_IEN_SS
{
static int fuzz_keep;                 /* lines of this frame are the picture's */
static uint32 fuzz_pic[512][704];
static int fuzz_field = -1, fuzz_last = -1, fuzz_frames;

void VDP2REND_EndFrame(void) { }
void VDP2REND_DrawLine(const int vdp2_line, const uint32 crt_line, const bool field)
{
 if(vdp2_line < 0)
  return;
 if(vdp2_line == 0)
  fuzz_frames++;
 /* one line of the surface is the target; the renderer centres a 320- or 640-dot line */
 espec->LineWidths[0] = 0;
 DrawLine(0, vdp2_line, field);
 fuzz_field = field;
 fuzz_last = vdp2_line;
 if(fuzz_keep)
 {
  const unsigned w = ((HRes & 0x1) ? 352 : 320) << ((HRes & 0x2) >> 1);
  const int32 tvdw = 352 << ((HRes & 0x2) >> 1);
  const int32 tvxo = std::max<int32>(0, (int32)(tvdw - w) >> 1);
  const unsigned row = (InterlaceMode == IM_DOUBLE) ? (vdp2_line << 1) | field : vdp2_line;
  memcpy(fuzz_pic[row], espec->surface->pixels + tvxo, w * sizeof(uint32));
 }
}
}

#include "vdp2.cpp"

namespace MDFN_IEN_SS
{
static void* slurp(const char* path, size_t* n)
{
 FILE* f = fopen(path, "rb");
 void* p;
 if(!f) { perror(path); exit(1); }
 fseek(f, 0, SEEK_END);
 *n = ftell(f);
 fseek(f, 0, SEEK_SET);
 p = malloc(*n);
 if(fread(p, 1, *n, f) != *n) { perror(path); exit(1); }
 fclose(f);
 return p;
}

static void put_reg(unsigned a, uint16 v)
{
 VDP2::RegsWrite(a, v);
 RegsWrite(a, v);
}

static void fuzz_load(const struct v2s* s)
{
 const bool pal = (s->flags & V2S_PAL) != 0;

 Reset(true);
 VDP2::PAL = pal;
 PAL = pal;
 VisibleLines = pal ? 288 : 240;
 /* the counters at the first line of a field; the window Y state as after reset */
 VDP2::VCounter = 0; VDP2::VPhase = 0; VDP2::HCounter = 0; VDP2::HPhase = 0;
 VDP2::InternalVB = false; VDP2::Odd = true;
 VDP2::Window[0].YIn = VDP2::Window[1].YIn = false;
 VDP2::Window[0].YEndMet = VDP2::Window[1].YEndMet = false;
 memset(VDP2::RotParams, 0, sizeof(VDP2::RotParams));
 for(unsigned a = 0; a < V2S_NREG; a++)
  if(a != 0x004 / 2 && a != 0x008 / 2 && a != 0x00A / 2)
   put_reg(a << 1, s->regs[a]);
 for(unsigned i = 0; i < 0x40000; i++)
 {
  const uint16 v = (s->vram[i * 2] << 8) | s->vram[i * 2 + 1];
  VDP2::VRAM[i] = v;
  MemW<uint16>(i << 1, v);
 }
 const unsigned ncram = (((s->regs[0x00E / 2] >> 12) & 3) == 0) ? 0x400 : 0x800;
 for(unsigned i = 0; i < ncram; i++)
  MemW<uint16>(0x100000 + (i << 1), (s->cram[i * 2] << 8) | s->cram[i * 2 + 1]);
 VDP1::TVMR = s->tvmr & 0xF;
 for(unsigned i = 0; i < 0x20000; i++)
  VDP1::FB[0][i] = (s->fb[i * 2] << 8) | s->fb[i * 2 + 1];
}

static void fuzz_run(const struct v2s* s)
{
 const bool odd = (s->flags & V2S_ODD) != 0;
 const unsigned lines = VDP2::VTimings[(s->flags & V2S_PAL) != 0][(s->regs[0] >> 4) & 3][0];
 int32 n = 0;
 unsigned guard = 0;

 memset(fuzz_pic, 0, sizeof(fuzz_pic));
 fuzz_frames = 0;
 fuzz_keep = 0;
 fuzz_last = -1;
 /* one frame to settle what a frame leaves the next (the window Y state, the field), then the
    first one whose field is the state's */
 for(;;)
 {
  n = VDP2::AddHCounter(0, n);
  if(++guard > 4000000) { fprintf(stderr, "mdfn: no frame\n"); exit(1); }
  if(!fuzz_keep && fuzz_frames >= 1 && fuzz_last == (int)lines - 1)
  {
   /* Odd changes at the VSYNC to come, and a frame's lines go to the rows of !Odd: the next
      frame is the state's field (V2S_ODD: rows 1, 3, 5...) when Odd is that now */
   fuzz_last = -1;
   if(!((s->regs[0] >> 6) & 3) || VDP2::Odd == odd)
   {
    fuzz_keep = 1;
    continue;
   }
  }
  if(fuzz_keep && fuzz_last == (int)lines - 1)
   break;
 }
}
}

using namespace MDFN_IEN_SS;

/* the two SH-2s vdp2.cpp names for a per-game hack that is off here: storage under their symbol,
   never constructed or used */
char fuzz_cpu_storage[8 << 20] __asm__("_ZN11MDFN_IEN_SS3CPUE");

int main(int argc, char** argv)
{
 static uint32 surfpix[704 * 2];
 static int32 linewidths[1024];
 static EmulateSpecStruct es;
 MDFN_Surface* surf = (MDFN_Surface*)calloc(1, sizeof(MDFN_Surface));

 if(argc < 3) { fprintf(stderr, "mdfn OUTDIR STATE...\n"); return 2; }
 surf->pixels = surfpix;
 surf->pitchinpix = 704;
 surf->format.opp = 4;
 surf->format.colorspace = MDFN_COLORSPACE_RGB;
 surf->format.Rshift = 16; surf->format.Gshift = 8; surf->format.Bshift = 0; surf->format.Ashift = 24;
 es.surface = surf;
 es.LineWidths = linewidths;
 espec = &es;
 UserLayerEnableMask = ~0U;
 CorrectAspect = false;
 ShowHOverscan = true;
 DoHBlend = false;
 LineVisFirst = 0;
 LineVisLast = 239;
 Clock28M = false;

 for(int i = 2; i < argc; i++)
 {
  size_t n;
  struct v2s* s = (struct v2s*)slurp(argv[i], &n);
  const char* base = strrchr(argv[i], '/');
  char path[1024];
  struct v2o o;
  FILE* f;

  if(n < sizeof(*s) || s->magic != V2S_MAGIC) { fprintf(stderr, "%s: not a state\n", argv[i]); return 1; }
  base = base ? base + 1 : argv[i];
  fuzz_load(s);
  fuzz_run(s);
  o.magic = V2O_MAGIC;
  o.width = ((s->regs[0] & 1) ? 352 : 320) << ((s->regs[0] & 2) >> 1);
  o.height = VDP2::VTimings[(s->flags & V2S_PAL) != 0][(s->regs[0] >> 4) & 3][0] << (((s->regs[0] >> 6) & 3) == 3);
  o.bits = 8;
  snprintf(path, sizeof(path), "%s/%.*s.mdfn", argv[1], (int)(strrchr(base, '.') ? strrchr(base, '.') - base : (long)strlen(base)), base);
  if(!(f = fopen(path, "wb"))) { perror(path); return 1; }
  fwrite(&o, sizeof(o), 1, f);
  for(unsigned y = 0; y < o.height; y++)
   fwrite(fuzz_pic[y], 4, o.width, f);
  fclose(f);
  free(s);
 }
 return 0;
}
