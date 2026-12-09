/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The 68000 check: Yabanjin's 68000 (Musashi, as the core builds it) run over single-instruction tests.

   m68ktest < TESTS > RESULTS
   TESTS is the stream m68kcheck.py makes from the SingleStepTests 680x0 JSON files: for each test a
   header { u32 magic 'M68T', u32 nram0, u32 nram1, u32 cycles }, the initial state (d0-d7, a0-a6,
   usp, ssp, sr, pc, the two prefetched words: 21 u32), nram0 pairs (address, byte), the final
   state (19 u32: no prefetch) and nram1 pairs. RESULTS: for each test 24 u32: a mask of what
   differs (bit n: register n of the 19; bit 19: memory; bit 20: the cycle count), the cycles
   Musashi took, the 19 registers it ended with, and the first differing address, its expected
   and its found byte.

   The instruction is written at pc from the prefetched words (Musashi is built without a
   prefetch queue), its memory from the test's list; everything it writes is put back afterwards. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "m68k.h"

static uint8_t *mem;                      /* 16 MB, the 68000's 24 address bits */
static uint32_t touched[65536], ntouched; /* addresses a test set or wrote */

int m68k_probe_hook_active = 0;
void m68k_probe_hook(void) {}

static void poke(uint32_t a, uint8_t v)
{
   a &= 0xFFFFFF;
   if (ntouched < 65536)
      touched[ntouched++] = a;
   mem[a] = v;
}

unsigned int m68k_read_memory_8(unsigned int a) { return mem[a & 0xFFFFFF]; }
unsigned int m68k_read_memory_16(unsigned int a) { return (mem[a & 0xFFFFFF] << 8) | mem[(a + 1) & 0xFFFFFF]; }
unsigned int m68k_read_memory_32(unsigned int a) { return (m68k_read_memory_16(a) << 16) | m68k_read_memory_16(a + 2); }
unsigned int m68k_read_immediate_16(unsigned int a) { return m68k_read_memory_16(a); }
unsigned int m68k_read_immediate_32(unsigned int a) { return m68k_read_memory_32(a); }
unsigned int m68k_read_pcrelative_8(unsigned int a) { return m68k_read_memory_8(a); }
unsigned int m68k_read_pcrelative_16(unsigned int a) { return m68k_read_memory_16(a); }
unsigned int m68k_read_pcrelative_32(unsigned int a) { return m68k_read_memory_32(a); }
void m68k_write_memory_8(unsigned int a, unsigned int v) { poke(a, (uint8_t)v); }
void m68k_write_memory_16(unsigned int a, unsigned int v) { poke(a, (uint8_t)(v >> 8)); poke(a + 1, (uint8_t)v); }
void m68k_write_memory_32(unsigned int a, unsigned int v) { m68k_write_memory_16(a, v >> 16); m68k_write_memory_16(a + 2, v); }
void m68k_write_memory_32_pd(unsigned int a, unsigned int v) { m68k_write_memory_16(a + 2, v); m68k_write_memory_16(a, v >> 16); }

static int get(uint32_t *p, size_t n) { return fread(p, 4, n, stdin) == n; }

int main(void)
{
   static uint32_t ram0[4096][2], ram1[4096][2];
   uint32_t h[4];

   mem = calloc(1, 1 << 24);
   m68k_init();
   m68k_set_cpu_type(M68K_CPU_TYPE_68000);
   m68k_pulse_reset();
   while (get(h, 4))
   {
      uint32_t in[21], out[19], r[24], i, got[19];
      int cycles;
      if (h[0] != 0x5438364D || h[1] > 4096 || h[2] > 4096) { fprintf(stderr, "bad test stream\n"); return 1; }
      if (!get(in, 21) || !get(&ram0[0][0], h[1] * 2) || !get(out, 19) || !get(&ram1[0][0], h[2] * 2)) return 1;
      ntouched = 0;
      for (i = 0; i < h[1]; i++)
         poke(ram0[i][0], (uint8_t)ram0[i][1]);
      poke(in[18], in[19] >> 8); poke(in[18] + 1, in[19]); poke(in[18] + 2, in[20] >> 8); poke(in[18] + 3, in[20]);
      /* the status register first: it says which stack pointer A7 is */
      m68k_pulse_reset();
      m68k_set_reg(M68K_REG_SR, in[17]);
      for (i = 0; i < 8; i++) m68k_set_reg(M68K_REG_D0 + i, in[i]);
      for (i = 0; i < 7; i++) m68k_set_reg(M68K_REG_A0 + i, in[8 + i]);
      m68k_set_reg(M68K_REG_USP, in[15]);
      m68k_set_reg(M68K_REG_ISP, in[16]);
      m68k_set_reg(M68K_REG_PC, in[18]);
      cycles = m68k_execute(1);
      for (i = 0; i < 8; i++) got[i] = m68k_get_reg(NULL, M68K_REG_D0 + i);
      for (i = 0; i < 7; i++) got[8 + i] = m68k_get_reg(NULL, M68K_REG_A0 + i);
      got[15] = m68k_get_reg(NULL, M68K_REG_USP);
      got[16] = m68k_get_reg(NULL, M68K_REG_ISP);
      got[17] = m68k_get_reg(NULL, M68K_REG_SR);
      got[18] = m68k_get_reg(NULL, M68K_REG_PC);
      memset(r, 0, sizeof(r));
      for (i = 0; i < 19; i++)
      {
         if (got[i] != out[i]) r[0] |= 1u << i;
         r[2 + i] = got[i];
      }
      for (i = 0; i < h[2]; i++)
         if (mem[ram1[i][0] & 0xFFFFFF] != (uint8_t)ram1[i][1])
         {
            if (!(r[0] & (1u << 19))) { r[21] = ram1[i][0]; r[22] = ram1[i][1]; r[23] = mem[ram1[i][0] & 0xFFFFFF]; }
            r[0] |= 1u << 19;
         }
      /* a write outside the test's final list (which names every byte the instruction touches) */
      for (i = 0; i < ntouched && !(r[0] & (1u << 19)); i++)
      {
         uint32_t k, a = touched[i], known = 0;
         for (k = 0; k < h[2] && !known; k++) known = (ram1[k][0] & 0xFFFFFF) == a;
         if (a - (in[18] & 0xFFFFFF) < 4) known = 1;
         if (!known && mem[a]) { r[0] |= 1u << 19; r[21] = a; r[22] = 0; r[23] = mem[a]; }
      }
      if ((uint32_t)cycles != h[3]) r[0] |= 1u << 20;
      r[1] = (uint32_t)cycles;
      fwrite(r, 4, 24, stdout);
      for (i = 0; i < ntouched; i++)
         mem[touched[i]] = 0;
   }
   return 0;
}
