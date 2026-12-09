/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The SCU DSP check: random DSP programs and registers, and every condition code, run from the
   same state on Yabanjin's DSP (scu.c's interpreter; on ARM64 also the recompiler, scu_dsp_a64.c)
   and on Mednafen 1.32.1's (mdfn_ref.cpp). Built with -DREF it is Mednafen's side, which writes a
   digest of each end; built without, Yabanjin's side, which reads those digests and compares.

     scudspcheck-ref digest TRIALS SEED > DIGESTS    (Mednafen)
     scudspcheck check TRIALS SEED < DIGESTS         (Yabanjin)

   Yabanjin's DSP differs from Mednafen's in about half the random trials, in every field, and in
   720 of the 1,024 condition cases; run.sh's baseline holds the counts, so any change shows.

   A trial's end is what both keep: the data RAM, the counters, RX, RY, P, AC, RA0, WA0, TOP, LOP,
   the flags, and apart from those the address it stopped at (Yabanjin's reads one less after END,
   NOTES.md). A trial that does not end within the step limit is written as '-'; one that ends on
   one side only differs. Programs hold no DMA and no ENDI. A digest is the first 8 hex digits of an
   FNV-1a hash of the end, then the stop address. After the trials come the
   condition codes: a conditional MVI and a conditional jump, for each code with each Z, S and C,
   written as "c CASE MVI JUMP" (1 for taken). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

typedef uint8_t u8_t;
typedef uint16_t u16_t;
typedef uint32_t u32_t;
typedef uint64_t u64_t;

struct trial
{
   u32_t prog[256];
   u32_t md[4][64];
   u32_t flags;                 /* bit 0 V, 1 C, 2 Z, 3 S */
   u8_t pc, top;
   u16_t lop;
   u8_t ct[4];
   u32_t rx, ry, ra0, wa0;
   u64_t ac, p;                 /* 48 bits */
};

struct end
{
   u32_t md[4][64];
   u8_t ct[4];
   u32_t rx, ry, ra0, wa0;
   u64_t ac, p;
   u8_t top, pc;
   u16_t lop;
   u8_t s, z, c, v;
};

static u64_t seed;
static u32_t R(void) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return (u32_t)(seed >> 33); }
static u32_t Rn(u32_t n) { return R() % n; }

static const int alu_ops[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 15 };
static const int conds[] = { 0x01, 0x02, 0x03, 0x04, 0x21, 0x22, 0x23, 0x24 };   /* no T0: no DMA here */

static u32_t Operation(void)
{
   u32_t i = (u32_t)alu_ops[Rn(14)] << 26;
   i |= Rn(8) << 23; i |= Rn(8) << 20; i |= Rn(8) << 17; i |= Rn(8) << 14;
   i |= Rn(4) << 12; i |= Rn(16) << 8;
   if (((i >> 12) & 3) == 3)
      i |= (Rn(4) ? Rn(8) : Rn(16));
   else
      i |= Rn(256);
   return i;
}

static u32_t Mvi(void)
{
   u32_t i = 0x80000000u | (Rn(16) << 26);
   if (Rn(2)) {
      i |= 1u << 25;
      i |= (u32_t)(0x40 | conds[Rn(8)]) << 19;
      i |= Rn(1u << 19);
   } else
      i |= Rn(1u << 25);
   if (Rn(64) == 0)
      i |= (i & (1u << 25)) ? 0x7FFFF : 0x1FFFFFF;
   return i;
}

static u32_t Jump(void)
{
   u32_t c = Rn(3) ? (0x40u | (u32_t)conds[Rn(8)]) : 0;
   return 0xD0000000u | (c << 19) | Rn(256);
}

static u32_t Instruction(void)
{
   u32_t k = Rn(100);
   if (k < 52) return Operation();
   if (k < 68) return Mvi();
   if (k < 76) return Jump();
   if (k < 80) return 0xE8000000u;                /* LPS */
   if (k < 84) return 0xE0000000u;                /* BTM */
   if (k < 87) return 0;                          /* NOP */
   if (k < 89) return 0x40000000u | Rn(1u << 30); /* invalid opcodes */
   return 0xF0000000u;                            /* END */
}

