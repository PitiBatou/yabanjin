# The SCU DSP recompiler: plan

Branch `dsp-jit`, from `experimental`. `experimental` stays the card's line and keeps taking fixes;
`dsp-jit` merges them in and goes back to `experimental` only when every check below passes.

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

Marvel's fights spend 14 % of the main thread in the DSP (TODO.md, Speed). Grandia runs 5.5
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

- **Own emitter, in C**, `scu_dsp_jit.c` (AArch64 only; other builds keep the interpreter):
  about 40 instruction encodings. Not d356's 2016 recompiler already in the tree
  (`scu_dsp_jit.cpp`, behind `HAVE_PLAY_JIT`, off): it calls one compiled function per
  instruction through a pointer, saving no dispatch; it keeps its own copy of the DSP state;
  it predates the interpreter's fixes (the pending jump, SL and RL, DMA timing, the idle loop)
  and needs Play!'s C++ Jitter. Not Ari64's assembler either: its encoders are static functions
  tied to the SH-2 recompiler's state.
- **State stays in `ScuDsp`** (`scudspregs_struct`): the compiled code loads the registers it
  uses into host registers on entry and stores them on every exit and before every call into C.
  The interpreter and the compiled code can then hand over at any instruction boundary, and
  save states, the debugger and `dsp-compare.sh` see one state.
- **One compiled body per program**: all 256 instructions in order, with an entry point per PC
  (a table of 256 offsets). Static jumps (JMP, MVI to PC, LPS, BTM to a known TOP) are direct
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
- **Flags** (Z, S, C, T0) live in a host register as bits and are merged into
  `ProgControlPort` on exits; Z and S worked out only where a later instruction reads them,
  once the plain version passes.
- **Program changes:** `scu_dsp_int_set_program` and a save state load mark the program dirty;
  the next start hashes it and takes the compiled body from the cache (8 programs, replaced
  least recently used) or compiles it. The code buffer is mapped as the SH-2 recompiler's
  (RWX), and `__builtin___clear_cache` follows each compile.
- **A switch to turn it off:** `YAB_SCU_DSP_JIT=0` in the environment (diagnosis, A/B timing).
  The interpreter stays the reference: any change to the DSP's behaviour goes into both, and the
  fuzzer below checks them against each other.

## Checks, in order

1. **Fuzzer** (`workbench/saturn/scudspfuzz.c`): random valid programs (every operation, MVI,
   JMP, LPS and BTM form; no DMA, no END) and random registers and data RAM, run a random number
   of steps by the interpreter and by the compiled code; the whole state compared after each
   slice. Under qemu-aarch64 on the PC, then on the device.
2. **Lockstep in the core** (`YAB_DSPJIT_CHECK=1`): every slice run twice, by the interpreter
   on a copy and by the compiled code; the first difference reported with its PC and
   instruction. On the 13 DSP games plus Grandia under QEMU.
3. **`dsp-compare.sh`**, the interpreter core against the compiled core: SAME on every game.
4. **The 98-game QEMU bench:** the same pictures (Virtua Fighter 2 apart).
5. **Long play:** `SCENEPAD=fighter,30000` on Marvel and X-Men; Grandia's opening movie whole.
6. **Timing on the device** at 1.104 GHz, A/B: Grandia's movie, Marvel and X-Men fights,
   Sonic R, Virtua Racing.

Then PGO+LTO, and the card.

## Order of work

1. Step 0 (device timing): done, above.
2. The emitter and the operation commands with their bus moves; everything else exits.
   Fuzzer from the first day.
3. MVI, JMP, LPS, BTM, END, DMA calls, the idle loop.
4. Lockstep, `dsp-compare.sh`, the bench.
5. Flags worked out lazily, registers kept across instructions: only where step 0's numbers
   say the plain version leaves time on the table.
6. Merge to `experimental`; TODO.md and YABANJIN.md updated; PGO+LTO; card.
