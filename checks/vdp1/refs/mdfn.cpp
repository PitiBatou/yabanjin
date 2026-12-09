/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The VDP1 check's reference: Mednafen 1.32.1's VDP1 (ss/vdp1.cpp and its line, polygon and sprite
   files; GPL-2.0-or-later), built from Mednafen's own tree by build.sh ref. Nothing of Mednafen
   is copied here.

   mdfn OUTDIR STATE...   OUTDIR/<name>.mdfn per state (state.h's v1o)

   A state's registers, VRAM and framebuffer are written as the CPU would, the list started by a
   plot trigger (PTMR 1) and the VDP1 run until its draw end, or for the time of some frames
   when the list has none. */
#include <mednafen/mednafen.h>
#include <mednafen/state.h>
using namespace Mednafen;
#include "ss.h"
#include "scu.h"
#include "vdp1.h"
#include "vdp2.h"
#include "vdp1_common.h"
#include V1STATE

namespace MDFN_IEN_SS
{
uint32 ss_horrible_hacks;
event_list_entry events[SS_EVENT__COUNT];
void SS_SetEventNT(event_list_entry* e, const sscpu_timestamp_t next_timestamp) { }
int32 SH7095_mem_timestamp;
bool SCU_CheckVDP1HaltKludge(void) { return false; }
void SCU_SetInt(unsigned which, bool active) { }
void SS_SetPhysMemMap(uint32 Abase, uint32 Aend, uint16* ptr, uint32 length, bool is_writeable) { }
namespace VDP2 { sscpu_timestamp_t Update(sscpu_timestamp_t timestamp) { return 0x7FFFFFFF; } }
}
using namespace MDFN_IEN_SS;

static void *slurp(const char *path, size_t *n)
{
 FILE *f = fopen(path, "rb");
 void *p;
 if(!f) { perror(path); exit(1); }
 fseek(f, 0, SEEK_END);
 *n = ftell(f);
 fseek(f, 0, SEEK_SET);
 p = malloc(*n);
 if(fread(p, 1, *n, f) != *n) { perror(path); exit(1); }
 fclose(f);
 return p;
}

int main(int argc, char **argv)
{
 if(argc < 3)
 {
  fprintf(stderr, "mdfn OUTDIR STATE...\n");
  return 2;
 }
 VDP1::Init();
 for(int i = 2; i < argc; i++)
 {
  size_t n;
  struct v1s *s = (struct v1s *)slurp(argv[i], &n);
  struct v1o *o = (struct v1o *)calloc(1, sizeof(*o));
  const char *base = strrchr(argv[i], '/');
  char path[1024];
  int k;

  if(n < sizeof(*s) || s->magic != V1S_MAGIC) { fprintf(stderr, "%s: not a state\n", argv[i]); return 1; }
  base = base ? base + 1 : argv[i];
  /* (the clock runs on from state to state: the VDP1 keeps the time of its last update) */
  VDP1::Reset(true);
  VDP1::LocalX = s->localx;
  VDP1::LocalY = s->localy;
  VDP1::SysClipX = s->sysclipx;
  VDP1::SysClipY = s->sysclipy;
  VDP1::UserClipX0 = s->uclipx0;
  VDP1::UserClipY0 = s->uclipy0;
  VDP1::UserClipX1 = s->uclipx1;
  VDP1::UserClipY1 = s->uclipy1;
  VDP1::Write16_DB(0x100000, s->tvmr);
  VDP1::Write16_DB(0x100002, s->fbcr);
  VDP1::Write16_DB(0x100006, s->ewdr);
  VDP1::Write16_DB(0x100008, s->ewlr);
  VDP1::Write16_DB(0x10000A, s->ewrr);
  for(uint32 a = 0; a < 0x80000; a += 2)
   VDP1::Write16_DB(a, (s->vram[a] << 8) | s->vram[a + 1]);
  for(uint32 a = 0; a < 0x40000; a += 2)
   VDP1::Write16_DB(0x80000 + a, (s->fb[a] << 8) | s->fb[a + 1]);
  VDP1::Write16_DB(0x100004, 1);
  /* 263 cycles a call at most (the VDP1's own grain); a frame is some 1.8 million */
  for(k = 0; k < 40000 && !(VDP1::Read16_DB(0x100010) & 2); k++)
  {
   SH7095_mem_timestamp += 263;
   VDP1::Update(SH7095_mem_timestamp);
  }
  if(getenv("MDFN1_DEBUG"))
   fprintf(stderr, "%s: %d updates, EDSR %04x COPR %04x\n", base, k, VDP1::Read16_DB(0x100010), VDP1::Read16_DB(0x100014));
  o->magic = V1O_MAGIC;
  o->edsr = VDP1::Read16_DB(0x100010);
  o->lopr = VDP1::Read16_DB(0x100012);
  o->copr = VDP1::Read16_DB(0x100014);
  for(uint32 a = 0; a < 0x40000; a += 2)
  {
   const uint16 v = VDP1::Read16_DB(0x80000 + a);
   o->fb[a] = v >> 8;
   o->fb[a + 1] = v & 0xFF;
  }
  snprintf(path, sizeof(path), "%s/%.*s.mdfn", argv[1], (int)(strrchr(base, '.') ? strrchr(base, '.') - base : (long)strlen(base)), base);
  FILE *f = fopen(path, "wb");
  if(!f || fwrite(o, sizeof(*o), 1, f) != 1) { perror(path); return 1; }
  fclose(f);
  free(o);
  free(s);
 }
 return 0;
}