static u64_t sext48(u64_t v) { return (u64_t)(((int64_t)(v << 16)) >> 16); }

static void gen(struct trial *t)
{
   int i, k;
   u32_t hi, lo;
   for (i = 0; i < 256; i++)
      t->prog[i] = Instruction();
   for (k = 0; k < 4; k++)
      for (i = 0; i < 64; i++)
         t->md[k][i] = Rn(4) ? R() : (Rn(2) ? 0 : 0xFFFFFFFFu);
   t->flags = Rn(16);
   t->pc = Rn(256);
   t->top = Rn(256);
   t->lop = Rn(4) ? Rn(12) : Rn(4096);
   for (k = 0; k < 4; k++)
      t->ct[k] = Rn(64);
   t->rx = R(); t->ry = R(); t->ra0 = R(); t->wa0 = R();
   hi = R(); lo = R();
   t->ac = (u64_t)hi << 32 | lo;
   hi = R(); lo = R();
   t->p = (u64_t)hi << 32 | lo;
   if (Rn(3) == 0) { t->ac = (u64_t)(int64_t)(int32_t)t->ac; t->p = (u64_t)(int64_t)(int32_t)t->p; }
   t->ac = sext48(t->ac) & 0xFFFFFFFFFFFFull;
   t->p = sext48(t->p) & 0xFFFFFFFFFFFFull;
}

/* the condition cases: a conditional MVI to RX, then a conditional jump over an MVI to RA0 */
static void cond_case(int c, struct trial *t)
{
   memset(t, 0, sizeof(*t));
   t->prog[0] = 0x90000000u | (1u << 25) | ((u32_t)(c & 0x3F) << 19) | 0x1234;   /* MVI #$1234,RX,cond */
   if (!(c & 0x40)) t->prog[0] = 0x90000000u | 0x1234;                          /* below 0x40: the jump only */
   t->prog[1] = 0xD0000000u | ((u32_t)c << 19) | 5;                              /* JMP cond,5 */
   t->prog[3] = 0x98000000u | 0x77;                                              /* MVI #$77,RA0 */
   t->prog[4] = 0xF0000000u;
   t->prog[5] = 0xF0000000u;
}

static u32_t digest(const struct end *e)
{
   u64_t h = 0xcbf29ce484222325ull;
   u8_t b[4 * 64 * 4 + 64];
   int n = 0, k, i;
#define PUT(v, w) do { u64_t x_ = (v); for (int j_ = 0; j_ < (w); j_++) b[n++] = (u8_t)(x_ >> (8 * j_)); } while (0)
   for (k = 0; k < 4; k++)
      for (i = 0; i < 64; i++)
         PUT(e->md[k][i], 4);
   for (k = 0; k < 4; k++)
      PUT(e->ct[k], 1);
   PUT(e->rx, 4); PUT(e->ry, 4); PUT(e->ra0, 4); PUT(e->wa0, 4);
   PUT(e->ac, 6); PUT(e->p, 6);
   PUT(e->top, 1); PUT(e->lop, 2);
   PUT(e->s | e->z << 1 | e->c << 2 | e->v << 3, 1);
#undef PUT
   for (i = 0; i < n; i++) { h ^= b[i]; h *= 0x100000001b3ull; }
   return (u32_t)(h >> 32);
}

#ifdef REF
/* ---------------------------------------------------------------- Mednafen's side */
struct mdfn_scudsp
{
   u32_t prog[256];
   u32_t md[4][64];
   u8_t ct[4];
   u32_t rx, ry, ra0, wa0;
   u64_t ac, p;
   u8_t pc, top;
   u16_t lop;
   u8_t z, s, c, v;
   u8_t running;
   u32_t ntrace;
   u8_t trace[64];
};
void mdfn_scudsp_run(struct mdfn_scudsp *st, unsigned steps);

