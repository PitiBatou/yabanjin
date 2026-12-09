/* Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later */
/* The SH-2 check, Yabanjin's side: runs a case file through Yabanjin's SH-2 interpreter (sh2int.c) and
   its ARM64 recompiler (sh2_dynarec), each from the case's starting state to its end address, and
   writes a result file for each:
     OUT.int   the interpreter
     OUT.drcm  the recompiler as the master, one long slice
     OUT.drct  the recompiler as the master, slices of 1-40 cycles (a slice ends at a branch's
               cycle check, so they end at about every other branch)
     OUT.drcs  the recompiler as the slave, slices of 1-40 cycles
   Built for AArch64 from Yabanjin's own files (build.sh) and run under qemu-aarch64. Only the
   SH-2 is linked: a slice's end returns here (yab_enter.s), and every allocatable host register
   holds junk on the way back into compiled code.

   yab CASES OUT [-fresh] [-only ID [-trace]]
     -fresh    the recompiler starts over before every run (no blocks from earlier cases)
     -only ID  that case alone, its final states and changed memory as text
     -trace    with -only: where each slice of the recompiler's runs ends */
#include <signal.h>
#include <setjmp.h>
#include <unistd.h>
#include "case.h"
#include "sh2core.h"
#include "sh2int.h"
#include "memory.h"
#include "yabause.h"
#include "cs0.h"
#include "cs2.h"
#include "sh2_dynarec/sh2_dynarec.h"

/* What the core's other files would define */
yabsys_struct yabsys;
SH2Interface_struct *SH2CoreList[] = { &SH2Interpreter, &SH2Dynarec, NULL };
static cartridge_struct cart;
cartridge_struct *CartridgeArea = &cart;
static ip_struct ip;
ip_struct *cdip = &ip;
/* The frame loop's counters (scsp.c): linkage_x64.s names them as the core's own */
u32 m68k_owed_decilines, m68k_line_cycles[2];
/* No ST-V game (stv.c): the memory map asks */
const void *stv_game;

/* The interpreter reports an invalid opcode before it takes the exception */
void YabSetError(int type, const void *extra) { }

extern SH2_struct *CurrentSH2;
extern int master_cc, slave_cc, master_pc, slave_pc;
extern void *master_ip, *slave_ip;
extern pointer memory_map[1048576];   /* the host's pointer size, as sh2_dynarec.c's */
extern pointer dataarray_map[2];
void OnchipReset(SH2_struct *context);
void sh2check_enter(int slave, int cycles);

/* The window Yabanjin reaches through handlers */
static u8 io[0x1000];
#define IO(a) (io + ((a) & 0xFFF))
static u8 FASTCALL IoReadByte(SH2_struct *sh, u32 a) { return *IO(a); }
static u16 FASTCALL IoReadWord(SH2_struct *sh, u32 a) { return IO(a)[0] << 8 | IO(a)[1]; }
static u32 FASTCALL IoReadLong(SH2_struct *sh, u32 a) { return (u32)IO(a)[0] << 24 | IO(a)[1] << 16 | IO(a)[2] << 8 | IO(a)[3]; }
static void FASTCALL IoWriteByte(SH2_struct *sh, u32 a, u8 v) { *IO(a) = v; }
static void FASTCALL IoWriteWord(SH2_struct *sh, u32 a, u16 v) { IO(a)[0] = v >> 8; IO(a)[1] = v; }
static void FASTCALL IoWriteLong(SH2_struct *sh, u32 a, u32 v) { IO(a)[0] = v >> 24; IO(a)[1] = v >> 16; IO(a)[2] = v >> 8; IO(a)[3] = v; }

/* A window's bytes in Yabanjin's memory: work RAM keeps each 16-bit word in host order */
static u8 *wram(int w) { return w == 0 ? HighWram + 0x10000 : LowWram + 0x80000; }
static void put_windows(const struct sh2case *c)
{
   u32 i;
   int w;
   for (w = 0; w < 2; w++)
      for (i = 0; i < sh2c_win[w].len; i++) wram(w)[i ^ 1] = c->mem[w][i];
   memcpy(io, c->mem[2], sizeof(io));
}
static void get_window(int w, u8 *out)
{
   u32 i;
   if (w == 2) { memcpy(out, io, sizeof(io)); return; }
   for (i = 0; i < sh2c_win[w].len; i++) out[i] = wram(w)[i ^ 1];
}

