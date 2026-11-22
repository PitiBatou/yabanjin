# The SCU DSP recompiler

`yabause/src/scu_dsp_a64.c` (AArch64 hosts; elsewhere the interpreter runs alone). Built on the
branch `dsp-jit` from this plan; every check below passed before it went to `experimental`.

## Why

The SCU DSP is interpreted, one `switch` pass per instruction (`ScuExec`, scu.c). On the A55,
an in-order core, the interpreter is bound by dispatch and load latency: keeping the registers
in locals gained nothing, and a threaded version, each instruction decoded once into handlers,
was no faster (the attempt is kept in the scratchpad's `dsp-threaded-attempt.diff`). Cheap wins
are spent (7e7dda0f). A recompiler that turns the program into straight-line ARM64 is the one
large gain left.

What the DSP runs (PC build with counters, the bench's own scripts, 2026-11-21):

| Game | DSP instructions a frame | Instructions a slice | Programs |
|---|---|---|---|
| Grandia (movie and game) | 120,420 | 91 | 3 |
| X-Men vs. Street Fighter | 26,719 | 16 (idle exits) | 2 |
| Marvel Super Heroes vs. SF | 21,761 | 15 (idle exits) | 2 |
| Sonic R | 5,053 | 89 | 2 |
| Virtua Racing | 4,342 | 83 | 2 |
| Panzer Dragoon II, Sega Rally, Virtual On, Exhumed, Fighters Megamix, Daytona, Burning Rangers, VF2 | 12-16 (the BIOS's program only) | | 1 |

- **Mix:** operation commands (ALU plus X, Y and D1 bus moves) 76-92 %; LPS/BTM loops 9 % in
  Grandia, Marvel and X-Men; MVI 15 % in Grandia; DMA commands under 1 %; JMP under 2 %.
- **DMA never runs alongside:** the SCU's level-0 DMA was active at 0.0 % of DSP steps in every
  game, so a run can stop and leave a step with DMA running to the interpreter at no cost.
- **Programs barely change:** 2 or 3 distinct programs per game, started 0.2-2.5 times a frame,
  almost always already loaded; uploads are rare (0.1-0.2 words a frame). Compiling costs
  nothing that matters; a small cache keyed by the program's contents covers every game.
- **Slices are short:** Marvel and X-Men run about 1,400 slices a frame of 15 instructions,
  most ending in SGL's idle loop. Entering and leaving the compiled code has to be cheap (a few
  dozen cycles), and the idle loop is recognised at compile time.

Marvel's fights spend 14 % of the main thread in the DSP (NOTES.md, Done, Speed). Grandia runs 5.5
times Marvel's instructions: its movies are likely the largest gain, and the first thing to
measure.

## Step 0: measured on the device

Main-thread samples (handover's `SAMPLE`, `samples.py`) at a locked 1.104 GHz, the plain build
of `experimental` 1ebcb09f, 2026-11-21:

| Run | Frame | `ScuExec` (the DSP) | |
|---|---|---|---|
| Grandia, the movie (frames 3,601-6,600) | 16.6-17.5 ms | 51.3 % | about 8.7 ms, 80 cycles an instruction |
| Marvel vs. SF, the bench run from frame 1,200 | 17.1-18.0 ms (fights) | 12.4 % | about 2.2 ms |
| X-Men vs. SF, the same | 16.2-16.6 ms (fights) | 14.2 % | about 2.3 ms |

At 10-15 cycles a compiled instruction, Grandia's movie frame falls from about 17 ms to about
10 ms at that clock, and Marvel's and X-Men's fights lose about 2 ms: room for the governor to
stay lower (battery), and for the heavier scenes. The recompiler is worth building.

## Design

- **Own emitter, in C**, `scu_dsp_a64.c` (AArch64 only; other builds keep the interpreter):
  about 40 instruction encodings. Not d356's 2016 recompiler already in the tree
  (`scu_dsp_jit.cpp`, behind `HAVE_PLAY_JIT`, off; since removed with Play!): it calls one compiled function per
  instruction through a pointer, saving no dispatch; it keeps its own copy of the DSP state;
  it predates the interpreter's fixes (the pending jump, SL and RL, DMA timing, the idle loop)
  and needs Play!'s C++ Jitter. Not Ari64's assembler either: its encoders are static functions
  tied to the SH-2 recompiler's state.
- **State stays in `ScuDsp`** (`scudspregs_struct`): the compiled code loads the registers it
  uses into host registers on entry and stores them on every exit and before every call into C.
  The interpreter and the compiled code can then hand over at any instruction boundary, and
  save states, the debugger and `dsp-compare.sh` see one state.
- **One compiled body per program**: all 256 instructions in order, with an entry point per PC
  (a table of 256 addresses). Static jumps (JMP, MVI to PC, LPS, BTM to a known TOP) are direct
  branches; BTM to TOP when TOP is loaded at run time goes through the table.
- **Exact timing:** each instruction costs one step of the slice's budget, as now
  (`timing = cycles / 2`): a decrement and a conditional branch to an exit stub that stores
  that PC. `dsp-compare.sh` must see the same state every frame, so the count is exact.
- **The delay slot:** a jump at k takes effect after k+1. The compiler emits k+1, then the
  branch; the jump's condition is taken at k. A budget that runs out between the two leaves
  `jmpaddr` and `delayed` as the interpreter would, and the next slice starts in the interpreter
  while a jump is pending.
- **Left to the interpreter:** a step with SCU DMA active, a jump pending on entry, a jump in a
  delay slot, breakpoints, step mode (ES), and any opcode the compiler doesn't know. Each is a
  run's exit, never a different result.
- **The idle loop** (NOP; JMP to that NOP; NOP) compiles to "ALU = AC, end the slice", as the
  interpreter does.
- **Calls into C:** DMA commands (`dsp_dma01`-`08`; after one, DMA left active ends the run),
  END and ENDI (`ScuSendDSPEnd`). The slice ends with `MUL = RX * RY` as now.
- **Flags:** `ProgControlPort` whole lives in a host register (w26), stored on exits and before
  calls into C; every ALU operation works out Z, S and C, as the interpreter does.
- **Counters:** CT0-CT3 stay in memory. A counter written whole (D1 to CTn) may leave 0-63, and
  bank 3 past 63 reads the registers stored after MD: the run ends after that instruction and
  the interpreter goes on; a run starts only with every counter in range.
- **The interpreter's widths:** AND's result sign-extended, OR, XOR, ADD, SUB and the shifts
  zero-extended, each with bits 32-47 from AC's sign (`AC.part.L & 0xffff00000000` on a signed
  bit-field); MVI to P zero-extended, D1 to P sign-extended; a conditional MVI with an unknown
  condition (0 among them) does nothing; MVI to PC with the value -1 sets TOP and clears
  `delayed` but leaves no jump.
- **Program changes:** every write to program RAM (the SH-2's uploads, DSP DMA into program
  RAM, `ScuDspSetRegisters`, a save state load) bumps `scu_dsp_prog_gen`; the next run compares
  the program with the 8 kept (replaced least recently used) and compiles it if new. A DMA
  command that loads a program ends the run. The code buffer is mapped as the SH-2 recompiler's
  (RWX), and `__builtin___clear_cache` follows each compile.
- **Switches:** `YAB_SCU_DSP_JIT=0` in the environment turns it off (diagnosis, A/B timing);
  `YAB_DSPJIT_CHECK=1` runs each run of compiled code again by the interpreter from the same
  state and reports differences (DMA and END are then left to the interpreter, as they act
  outside the DSP); `YAB_DSPJIT_LOG=1` logs each compile.
  The interpreter stays the reference: any change to the DSP's behaviour goes into both, and the
  fuzzer below checks them against each other.

## Checks

1. **Fuzzer** (`workbench/saturn/scudspfuzz.sh`): random programs (every operation, MVI, JMP,
   LPS and BTM form, the idle loop; no DMA, no END) and registers, one slice each with the
   lockstep check on. It found three bugs on its first runs (the counter check before the step
   was counted, MVI's condition 0, both fixed); then 300,000 trials under QEMU, no difference.
2. **Lockstep in the core** (`YAB_DSPJIT_CHECK=1`): the 13 DSP games of the bench under QEMU,
   their bench frames, no difference.
3. **`dsp-compare.sh`**, the interpreter core (1ebcb09f) against the recompiler: SAME on all 13,
   every frame. This is the check for DMA and END, which the first two leave out (a DMA call
   without its arguments crashed on the device before it).
4. **The 98-game QEMU bench:** all 98 the same pictures as the interpreter core's, every game exiting cleanly.
5. **Long play on the device**, handover's `DSPHASH` every frame: Marvel's and X-Men's
   15,000-frame `SCENEPAD=fighter,5` fights and Grandia's 16,000 frames (`rpg,1`), the DSP's
   state the same on both cores every frame.
6. **Timing on the device** at a locked 1.104 GHz, plain builds, interpreter -> recompiler:

| Run | Frame, interpreter | Frame, recompiler | The DSP's share after |
|---|---|---|---|
| Grandia, the movie (frames 3,601-6,600) | 16.69 ms | 10.68 ms | 21 % (about 2.2 ms, 20 cycles an instruction) |
| Grandia, 16,000 frames, the movie's stretches | 16.7-16.8 ms | 10.6-10.7 ms | |
| Marvel vs. SF, 15,000-frame fight, worst 2,500 | 17.61 ms | 16.21 ms | 3.8 % (bench run) |
| X-Men vs. SF, the same | 15.11 ms | 13.65 ms | 4.2 % (bench run) |
| Sonic R (bench run) | 5.43 ms | 5.27 ms | |
| Virtua Racing (bench run) | 5.41 ms | 5.22 ms | |

## Not done

Step 5 of the plan (flags worked out only where read, counters in host registers): the
compiled code is 4 % of a fight's frame, so it can save under 0.6 ms there; only Grandia's
movie, already 6 ms inside its frame, has about 2 ms left to gain.