/* runs a trial; returns 1 if it ended, with its end in e */
static int run(const struct trial *t, unsigned steps, struct end *e)
{
   static struct mdfn_scudsp m;
   memset(&m, 0, sizeof(m));
   memcpy(m.prog, t->prog, sizeof(m.prog));
   memcpy(m.md, t->md, sizeof(m.md));
   m.v = t->flags & 1; m.c = t->flags >> 1 & 1; m.z = t->flags >> 2 & 1; m.s = t->flags >> 3 & 1;
   m.pc = t->pc; m.top = t->top; m.lop = t->lop;
   memcpy(m.ct, t->ct, 4);
   m.rx = t->rx; m.ry = t->ry; m.ra0 = t->ra0; m.wa0 = t->wa0;
   m.ac = t->ac; m.p = t->p;
   mdfn_scudsp_run(&m, steps);
   memcpy(e->md, m.md, sizeof(e->md));
   memcpy(e->ct, m.ct, 4);
   e->rx = m.rx; e->ry = m.ry; e->ra0 = m.ra0; e->wa0 = m.wa0;
   e->ac = m.ac & 0xFFFFFFFFFFFFull; e->p = m.p & 0xFFFFFFFFFFFFull;
   e->top = m.top; e->lop = m.lop & 0xFFF; e->pc = m.pc;
   e->s = m.s; e->z = m.z; e->c = m.c; e->v = m.v;
   return !m.running;
}

int main(int argc, char **argv)
{
   long trials, n;
   int c, f;
   static struct trial t;
   struct end e;
   if (argc != 4 || strcmp(argv[1], "digest")) {
      fprintf(stderr, "scudspcheck-ref digest TRIALS SEED\n");
      return 2;
   }
   trials = atol(argv[2]);
   seed = strtoull(argv[3], NULL, 0);
   printf("scudsp trials %ld seed %s\n", trials, argv[3]);
   for (n = 0; n < trials; n++) {
      gen(&t);
      if (run(&t, 20000, &e))
         printf("%08x %02x\n", digest(&e), e.pc);
      else
         printf("-\n");
   }
   for (c = 0; c < 128; c++)
      for (f = 0; f < 8; f++) {
         cond_case(c, &t);
         t.flags = (f & 1) << 2 | (f >> 1 & 1) << 3 | (f >> 2 & 1) << 1;   /* f: Z, S, C */
         run(&t, 100, &e);
         printf("c %d %d %d\n", c * 8 + f, e.rx != 0, e.ra0 == 0);
      }
   return 0;
}

#else
/* ---------------------------------------------------------------- Yabanjin's side */
#include "scu.h"
#include "yabause.h"

extern scudspregs_struct *ScuDsp;
extern u32 scu_dsp_prog_gen;   /* scu_dsp_a64.c: compiled code is dropped when it changes */
yabsys_struct yabsys;
SH2_struct *MSH2;

static int run(const struct trial *t, int slices, struct end *e)
{
   scudspregs_struct *d = ScuDsp;
   int k;
   memcpy(d->ProgramRam, t->prog, sizeof(d->ProgramRam));
   scu_dsp_prog_gen++;
   memcpy(d->MD, t->md, sizeof(d->MD));
   d->ProgControlPort.all = 1u << 16;                                   /* EX */
   d->ProgControlPort.part.V = t->flags & 1; d->ProgControlPort.part.C = t->flags >> 1 & 1;
   d->ProgControlPort.part.Z = t->flags >> 2 & 1; d->ProgControlPort.part.S = t->flags >> 3 & 1;
   d->PC = t->pc; d->TOP = t->top; d->LOP = t->lop;
   d->jmpaddr = 0xFFFFFFFF;
   d->delayed = 0;
   memcpy(d->CT, t->ct, 4);
   d->RX = t->rx; d->RY = t->ry; d->RA0 = t->ra0; d->WA0 = t->wa0;
   d->AC.all = (s64)sext48(t->ac);
   d->P.all = (s64)sext48(t->p);
   d->ALU.all = d->AC.all;
   /* step by step for the first 64, then by slices, as the core runs it */
   for (k = 0; k < 64 && d->ProgControlPort.part.EX; k++)
      ScuExec(2);
   for (k = 0; k < slices && d->ProgControlPort.part.EX; k++)
      ScuExec(2 * 1000);
   for (k = 0; k < 4; k++)
      memcpy(e->md[k], d->MD[k], sizeof(e->md[k]));
   memcpy(e->ct, d->CT, 4);
   e->rx = (u32_t)d->RX; e->ry = (u32_t)d->RY; e->ra0 = d->RA0; e->wa0 = d->WA0;
   e->ac = (u64_t)d->AC.all & 0xFFFFFFFFFFFFull; e->p = (u64_t)d->P.all & 0xFFFFFFFFFFFFull;
   e->top = d->TOP; e->lop = d->LOP & 0xFFF; e->pc = d->PC;
   e->s = d->ProgControlPort.part.S; e->z = d->ProgControlPort.part.Z;
   e->c = d->ProgControlPort.part.C; e->v = d->ProgControlPort.part.V;
   return !d->ProgControlPort.part.EX;
}

