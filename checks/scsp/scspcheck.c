/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The SCSP check: Yabanjin's sound voices (scspnew.c, generate_sample) against Mednafen 1.32.1's
   SCSP, sample by sample. Built with -DREF it is Mednafen's side (mdfn_ref.cpp), which writes a
   digest of each trial; built without, Yabanjin's side, which reads them and compares.

     scspcheck-ref digest TRIALS SEED > DIGESTS
     scspcheck check TRIALS SEED < DIGESTS

   A trial: random sound RAM, one to four slots with random registers, keyed on together; then
   3,000 samples, with random register writes and key offs between them. Mednafen's output is
   taken through its output level, x 27/32, as Yabanjin's is. The effect DSP is left out: no slot
   sends to it (IMXL 0, EFSDL 0); checks/scspdsp checks it. A digest is the first 8 hex digits of
   an FNV-1a hash of the samples.

   Yabanjin's voices differ from Mednafen's in about 40 % of the trials (NOTES.md, the SCSP); run.sh's
   baseline holds the count and a hash of each trial's outcome, so any change shows. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define SAMPLES 3000

static uint64_t seed;
static uint32_t R(void) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return (uint32_t)(seed >> 33); }
static uint32_t Rn(uint32_t n) { return R() % n; }
static uint64_t h;
static void put16(int v) { for (int i = 0; i < 2; i++) { h ^= (uint8_t)(v >> (8 * i)); h *= 0x100000001b3ull; } }

/* the side's own: reset, the sound RAM fill, a register write, a sample */
static void side_reset(void);
static void side_ram(int i, uint16_t w);
static void W(uint32_t a, uint16_t v);
static void side_sample(int16_t *l, int16_t *r);

/* A slot's registers but for the key bits (written last) */
static void SlotRegs(int n, uint16_t *r0)
{
   const uint32_t b = n * 0x20;
   uint32_t sa = Rn(0x70000), lsa = Rn(2000), lea = lsa + 1 + Rn(3000);
   uint16_t v;
   int lpctl = Rn(4), pcm8 = Rn(4) == 0;
   int ssctl = Rn(5) ? 0 : Rn(4), sbctl = Rn(4) ? 0 : Rn(4);
   if (Rn(4) == 0) lsa = lea = Rn(40);                                           /* empty loops */
   *r0 = (uint16_t)((sbctl << 9) | (ssctl << 7) | (lpctl << 5) | (pcm8 << 4) | ((sa >> 16) & 0xF));
   W(b + 0x02, sa & 0xFFFF);
   W(b + 0x04, lsa);
   W(b + 0x06, lea);
   v = (uint16_t)((Rn(32) << 11) | (Rn(32) << 6) | (Rn(8) ? 0x1F : Rn(32)));     /* D2R D1R AR */
   if (Rn(8) == 0) v |= 0x20;                                                    /* EGHOLD */
   W(b + 0x08, v);
   v = (uint16_t)((Rn(16) << 10) | (Rn(32) << 5) | Rn(32));                      /* KRS DL RR */
   if (Rn(8) == 0) v |= 0x4000;                                                  /* LPSLNK */
   W(b + 0x0A, v);
   v = (uint16_t)(Rn(3) ? Rn(64) : Rn(256));                                     /* TL, mostly loud */
   if (Rn(6) == 0) v |= 0x100 | 0x200;                                           /* SDIR, STWINH */
   W(b + 0x0C, v);
   v = 0;
   if (Rn(3) == 0)
      v = (uint16_t)((Rn(16) << 12) | (Rn(64) << 6) | Rn(64));                   /* MDL MDXSL MDYSL */
   W(b + 0x0E, v);
   v = (uint16_t)((Rn(16) << 11) | Rn(0x400));                                   /* OCT FNS */
   W(b + 0x10, v);
   v = 0;
   if (Rn(3) == 0) v |= (uint16_t)((Rn(32) << 10) | (Rn(4) << 8) | (Rn(8) << 5)); /* pitch LFO */
   if (Rn(3) == 0) v |= (uint16_t)((Rn(32) << 10) | (Rn(4) << 3) | Rn(8));        /* amplitude LFO */
   if (Rn(16) == 0) v |= 0x8000;                                                 /* LFORE */
   W(b + 0x12, v);
   W(b + 0x14, 0);                                                               /* ISEL IMXL */
   W(b + 0x16, (uint16_t)((Rn(4) ? 7 : Rn(8)) << 13 | (Rn(32) << 8)));           /* DISDL DIPAN */
}

