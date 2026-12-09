/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The SH-2 check: the case and result files the generator (sh2gen.py, sh2check.py) and the runners share.

   A case is a starting state: the registers, blocks of memory and the address the program ends
   at (a "bra ." there). Memory is three windows, zero where no block fills it; a runner refuses
   a case that touches anything else. A result is the state on reaching the end address.

   Case file:   u32 magic, u32 count, then per case
                u32 id, steps, end_pc, flags, reg[23], nblk, then nblk x (u32 addr, u32 len,
                len bytes as the SH-2 sees them, padded to 4)
   Result file: u32 magic, u32 count, then per case struct sh2res
   All words little-endian. */
#ifndef SH2FUZZ_CASE_H
#define SH2FUZZ_CASE_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SH2C_MAGIC 0x43324853u /* "SH2C" */
#define SH2R_MAGIC 0x52324853u /* "SH2R" */

/* reg[]: R0-R15, then these */
enum { C_SR = 16, C_GBR, C_VBR, C_MACH, C_MACL, C_PR, C_PC, C_NREG };

/* The windows: the program's (high work RAM, read and written in place by the recompiler), low
   work RAM, and one in VDP1's address range, which Yabanjin reaches through its handlers. */
#define SH2C_NWIN 3
static const struct { uint32_t base, len; } sh2c_win[SH2C_NWIN] = {
   { 0x06010000, 0x4000 }, { 0x00280000, 0x1000 }, { 0x05C10000, 0x1000 } };

/* The program and its literal pools are in the first SH2C_CODE_LEN bytes of the first window: a
   reference refuses a case whose program counter leaves them (it would run data as code). */
#define SH2C_CODE_LEN 0x800

/* A case's flags */
#define SH2C_F_DIVU 1 /* may touch the divider's registers (0xFFFFFF00-0xFFFFFF1F) */
#define SH2C_F_SMC 2  /* may write over its own code; without it a reference refuses the write */
/* bits 8-31: the seed of the slice lengths Yabanjin's recompiler is run with */

/* A result's status */
enum { S_OK = 0, S_TIMEOUT, S_BADACCESS, S_BADPC, S_EXCEPTION, S_CRASH, S_SKIPPED };

struct sh2case {
   uint32_t id, steps, end_pc, flags, reg[C_NREG];
   uint8_t *mem[SH2C_NWIN]; /* the windows' starting contents, as the SH-2 sees them */
};

struct sh2res {
   uint32_t id, status, steps, reg[C_NREG], hash[SH2C_NWIN];
};

static inline int sh2c_window(uint32_t addr)
{
   int w;
   addr &= 0x1FFFFFFF;
   for (w = 0; w < SH2C_NWIN; w++)
      if (addr - sh2c_win[w].base < sh2c_win[w].len) return w;
   return -1;
}

/* A write the case may not make: into its own code, unless it says it does that */
static inline int sh2c_code_write(const struct sh2case *c, uint32_t addr)
{
   return !(c->flags & SH2C_F_SMC) && (addr & 0x1FFFFFFF) - sh2c_win[0].base < SH2C_CODE_LEN;
}

static inline uint32_t sh2c_hash(const uint8_t *p, uint32_t n)
{
   uint32_t h = 2166136261u;
   while (n--) h = (h ^ *p++) * 16777619u;
   return h;
}

static inline FILE *sh2c_open(const char *path, uint32_t *count)
{
   uint32_t h[2];
   FILE *f = fopen(path, "rb");
   if (!f || fread(h, 4, 2, f) != 2 || h[0] != SH2C_MAGIC) { fprintf(stderr, "%s: not a case file\n", path); exit(2); }
   *count = h[1];
   return f;
}

/* Reads the next case; c->mem[] must point at buffers of the windows' sizes */
static inline int sh2c_next(FILE *f, struct sh2case *c)
{
   uint32_t h[4], nblk, b[2], k;
   int w;
   if (fread(h, 4, 4, f) != 4) return 0;
   c->id = h[0]; c->steps = h[1]; c->end_pc = h[2]; c->flags = h[3];
   if (fread(c->reg, 4, C_NREG, f) != C_NREG || fread(&nblk, 4, 1, f) != 1) return 0;
   for (w = 0; w < SH2C_NWIN; w++) memset(c->mem[w], 0, sh2c_win[w].len);
   for (k = 0; k < nblk; k++) {
      if (fread(b, 4, 2, f) != 2) return 0;
      w = sh2c_window(b[0]);
      if (w < 0 || (b[0] & 0x1FFFFFFF) - sh2c_win[w].base + b[1] > sh2c_win[w].len) { fprintf(stderr, "case %u: block outside the windows\n", c->id); exit(2); }
      if (fread(c->mem[w] + ((b[0] & 0x1FFFFFFF) - sh2c_win[w].base), 1, b[1], f) != b[1]) return 0;
      if (b[1] & 3) fseek(f, 4 - (b[1] & 3), SEEK_CUR);
   }
   return 1;
}

static inline FILE *sh2r_create(const char *path, uint32_t count)
{
   uint32_t h[2] = { SH2R_MAGIC, count };
   FILE *f = fopen(path, "wb");
   if (!f) { perror(path); exit(2); }
   fwrite(h, 4, 2, f);
   return f;
}

/* A result as text, for one case's report */
static inline void sh2r_print(const char *who, const struct sh2res *r)
{
   static const char *st[] = { "ok", "timeout", "bad access", "bad pc", "exception", "crash", "skipped" };
   int i;
   printf("%s: %s after %u steps\n", who, st[r->status], r->steps);
   for (i = 0; i < 16; i++) printf("%sR%-2d %08X", i % 4 ? "  " : " ", i, r->reg[i]), i % 4 == 3 ? printf("\n") : 0;
   printf(" SR %08X  GBR %08X  VBR %08X  PR %08X\n MACH %08X  MACL %08X  PC %08X\n", r->reg[C_SR], r->reg[C_GBR],
          r->reg[C_VBR], r->reg[C_PR], r->reg[C_MACH], r->reg[C_MACL], r->reg[C_PC]);
   printf(" memory %08X %08X %08X\n", r->hash[0], r->hash[1], r->hash[2]);
}
#endif