int main(int argc, char **argv)
{
   long trials, n, compared = 0, differ = 0, ended1 = 0, first = -1, pcs = 0;
   u32_t outcomes = 2166136261u;   /* FNV-1a over each trial's and case's outcome, so a change that
                                      keeps the counts still shows */
#define OUTCOME(o) (outcomes = (outcomes ^ (u32_t)(o)) * 16777619u)
   int conds_bad = 0, firstc = -1;
   char line[64];
   static struct trial t;
   struct end e;
   if (argc != 4 || strcmp(argv[1], "check")) {
      fprintf(stderr, "scudspcheck check TRIALS SEED < DIGESTS\n");
      return 2;
   }
   trials = atol(argv[2]);
   seed = strtoull(argv[3], NULL, 0);
   if (!fgets(line, sizeof(line), stdin) || strncmp(line, "scudsp trials ", 14) || atol(line + 14) != trials) {
      fprintf(stderr, "the digests are not for %ld trials\n", trials);
      return 2;
   }
   if (ScuInit()) { fprintf(stderr, "ScuInit failed\n"); return 2; }
   {
      /* room past the registers for the recompiler's state */
      static u64 room[4096 / 8];
      memcpy(room, ScuDsp, sizeof(scudspregs_struct));
      ScuDsp = (scudspregs_struct *)room;
   }
   for (n = 0; n < trials; n++) {
      int ended;
      gen(&t);
      ended = run(&t, 40, &e);
      if (!fgets(line, sizeof(line), stdin)) { fprintf(stderr, "the digests end at trial %ld\n", n); return 2; }
      if (line[0] == '-' && !ended) {
         OUTCOME(3);
         continue;                      /* neither ended: nothing to compare */
      }
      compared++;
      if (line[0] == '-' || !ended) {
         ended1++;
      } else {
         char mine[16];
         snprintf(mine, sizeof(mine), "%08x", digest(&e));
         if (strtoul(line + 9, NULL, 16) != e.pc)
            pcs++, OUTCOME(4);
         if (!strncmp(mine, line, 8)) {
            OUTCOME(0);
            continue;
         }
      }
      OUTCOME(1);
      differ++;
      if (first < 0) first = n;
   }
   for (n = 0; n < 1024; n++) {
      int c = (int)n / 8, f = (int)n % 8, id, mvi, jump;
      cond_case(c, &t);
      t.flags = (f & 1) << 2 | (f >> 1 & 1) << 3 | (f >> 2 & 1) << 1;
      run(&t, 4, &e);
      if (!fgets(line, sizeof(line), stdin) || sscanf(line, "c %d %d %d", &id, &mvi, &jump) != 3 || id != n) {
         fprintf(stderr, "the digests' condition cases end at %ld\n", n);
         return 2;
      }
      OUTCOME(((e.rx != 0) != mvi) | ((e.ra0 == 0) != jump) << 1);
      if ((e.rx != 0) != mvi || (e.ra0 == 0) != jump) {
         conds_bad++;
         if (firstc < 0) firstc = (int)n;
      }
   }
   printf("%ld trials, %ld ended and were compared, %ld differ (%ld ended on one side only)", trials, compared, differ, ended1);
   if (first >= 0) printf(", first trial %ld", first);
   printf("; %ld stopped at another address", pcs);
   printf("\n1024 condition cases, %d differ", conds_bad);
   if (firstc >= 0) printf(", first case %d", firstc);
   printf("\noutcomes %08x\n", outcomes);
   return 0;   /* the counts are compared with run.sh's baseline */
}
#endif