static sigjmp_buf crashed;
static int in_case;
static const char *phase = "";
static u32 cur_id;
static void on_signal(int sig)
{
   if (!in_case) _exit(3);
   fprintf(stderr, "case %u: %s: signal %d\n", cur_id, phase, sig);
   siglongjmp(crashed, 1);
}
/* The recompiler exits on what it can't compile */
void __real_exit(int);
void __wrap_exit(int code)
{
   if (in_case) { fprintf(stderr, "case %u: %s: exit(%d)\n", cur_id, phase, code); siglongjmp(crashed, 1); }
   __real_exit(code);
}

static void start(SH2_struct *sh)
{
   OnchipReset(sh);
   sh->NumberOfInterrupts = 0;
   sh->isIdle = sh->isSleeping = 0;
   sh->delay = sh->cycles = 0;
}

static void set_regs(const struct sh2case *c, sh2regs_struct *r)
{
   memset(r, 0, sizeof(*r));
   memcpy(r->R, c->reg, 16 * 4);
   r->SR.all = c->reg[C_SR]; r->GBR = c->reg[C_GBR]; r->VBR = c->reg[C_VBR];
   r->MACH = c->reg[C_MACH]; r->MACL = c->reg[C_MACL]; r->PR = c->reg[C_PR]; r->PC = c->reg[C_PC];
}
static void get_regs(const sh2regs_struct *r, struct sh2res *o)
{
   memcpy(o->reg, r->R, 16 * 4);
   o->reg[C_SR] = r->SR.all; o->reg[C_GBR] = r->GBR; o->reg[C_VBR] = r->VBR;
   o->reg[C_MACH] = r->MACH; o->reg[C_MACL] = r->MACL; o->reg[C_PR] = r->PR; o->reg[C_PC] = r->PC;
}

typedef u32 (FASTCALL *fetchfunc)(SH2_struct *, u32);
typedef void (FASTCALL *opcodefunc)(SH2_struct *);

static void run_int(const struct sh2case *c, struct sh2res *o)
{
   SH2_struct *sh = MSH2;
   sh2regs_struct r;
   u32 n;
   start(sh);
   set_regs(c, &r);
   SH2Interpreter.SetRegisters(sh, &r);
   for (n = 0; n < c->steps * 2 + 16 && sh->regs.PC != c->end_pc; n++) {
      sh->instruction = ((fetchfunc *)sh->fetchlist)[(sh->regs.PC >> 20) & 0xFF](sh, sh->regs.PC);
      ((opcodefunc *)sh->opcodes)[sh->instruction](sh);
   }
   o->status = sh->regs.PC == c->end_pc ? S_OK : S_TIMEOUT;
   o->steps = n;
   SH2Interpreter.GetRegisters(sh, &r);
   get_regs(&r, o);
}

static int fresh, trace;
static void run_drc(const struct sh2case *c, struct sh2res *o, int slave, int tiny)
{
   SH2_struct *sh = slave ? SSH2 : MSH2;
   sh2regs_struct r;
   u32 seed = (c->flags >> 8) * 2654435761u + 12345, n;   /* the slices' lengths: the same when a case is shrunk */
   int spent = 0, limit = (int)c->steps * 40 + 2000;
   if (fresh) sh2_dynarec_init();
   else {
      SH2Dynarec.WriteNotify(sh2c_win[0].base, sh2c_win[0].len);
      SH2Dynarec.WriteNotify(sh2c_win[1].base, sh2c_win[1].len);
   }
   start(sh);
   DynarecMapDataArrays();
   CurrentSH2 = sh;
   memory_map[0xC0000] = dataarray_map[slave];
   set_regs(c, &r);
   master_cc = slave_cc = 0;
   SH2Dynarec.SetRegisters(sh, &r);
   for (n = 0; spent < limit && (u32)(slave ? slave_pc : master_pc) != c->end_pc; n++) {
      int cycles = limit;
      if (tiny) { seed = seed * 1664525u + 1013904223u; cycles = 1 + (seed >> 16) % 40; }
      sh2check_enter(slave, cycles);
      spent += cycles;
      if (trace) printf("  slice of %d: pc %08X, %d cycles over\n", cycles, slave ? slave_pc : master_pc, slave ? slave_cc : master_cc);
   }
   SH2Dynarec.GetRegisters(sh, &r);
   get_regs(&r, o);
   o->status = r.PC == c->end_pc ? S_OK : S_TIMEOUT;
   o->steps = n;
}