/* One trial: its digest */
static uint32_t trial(void)
{
   uint16_t r0[32];
   int nslots = 1 + Rn(4), slot[4], i, k;
   static int16_t w;
   side_reset();
   h = 0xcbf29ce484222325ull;
   for (i = 0; i < 0x40000; i++) {
      /* waves with some shape: a slow random walk, so that interpolation and loops show */
      w = (int16_t)(w + (int16_t)(Rn(4096) - 2048));
      if (Rn(64) == 0) w = (int16_t)R();
      side_ram(i, (uint16_t)w);
   }
   for (k = 0; k < nslots; k++)
      slot[k] = Rn(32);
   for (k = 0; k < nslots; k++)
      SlotRegs(slot[k], &r0[slot[k]]);
   for (k = 0; k < nslots; k++)
      W(slot[k] * 0x20, r0[slot[k]] | 0x0800);                                   /* KYONB */
   W(slot[0] * 0x20, r0[slot[0]] | 0x1800);                                      /* KYONEX */
   for (i = 0; i < SAMPLES; i++) {
      int16_t l, r;
      side_sample(&l, &r);
      put16(l); put16(r);
      if (Rn(400) == 0) {
         int s = slot[Rn(nslots)], what = Rn(6);
         if (what == 0) { W(s * 0x20, r0[s]); W(s * 0x20, r0[s] | 0x1000); }                 /* key off */
         else if (what == 1) { W(s * 0x20, r0[s] | 0x0800); W(s * 0x20, r0[s] | 0x1800); }   /* key on again */
         else if (what == 2) W(s * 0x20 + 0x10, (uint16_t)((Rn(16) << 11) | Rn(0x400)));
         else if (what == 3) W(s * 0x20 + 0x0C, (uint16_t)Rn(256));
         else if (what == 4) W(s * 0x20 + 0x08, (uint16_t)((Rn(32) << 11) | (Rn(32) << 6) | Rn(32)));
         else W(s * 0x20 + 0x0A, (uint16_t)((Rn(16) << 10) | (Rn(32) << 5) | Rn(32)));
      }
   }
   return (uint32_t)(h >> 32);
}

#ifdef REF
/* ---------------------------------------------------------------- Mednafen's side */
void mdfn_scsp_reset(void);
uint16_t *mdfn_scsp_ram(void);
void mdfn_scsp_write(uint32_t a, uint16_t v);
void mdfn_scsp_sample(int16_t *lr);
static uint16_t *mram;
static void side_reset(void)
{
   mdfn_scsp_reset();
   mram = mdfn_scsp_ram();
   mdfn_scsp_write(0x400, 0x000F);                                               /* MVOL 15, no DAC18B */
}
static void side_ram(int i, uint16_t w) { mram[i] = w; }
static void W(uint32_t a, uint16_t v) { mdfn_scsp_write(a, v); }
static void side_sample(int16_t *l, int16_t *r)
{
   int16_t m[2];
   mdfn_scsp_sample(m);
   *l = (int16_t)((m[0] * 27 + 16) >> 5);
   *r = (int16_t)((m[1] * 27 + 16) >> 5);
}

int main(int argc, char **argv)
{
   long trials, t;
   if (argc != 4 || strcmp(argv[1], "digest")) { fprintf(stderr, "scspcheck-ref digest TRIALS SEED\n"); return 2; }
   trials = atol(argv[2]);
   seed = strtoull(argv[3], NULL, 0);
   printf("scsp trials %ld seed %s\n", trials, argv[3]);
   for (t = 0; t < trials; t++)
      printf("%08x\n", trial());
   return 0;
}

#else
/* ---------------------------------------------------------------- Yabanjin's side */
/* scspnew.c itself, for its state */
#include "scspnew.c"

u8 *SoundRam;
int scsp_dac18b;
static void d_set2(u32 a, u32 b) { (void)a; (void)b; }
static u32 d_get_i(int i) { (void)i; return 0; }
static void d_set_mpro(u64 a, u32 b) { (void)a; (void)b; }
static u64 d_get_mpro(u32 a) { (void)a; return 0; }
static u32 d_get(u32 a) { (void)a; return 0; }
static void d_exec(void) {}
struct ScspDspInterface dsp_inf = { d_set2, d_set2, d_set2, d_get_i, d_set_mpro, d_get_mpro, d_set2, d_set2, d_get, d_get, d_get, d_get, d_exec };

static void side_reset(void) { new_scsp_reset(&new_scsp); }
/* Yabanjin keeps its sound RAM byte-swapped in pairs */
static void side_ram(int i, uint16_t w) { SoundRam[2 * i] = (u8)w; SoundRam[2 * i + 1] = (u8)(w >> 8); }
static void W(uint32_t a, uint16_t v) { scsp_slot_write_word(&new_scsp, a, v); }
static void side_sample(int16_t *l, int16_t *r) { generate_sample(&new_scsp, 0, 0, l, r, 15, 0, 0); }

int main(int argc, char **argv)
{
   long trials, t, differ = 0, first = -1;
   uint32_t outcomes = 2166136261u;
   char line[64];
   if (argc != 4 || strcmp(argv[1], "check")) { fprintf(stderr, "scspcheck check TRIALS SEED < DIGESTS\n"); return 2; }
   trials = atol(argv[2]);
   seed = strtoull(argv[3], NULL, 0);
   if (!fgets(line, sizeof(line), stdin) || strncmp(line, "scsp trials ", 12) || atol(line + 12) != trials) {
      fprintf(stderr, "the digests are not for %ld trials\n", trials);
      return 2;
   }
   SoundRam = malloc(0x80000);
   for (t = 0; t < trials; t++) {
      uint32_t d = trial();
      int same;
      if (!fgets(line, sizeof(line), stdin)) { fprintf(stderr, "the digests end at trial %ld\n", t); return 2; }
      same = strtoul(line, NULL, 16) == d;
      outcomes = (outcomes ^ (uint32_t)same) * 16777619u;
      if (!same) { differ++; if (first < 0) first = t; }
   }
   printf("%ld trials of %d samples, %ld differ", trials, SAMPLES, differ);
   if (first >= 0) printf(", first trial %ld", first);
   printf("; outcomes %08x\n", outcomes);
   return 0;   /* the counts are compared with run.sh's baseline */
}
#endif
