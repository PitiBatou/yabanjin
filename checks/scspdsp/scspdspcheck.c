/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The SCSP DSP check: random effect DSP programs run on Yabanjin's DSP (scspdsp.c's interpreter;
   on ARM64 the recompiler, scsp_dsp_a64.c) and on Mednafen 1.32.1's step loop (build.sh ref lifts
   it from Mednafen's ss/scsp.inc). Built with -DREF it is Mednafen's side, which writes a digest of
   each trial; built without, Yabanjin's side, which reads them and compares.

     scspdspcheck-ref digest TRIALS > DIGESTS
     scspdspcheck check TRIALS < DIGESTS

   A trial makes a random program (every field; a step never triggers a read and a write at once,
   which Mednafen marks invalid), coefficients, addresses, TEMP, MEMS and sound RAM, then runs 64
   samples with random MIXS and EXTS. Its digest is the first 8 hex digits of an FNV-1a hash of
   EFREG, TEMP (from the ring's current start) and MEMS after each sample, and of the sound RAM at
   the end. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static uint64_t rnd(void) { static uint64_t x = 88172645463325252ull; x ^= x << 13; x ^= x >> 7; x ^= x << 17; return x; }
static uint64_t h;
static void hash_init(void) { h = 0xcbf29ce484222325ull; }
static void put(uint64_t v, int bytes) { for (int i = 0; i < bytes; i++) { h ^= (uint8_t)(v >> (8 * i)); h *= 0x100000001b3ull; } }
/* the sound RAM is 0x40000 words; Mednafen's DSP may address past it, into the second half */
static uint16_t ram[0x80000];

/* the random state of a trial, made once and given to whichever side is built */
struct trial
{
   unsigned rbl, rbp;
   uint64_t prog[128];
   uint16_t coef[64], madrs[32];
   uint32_t temp[128], mems[32];
};

static void gen(struct trial *t)
{
   int i;
   t->rbl = rnd() & 3; t->rbp = rnd() & 0x3f;
   for (i = 0; i < 0x40000; i++) ram[i] = rnd();
   for (i = 0; i < 128; i++) { uint64_t in = rnd() & 0x7FFFEFFFFFFF7F7Full; if (in & (1ull << 30)) in &= ~(1ull << 29); t->prog[i] = in; }
   for (i = 0; i < 64; i++) t->coef[i] = rnd() & 0x1FFF;
   for (i = 0; i < 32; i++) t->madrs[i] = rnd();
   for (i = 0; i < 128; i++) t->temp[i] = rnd() & 0xFFFFFF;
   for (i = 0; i < 32; i++) t->mems[i] = rnd() & 0xFFFFFF;
}

/* a sample's inputs */
static void inputs(int16_t *el, int16_t *er, uint32_t *mixs)
{
   int i;
   *el = rnd(); *er = rnd();
   for (i = 0; i < 16; i++) { uint32_t v = rnd() & 0xFFFFF; if (rnd() & 1) v = (rnd() & 0x1FFF); mixs[i] = v; }
}

static void put_regs(const uint16_t *efreg, int efstride, const uint32_t *temp, unsigned mdec_ct, const uint32_t *mems)
{
   int i;
   for (i = 0; i < 16; i++) put(efreg[i * efstride], 2);
   for (i = 0; i < 128; i++) put(temp[(mdec_ct + 1 + i) & 0x7f] & 0xFFFFFF, 3);
   for (i = 0; i < 32; i++) put(mems[i] & 0xFFFFFF, 3);
}

#ifdef REF
/* ---------------------------------------------------------------- Mednafen's side */
typedef uint64_t u64; typedef uint32_t u32; typedef uint16_t u16; typedef uint8_t u8;
struct DSPS { u64 MPROG[0x80]; u32 TEMP[0x80]; u32 MEMS[0x20]; u16 COEF[64]; u16 MADRS[32]; u32 MIXS[0x10]; u16 EFREG[0x10]; u32 INPUTS; u32 SFT_REG; u16 FRC_REG; u32 Y_REG; u16 ADRS_REG; u16 MDEC_CT; u32 RWAddr; _Bool WritePending; u16 WriteValue; u8 ReadPending; u32 ReadValue; _Bool MPROG_Dirty; };
extern struct DSPS DSP; extern u16 *RAM; extern unsigned RBL, RBP; extern int16_t EXTS[2];
void mdfn_dsp_run(void);

int main(int argc, char **argv)
{
   int trials, t, smp, i;
   static struct trial tr;
   if (argc != 3 || strcmp(argv[1], "digest")) { fprintf(stderr, "scspdspcheck-ref digest TRIALS\n"); return 2; }
   trials = atoi(argv[2]);
   RAM = ram;
   printf("scspdsp trials %d\n", trials);
   for (t = 0; t < trials; t++) {
      memset(&DSP, 0, sizeof(DSP));
      gen(&tr);
      memcpy(DSP.MPROG, tr.prog, sizeof(DSP.MPROG));
      memcpy(DSP.COEF, tr.coef, sizeof(DSP.COEF));
      memcpy(DSP.MADRS, tr.madrs, sizeof(DSP.MADRS));
      memcpy(DSP.TEMP, tr.temp, sizeof(DSP.TEMP));
      memcpy(DSP.MEMS, tr.mems, sizeof(DSP.MEMS));
      RBL = tr.rbl; RBP = tr.rbp;
      hash_init();
      for (smp = 0; smp < 64; smp++) {
         uint32_t mixs[16];
         inputs(&EXTS[0], &EXTS[1], mixs);
         for (i = 0; i < 16; i++) DSP.MIXS[i] = mixs[i];
         mdfn_dsp_run();
         put_regs(DSP.EFREG, 1, DSP.TEMP, DSP.MDEC_CT, DSP.MEMS);
      }
      for (i = 0; i < 0x40000; i++) put(ram[i], 2);
      printf("%08x\n", (unsigned)(h >> 32));
   }
   return 0;
}

#else
/* ---------------------------------------------------------------- Yabanjin's side */
#include "core.h"
#include "scspdsp.h"
u8 *SoundRam;
#ifndef WITH_JIT
int scsp_dsp_jit_on = 0;
void *ScspDspJitCompile(const void *a, int b) { return 0; }
#endif

int main(int argc, char **argv)
{
   int trials, t, smp, i, differ = 0, first = -1;
   uint32_t outcomes = 2166136261u;
   char line[32];
   static struct trial tr;
   if (argc != 3 || strcmp(argv[1], "check")) { fprintf(stderr, "scspdspcheck check TRIALS < DIGESTS\n"); return 2; }
   trials = atoi(argv[2]);
   if (!fgets(line, sizeof(line), stdin) || strncmp(line, "scspdsp trials ", 15) || atoi(line + 15) != trials) {
      fprintf(stderr, "the digests are not for %d trials\n", trials);
      return 2;
   }
   SoundRam = (u8 *)ram;
   for (t = 0; t < trials; t++) {
      int same;
      scsp_dsp_int_init();
      gen(&tr);
      for (i = 0; i < 128; i++) dsp_inf.set_mpro(tr.prog[i], i);
      for (i = 0; i < 64; i++) dsp_inf.set_coef(tr.coef[i], i);
      for (i = 0; i < 32; i++) dsp_inf.set_madrs(tr.madrs[i], i);
      for (i = 0; i < 128; i++) scsp_dsp.temp[i] = tr.temp[i];
      for (i = 0; i < 32; i++) scsp_dsp.mems[i] = tr.mems[i];
      dsp_inf.set_rbl_rbp(tr.rbl, tr.rbp);
      hash_init();
      for (smp = 0; smp < 64; smp++) {
         int16_t el, er;
         uint32_t mixs[16];
         uint16_t ef[16];
         inputs(&el, &er, mixs);
         dsp_inf.set_exts((u16)el, (u16)er);
         for (i = 0; i < 16; i++) scsp_dsp.mixs[i] = mixs[i];
         dsp_inf.exec();
         for (i = 0; i < 16; i++) ef[i] = (u16)scsp_dsp.efreg[i];
         put_regs(ef, 1, (const uint32_t *)scsp_dsp.temp, scsp_dsp.mdec_ct, (const uint32_t *)scsp_dsp.mems);
      }
      for (i = 0; i < 0x40000; i++) put(ram[i], 2);
      if (!fgets(line, sizeof(line), stdin)) { fprintf(stderr, "the digests end at trial %d\n", t); return 2; }
      same = strtoul(line, NULL, 16) == (unsigned long)(uint32_t)(h >> 32);
      outcomes = (outcomes ^ (uint32_t)same) * 16777619u;
      if (!same) { differ++; if (first < 0) first = t; }
   }
   printf("%d trials, %d differ", trials, differ);
   if (first >= 0) printf(", first trial %d", first);
   printf("; outcomes %08x\n", outcomes);
   return 0;   /* the counts are compared with run.sh's baseline */
}
#endif