static void finish(const struct sh2case *c, struct sh2res *o, int show)
{
   static u8 buf[0x4000];
   int w;
   u32 i;
   for (w = 0; w < SH2C_NWIN; w++) {
      get_window(w, buf);
      o->hash[w] = sh2c_hash(buf, sh2c_win[w].len);
      if (show)
         for (i = 0; i < sh2c_win[w].len; i++)
            if (buf[i] != c->mem[w][i]) printf(" %08X: %02X -> %02X\n", sh2c_win[w].base + i, c->mem[w][i], buf[i]);
   }
}

int main(int argc, char **argv)
{
   static const char *names[4] = { "int", "drcm", "drct", "drcs" };
   static u8 mem[SH2C_NWIN][0x4000];
   struct sh2case c;
   FILE *in, *out[4];
   u32 count, k;
   long only = -1;
   int i, w;
   if (argc < 3) { fprintf(stderr, "yab CASES OUT [-fresh] [-only ID [-trace]]\n"); return 2; }
   for (i = 3; i < argc; i++) {
      if (!strcmp(argv[i], "-fresh")) fresh = 1;
      else if (!strcmp(argv[i], "-trace")) trace = 1;
      else if (!strcmp(argv[i], "-only") && i + 1 < argc) only = atol(argv[++i]);
   }
   for (w = 0; w < SH2C_NWIN; w++) c.mem[w] = mem[w];
   in = sh2c_open(argv[1], &count);

   BiosRom = T2MemoryInit(0x80000);
   HighWram = T2MemoryInit(0x100000);
   LowWram = T2MemoryInit(0x100000);
   if (SH2Init(SH2CORE_INTERPRETER) != 0) { fprintf(stderr, "SH2Init failed\n"); return 2; }
   MappedMemoryInit(MSH2, SSH2);
   for (i = 0; i < 2; i++) {
      SH2_struct *sh = i ? SSH2 : MSH2;
      int x = (sh2c_win[2].base >> 16) & 0xFFF;
      sh->ReadByteList[x] = IoReadByte; sh->ReadWordList[x] = IoReadWord; sh->ReadLongList[x] = IoReadLong;
      sh->WriteByteList[x] = IoWriteByte; sh->WriteWordList[x] = IoWriteWord; sh->WriteLongList[x] = IoWriteLong;
   }
   setenv("YAB_DYNAREC_IDLE", "0", 0);
   sh2_dynarec_init();
   signal(SIGSEGV, on_signal); signal(SIGBUS, on_signal); signal(SIGILL, on_signal);
   signal(SIGABRT, on_signal); signal(SIGALRM, on_signal); signal(SIGTRAP, on_signal); signal(SIGFPE, on_signal);

   for (i = 0; i < 4; i++) {
      char path[1024];
      snprintf(path, sizeof(path), "%s.%s", argv[2], names[i]);
      out[i] = only < 0 ? sh2r_create(path, count) : NULL;
   }
   for (k = 0; k < count && sh2c_next(in, &c); k++) {
      if (only >= 0 && c.id != (u32)only) continue;
      cur_id = c.id;
      for (i = 0; i < 4; i++) {
         struct sh2res o;
         memset(&o, 0, sizeof(o));
         o.id = c.id;
         phase = names[i];
         put_windows(&c);
         in_case = 1;
         alarm(5);
         if (sigsetjmp(crashed, 1) == 0) {
            if (i == 0) run_int(&c, &o);
            else run_drc(&c, &o, i == 3, i >= 2);
         } else {
            sigset_t all;
            sigfillset(&all);
            sigprocmask(SIG_UNBLOCK, &all, NULL);
            o.status = S_CRASH;
            sh2_dynarec_init();
         }
         alarm(0);
         in_case = 0;
         finish(&c, &o, 0);
         if (only >= 0) { sh2r_print(names[i], &o); finish(&c, &o, 1); }
         if (out[i]) fwrite(&o, sizeof(o), 1, out[i]);
      }
   }
   for (i = 0; i < 4; i++) if (out[i]) fclose(out[i]);
   return 0;
}
