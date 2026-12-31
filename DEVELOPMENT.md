# Yabanjin: development

This file says how Yabanjin is branched, checked and built, and what it changes from Yabause, chip
by chip.

- [README.md](README.md): what Yabanjin is, how to use it, its licence and credits.
- [NOTES.md](NOTES.md): what is known about each open problem.

## Branches

- `experimental` holds the work, one fix a commit.
- Larger or riskier work is built on a branch of its own. It is merged once it has passed the
  headless bench. The bench runs every test game and compares its pictures, one by one, and its
  sound with the run before.
- Releases (`vX.Y.Z`) are tagged after the core has passed the bench and a play test on the device.
  `dev` and `main` then move to the tag by fast-forward, never otherwise.
- `upstream` is elderica's Yabadabadoo, with its `aarch64-dynarec` branch and
  ProRapSuperstarOriginalMaster's `main`. It is fetched for reference, never merged.
- A fix taken from `upstream` is ported by hand. Its commit names the upstream commit and author.
- A fix of ours that applies to their code may be offered to them. The offer says it was made with
  AI assistance and checked on the device.

## How it is checked

**References**
- Mednafen 1.32.1 is the reference for how the hardware behaves.
- The manuals: Hitachi's SH7604 hardware manual, Renesas' SH-2 software manual, and Sega's VDP1,
  VDP2, SCU and SCSP manuals, technical bulletins and developer newsletters.
- MiSTer's Saturn core: its FPGA logic, for timing and for what the manuals leave out.
- Ymir: a second emulator to compare with, and its game database.
- YabauseUT's hardware tests.

**Tests**
- The bench: 98 test games run without a screen, their pictures and sound compared with the
  previous build's. It runs on a PC, under QEMU with the ARM64 build, and on the ARC-S.
- Chip tests: the same small programs run on Yabanjin and on Mednafen or Ymir, and the results must
  match. There is one for the SH-2, VDP1, VDP2, the SCU DSP, the SCSP and its DSP, and the 68000.
- Long scripted play, 30,000 frames, finds crashes the bench is too short for.
- Recorded play on the ARC-S is replayed on each new build to compare speed.

The bench and the test games are kept outside this repository: the games are commercial. Each fix
is one commit, checked on the bench, then played on the ARC-S.

**The checks in this repository** (`checks/`)
- They need no discs and no BIOS. `checks/run.sh TARGET` builds the parts it checks for one
  recompiler backend and runs them:

  | Target | Backend | Runs |
  |---|---|---|
  | `x64` | x86-64 | natively |
  | `x86` | 32-bit x86 | natively, built with `gcc -m32` |
  | `a64` | ARM64 | under `qemu-aarch64` |
  | `arm` | 32-bit ARM | under `qemu-arm` |

- Each check prints summary lines. `run.sh` compares them with `checks/baseline.txt` and exits 1
  on any difference. `UPDATE=1` writes the target's new lines into the baseline instead.
- The GitHub workflow `.github/workflows/checks.yml` runs the four targets on each push.
- `checks/sh2/` checks the SH-2 recompiler three ways: with long slices, with short slices and as
  the slave.
  - `sh2-fuzz`: random programs from `sh2gen.py`. The x86 targets run 40,000 (seed 2), the ARM
    targets 20,000 under QEMU (seed 1).
  - `sh2-hand`: hand-written programs from `hand.py`, one set for each fault the random programs
    found.
  - `sh2-vectors`: Ymir's own divider and MAC test vectors, fetched from Ymir at a fixed commit.
  - Mednafen and Ymir are not built by the checks. `checks/sh2/digests/` holds a short digest of
    the end state they agree on for each program: its registers and memory. `~` marks a program
    they end differently, `-` one either refuses. Each digest file starts with the hash of its
    programs, so a change to the generator shows.
  - `build.sh mdfn ymir` builds the two references from local copies (`MEDNAFEN=`, `YMIR=`), and
    `sh2check.py digest` writes the digests again from them.
- `checks/m68k/` checks the sound CPU's 68000 (Musashi, as the core builds it) over SingleStepTests'
  68000 tests: about a million single instructions, each with its start and end state. The files
  are fetched at a fixed commit and checked against `files.txt`'s hashes.
  - It prints each file with wrong results and the totals. The core's Musashi has no address
    errors, so the tests that expect one are counted apart.
  - The known differences are in the baseline and NOTES.md: ASR's flags (where Mednafen and the
    manual agree with Musashi), two ASL.b results, one DIVU.
- `checks/scudsp/` checks the SCU DSP against Mednafen's: 30,000 random programs from random
  registers, and every condition code with every Z, S and C. On ARM64 it runs the recompiler.
  - `digests/` holds a digest of each end on Mednafen. `build.sh ref` builds Mednafen's side from a
    local copy (`MEDNAFEN=`), which writes them again.
  - About half the programs end differently from Mednafen, in every field, and 720 of the 1,024
    condition cases do. The baseline holds the counts and a hash of each trial's outcome, so any
    change shows.
- `checks/scspdsp/` checks the SCSP's effect DSP against Mednafen's: 2,000 random programs, with
  random coefficients, addresses, work registers and sound RAM, run 64 samples each. On ARM64 it
  runs the recompiler. Every program ends as on Mednafen.
  - `digests/` holds a digest of each trial's registers after each sample and of the sound RAM at
    the end. `build.sh ref` lifts Mednafen's step loop from a local copy (`MEDNAFEN=`) and writes
    them again.
- `checks/scsp/` checks the SCSP's voices against Mednafen's: 2,000 trials of one to four slots with
  random registers over random sound RAM, 3,000 samples each, with register writes and key offs
  along the way. The effect DSP is left out.
  - `digests/` holds a digest of each trial's samples. `build.sh ref` builds Mednafen's SCSP from a
    local copy (`MEDNAFEN=`) and writes them again.
  - About 40 % of the trials differ (NOTES.md, the SCSP). The baseline holds the count and a hash
    of each trial's outcome.
- `checks/vdp1/` checks the VDP1's drawing against Mednafen's and Ymir's: 860 command lists in 172
  classes, five of each, drawn into a framebuffer from random registers, VRAM and framebuffer. It
  runs on x64 only: the drawing is the same C on every host. The runner links the whole core,
  built from a copy of `yabause/src`.
  - `vdp1check.py` makes the states (about 650 MB, once, in `$CHECKS_OUT/vdp1/states`), runs them
    and compares. Its `cmp`, `show` and `list` commands look at one state.
  - `digests/` holds both references' digest of each framebuffer. `build.sh ref` builds their
    runners (`MEDNAFEN=`, `YMIR=`) and `vdp1check.py digest` writes the digests again.
  - The summary counts the lists drawn as both references, those that differ where they agree,
    and those where the references differ.
- `checks/vdp2/` checks the VDP2's pictures against Mednafen's and Ymir's: seven groups of 150
  random fields (`gen.py`, within what the VDP2 manual allows), each group with its features on
  half the time. It runs on x64, and on a64 for the NEON compositing; both give the same line.
  - A picture is compared at 5 bits a channel, on the dots where the references agree. `digests/`
    holds, for each state, its own hash, those dots and a hash of the references' picture on them.
    `build.sh ref` builds the references' runners and `vdp2check.py digest` writes the digests.
  - The summary gives, by group, the fields that differ, those where the references differ, and
    those with no reference picture, then a hash of every dot of Yabanjin's pictures.
  - It needs NumPy.

## Environment switches

The core reads these from the environment, for tests and measurements. None is needed to play.
Each is read once. The ones marked **moves results** change pictures, sound or timing: two runs
compare only with the same set.

**SH-2 recompiler**

| Switch | What it does |
|---|---|
| `YAB_SLICE_TENTHS=N` | The SH-2s' turn, in tenths of a line (5). **Moves results** |
| `YAB_DYNAREC_IDLE=0` | No idle-loop skipping. **Moves results** |
| `YAB_DRC_STUBS=1` | Every cycle check through its stub |
| `YAB_DRC_JUNK=1` | Junk in host registers where they are undefined, to find reads of them |

**Sound**

| Switch | What it does |
|---|---|
| `YAB_M68K_THREAD=0/1` | The sound thread off or on, over the core option. **Moves results** |
| `YAB_M68K_WAKE=N` | 68000 entries queued before the sleeping sound thread is woken (16) |
| `YAB_SCSP_LINE_WAKE=N` | Lines queued before the sleeping sound thread is woken (4) |
| `YAB_M68K_SPIN=N` | Polls of an empty queue before the sound thread sleeps (0) |
| `YAB_M68K_THREAD_BATCH`, `YAB_M68K_THREAD_LOG` | The sound thread's scheduling class; its log |
| `YAB_SCSP_QUEUE_CHECK=1` | Each queued step checked against the step run in place |
| `YAB_SCSP_SAMPLE_STEP=0/1` | Each sample made after its 68000 chunk, over the core option. **Moves results** |
| `YAB_68K_IDLE=0/1`, `YAB_68K_IDLE_LOG=1` | The 68000's idle-loop skipping, over the core option; its log. **Moves results** |
| `YAB_SCSP_DSP_JIT=0`, `YAB_SCSP_DSP_JIT_LOG=1` | The sound DSP interpreted (ARM64); a line at each recompile, with the samples interpreted before it |
| `YAB_SCU_DSP_JIT=0`, `YAB_DSPJIT_CHECK=1`, `YAB_DSPJIT_LOG=1` | The SCU DSP interpreted (ARM64); compiled code checked against the interpreter; a log |

**Video**

| Switch | What it does |
|---|---|
| `YAB_BAND_WORKERS=N` | Drawing workers, 0 to 3 (3) |
| `YAB_BANDS=N`, `YAB_BAND_STEAL=0/1` | The bands a frame is cut in, up to 8 (a band a worker); the emulation thread draws the bands no worker has begun (off) |
| `YAB_BAND_TEST=N`, `YAB_BAND_MAJOR=1` | Layers drawn in bands of N lines, one after another; composited band by band |
| `YAB_VDP1_SPLIT=0/2` | VDP1's list split across two threads: off, or every frame |
| `YAB_VDP1_LAZY=0` | A skipped or hidden frame's VDP1 list drawn at once, not when a shown frame needs it |
| `YAB_VDP1_EVERYFRAME=0/1` | VDP1 drawn every frame, over the core option. **Moves results** |
| `YAB_VDP1TIME=0/2`, `YAB_VDP1TIMED=0` | VDP1's draw-time model off, or on for every list; the list's end not timed. **Moves results** |
| `YAB_QUADREV=0` | Quads never drawn reversed |
| `YAB_EXACTSKIP=0/2`, `YAB_SPRREUSE=0/1/2`, `YAB_LNKEEP=0/1/2` | Skipping unchanged frames and unchanged display-off pictures, reusing the sprite layer, keeping unchanged lines: off, on with counts, or checked against drawing |
| `YAB_SNAPSHOT_VERIFY=1` | The render threads' register snapshots checked |
| `YAB_VDP1LOG=file`, `YAB_VDP1LOG_CHG=1`, `YAB_VDP1LOG_FRAMES=a-b` | VDP1's lists logged |
| `YAB_VDP1_STATS=1` | VDP1 thread counts at exit, and the bands the emulation thread drew |

**Threads**

| Switch | What it does |
|---|---|
| `YAB_AFFINITY=1-4` | Threads pinned to cores, for two-core devices |
| `YAB_WORKER_NICE=N`, `YAB_WORKER_NICE_MASK=bits` | The workers' nice value; which threads get it |
| `YAB_WORKER_BATCH=0/1` | The render threads' batch scheduling |
| `YAB_CHD_AHEAD=0` | No read-ahead of CHD hunks |

**Measurement and tests**

| Switch | What it does |
|---|---|
| `YAB_PMU=preset` | CPU event counters by section (Linux) |
| `YAB_PROF_TRACE=file:first:frames`, `YAB_PROF_FRAMELOG=file`, `YAB_PROF_SKIP=N` | A timeline trace; a line a frame of each section's time; frames left out |
| `YAB_SESSION=timing/full`, `YAB_SESSION_FILE=file`, `YAB_DEV_STATS=1` | The session log, over the core option |
| `YAB_LOAD_STATE=file` | A state loaded once, at the first frame |
| `YAB_CDLOG=1` | The CD block's commands logged |
| `YAB_CRASH_TEST=F`, `YAB_STALL_TEST=F` | A crash, or a stall, at frame F, for the crash log (`make DEV=1`) |
| `YAB_DMA_TEST=direct:N/indirect:N` | A damaged SCU DMA, for the safety checks (`YAB_SAFETY_TEST` builds) |
| `YAB_CART_FILL=1` | The cartridge RAM filled before a save (`YAB_SAFETY_TEST` builds) |

libretro-common's own (`RTHREADS_*`, `RETRO_*`) are read by its threads and file code.

## What Yabanjin changes from Yabause, by chip

Each commit says what it changes, why, and what was checked.

**SH-2 recompiler**
- Counting idle loops are skipped on the slave only.
- A polling loop that calls a subroutine yields only while the subroutine is empty. Otherwise it
  goes on through an external link into a block that starts at the loop's top, with the cycles the
  branch took off for the old block added back.
- TRAPA keeps the lowered r15.
- A write to SR lets a pending interrupt in.
- The register tables are sized for every register.
- A TRAPA or a branch in a delay slot ends the block.
- A block's decoding can't back up to a branch target forever.
- A jump into another branch's delay slot assembles the slot's own instruction.
- SLEEP branches on the flags of its own cycle count.
- SH-2 cache effects are modelled per game: Astal, Dark Savior, Dragon Force II, Fighters Megamix.
  - Fighters Megamix: the master's first input capture after SSHON reaches the slave at the end of
    the master's turn. The game rebuilds the slave's command list straight after that wake-up.
    Mednafen's slave, slowed by its cache refills, reads the list after the rebuild.
  - A save state (SH-2 chunk version 3) holds whether that capture is still to come.
- The frame loop is in C on every backend (`YabauseDynarecOneFrameExecC`). Each SH-2 runs five
  tenths of a line before the other, and no turn crosses the start of the line's last tenth, where
  HBlank-IN comes.
- Each SH-2 keeps one time account between its slices (`struct DynarecTime`, `yab_time`). A slice
  that wakes the other CPU ends early and puts its leftover cycles there. The bus waits of slow
  reads, which C handlers can't add to the cycle register, are owed there. The slice's end settles
  the account (`DynarecFRTExec`), and a save state holds it.
- A block may spill the cycle count to `master_cc` or `slave_cc`. The wake-up check after a word
  write then reads and sets the count there, on every backend.
- Compiling costs a frame when a game loads new code, so the passes avoid needless work. Each
  change gives the same code, byte for byte.
  - Register allocation finds the jumps to an instruction from a table per block (`ba_first`).
  - The clean and dirty pass (`clean_registers`) tests all host registers at once. Each map is
    packed a byte a register, and the tests give a bit per register (`rm_eq`, `rm_g`, `rm_same`).
  - The pass that culls unused host registers (`cull_unused_regs`) uses the same masks. It looks
    up a register's next mapping (`get_reg`) only for a register still needed.

**SH-2 recompiler: code the game writes over**
- A store of the value already in RAM leaves compiled code alone.
- A store that changes a data word in a page of code is made by the store's stub, and the page
  stays protected. The stub asks `store_code_test` whether a block was compiled from the word:
  the mark is per 4-byte word (`cached_code_words`). Only a word of code goes on to
  `invalidate_addr`.
- A byte store a stub sends to C goes straight to the sound RAM handler when its address is
  sound RAM in a page with no code (`sound_ram_byte`). It skips DynarecCacheWrite, which watches
  work RAM only, and the memory map.
- The linker takes a dirty block from the hash table before it walks the page's list.
- Code the game rewrites is invalidated block by block. A changed word takes out only the blocks
  that hold it.
- A page loses its protection whole when its code words change more than 64 times a frame. Such a
  page stays unprotected for a second.
- During that second, its blocks compare their source on entry. A dirty block that is found moves
  to the head of its list. This serves Burning Rangers' 3D routines.

**SH-2 recompiler: checks**
- It is checked against Mednafen and Ymir with `checks/sh2`, on all four backends. The checks
  cover:
  - delay slots as the chip runs them: RTE, PC-relative loads, a MAC's sum, PR and SR in slots;
  - register jumps;
  - cycle counts and block links;
  - constants.
- There are stress modes for testing: `YAB_DRC_JUNK` and `YAB_DRC_STUBS`.

**The x86-64 backend** (`assem_x64.c`, `linkage_x64.s`), for Linux PCs
- It is the ARM64 backend with x86-64 instructions, behind the same interface. The interface is
  `DRC_64`, defined by `assem_arm64.h` and `assem_x64.h`.
- So the shared code takes the same paths on both hosts. It allocates the same registers. It
  compiles the same blocks with the same cycle counts. A difference between the two hosts can only
  come from an emitter.
- The allocator's registers 0 to 12 map to x86-64 registers like this:

  | Allocator | x86-64 |
  |---|---|
  | 0 | rax |
  | 1 | rsi |
  | 2 | rdx |
  | 3 | rcx |
  | 4 | rbx |
  | 5 | rbp |
  | 6 | r12 |
  | 7 | r13 |
  | 8 | r14 |
  | 9 | r8 |
  | 10 | r15, the cycle count |
  | 11 | none |
  | 12 | r9 |

- r10 is the temporary. rdi and r11 are the code generator's scratch.
- x86-64 has six callee-saved registers, where ARM64 lends the allocator nine. So `emit_call` keeps
  r8 and r9 around a call into C, and copies rax to rdi.
- The code buffer (16 MB) and `dynarec_local` are in the core's `.bss`, within 2 GB of each other.
  So jumps, calls and variable accesses are rip-relative. Host pointers into guest memory are 64-bit
  immediates. The core is a position-independent shared object with no absolute relocations.
- The shared code tests the flags only straight after `emit_cmpimm`, `emit_test`, `emit_testimm` or
  `emit_addimm_and_set_flags`.
- `emit_add`, `emit_addimm`, `emit_mov`, `emit_movimm` and `emit_zeroreg` keep the flags. They use
  lea and mov.
- `-DX64_FLAGCHECK` reports a conditional jump emitted on stale flags.
- The stack holds nothing of the generated code's. Its pointer is a multiple of 16 there, so calls
  into C need no adjusting.
- The master's slice end is a jump with the return address in r11. The slave's has it in r14.
- The 98 test games give the ARM64 build's pictures and sound. The stress modes and the SH-2
  check's programs give the same end states on both.

**The 32-bit backends** (`assem_arm.c`, `linkage_arm.s`; `assem_x86.c`, `linkage_x86.s`)
- They come from Yabadabadoo and keep its register layout. Each slice ends in the C frame loop, as
  on the 64-bit backends.
- 32-bit ARM builds its C as ARM code (`-marm`). Before ARMv6 it byte-swaps without `rev16`.
- 32-bit x86 has six registers for the allocator, so blocks often spill the cycle count to
  `master_cc` or `slave_cc`.
- No device runs them. `checks/run.sh arm` and `x86` check them, and the 98 test games give the
  x86-64 build's pictures and sound on both.

**SH-2**
- Cache data array reads return memory near the PC when no cache is modelled.
- Invalid opcodes stack their own address.
- The divider's overflow results are as Mednafen models them, and -2^31 is as Ymir and MiSTer's
  divider have it.
- -2^31 / -1 is worked out without the host's division, which traps on x86.
- The FRT and WDT run lazily.
  - Each slice's end adds its cycles to the CPU's timer clock and compares the clock with the
    reading of the next event: a compare match or an overflow.
  - A timer steps only when its event is due, or before the CPU reads its count or writes a
    register that moves the event.
  - The counts, flags and interrupts are those of one step per slice, at the same slice's end.
  - Save states keep their layout: a save brings the counts up to the clock, and a load starts
    the timers from it.

**SMPC**
- The clock is the host's time.
- A peripheral-only INTBACK answers at once.
- The clock change keeps its VBlanks pending.
- SSHON leaves a running slave alone.
- SYSRES resets the system.
- OREG31 holds the command run, for every command, as Mednafen's SMPC does.
- The 6Player works as Sega's:
  - It reads as connected whatever is behind it.
  - Each port counts its own players.
  - Port 1's Auto turns it on for a disc whose boot header lists it.

**SCU**
- Timer 1's mode bit.
- The DSP's DMA steps, in the read and count-from-RAM forms.
- The DSP's conditions, accumulator, MVI and counters are as Mednafen has them.
- The DSP's idle loop is not interpreted. The rest of it runs with fewer writes and branches.
- DMA addresses are 27 bits. Copies and fills are exact to the byte.
- A DMA off the A, B and C buses, or within one bus, copies nothing.
- Immediate DMA ends after the transfer's time. That time is counted in tenths of a line, and the ends
  come at the end of the SH-2s' turn.
- Interrupts reach the master one at a time. The rest wait in IST under IMS.

**SCU DSP recompiler**
- On ARM64 hosts the DSP's programs are recompiled (`scu_dsp_a64.c`). Its encodings are in
  `a64_emit.h`.
- Each program has one compiled body, with an entry point per PC.
- The eight most recent programs are kept, by their contents. `scu_dsp_prog_gen` counts the writes
  to program RAM.
- The state stays in `ScuDsp`. It is loaded into host registers on entry. It is stored at every
  exit, and before every call into C. Those calls are the DMA commands, END and ENDI.
- The data RAM's counters and the banks' addresses are in host registers as well, and so are the
  flags, unpacked: they are worked out where they are read, and packed at an exit or a call.
- So the interpreter can take over at any instruction boundary. It takes over in these cases:
  - a step with SCU DMA active;
  - a jump pending on entry;
  - a jump in a delay slot;
  - a counter written out of range;
  - an opcode the compiler doesn't know.
- Each instruction costs one step of the slice's budget, as in the interpreter. The idle loop ends
  the slice, as in the interpreter.
- The interpreter stays the reference. Three switches go with it:
  - `YAB_DSPJIT_CHECK=1` runs each run of compiled code again by the interpreter and reports
    differences.
  - `YAB_SCU_DSP_JIT=0` turns the recompiler off.
  - `YAB_DSPJIT_LOG=1` logs each compile.
- Speed on the ARC-S at 1.104 GHz, in ms a frame:

  | Scene | Interpreter | Recompiler |
  |---|---|---|
  | Grandia's movie | 16.69 | 10.68 |
  | A Marvel vs. SF fight | 17.61 | 16.21 |
  | An X-Men vs. SF fight | 15.11 | 13.65 |

- With the counters and the flags in registers, against the same build without (plain -O3, the bench's
  first 4,200 frames): Grandia 7.34 ms for 8.18, Marvel vs. SF 7.89 for 8.05, X-Men vs. SF 7.62 for
  7.73, Virtua Racing 4.76 for 4.78.

**CD block**
- The drive follows Mednafen's model (`cs2drive.c`):
  - It is a state machine on the drive's own clock.
  - Seeks are timed by their distance.
  - A sector is read in one period and handed on in the next.
  - The periodic report comes after each sector.
  - CD audio is clocked by the drive.
- Periodic reports wait for the response.
- Initialize with bit 0 resets the CD block's software and sets its end flags.
- The auto region prefers Japan, the USA or Europe over a minor first region.
- The file system's scope is as Mednafen answers it.
- Get CD Device Connection (0x31) returns the connection, as Mednafen's does.
- A 0 written to HIRQ's DCHG clears the disc change, as Get Hardware Info does.
- Its registers answer at every mirror of their addresses, in 16 and 32 bits. The data port gives the
  transfer in hand, information or sectors (`Cs2DataReadWord`, `Cs2SectorRead`).
- The low-level CD block (its SH-1) is removed.
- A zipped disc's members are read by the zip's central directory and checked against their CRC-32.
  A missing or damaged track fails the load.
- A CHD's track list is checked: 99 tracks at most, each field within its buffer, and whole frames
  in a hunk.
- A CHD is read ahead (`cd-libretro.c`). A hunk (8 sectors in chdman's CD images) is decompressed whole. After
  the CD block reads from hunk h, a worker decompresses hunks h+1 to h+3 with a handle of its own.
  - A stream then finds its next hunk ready, and the emulation thread skips the decompression
    (1.1-1.4 ms a hunk on the RK3566) and the reads from the card (17-19 ms a hunk in Grandia's opening movie).
  - The bytes are the same as without it, and the CD block keeps its own timing.
  - After a seek the emulation thread reads the hunk itself, and the worker moves to the new place.
  - It takes 3 hunks of memory and the handle's 0.5 MB.

**VDP1**
- Every list is timed. Its status changes at the first HBlank. Its draw end comes at its modelled
  end.
- A plot-triggered list that never ends reports no draw end.
- The timing model steps a quad's edges by quotient and remainder, without dividing. A quad inside
  the clip area is summed in integers. Its times are the same, bit for bit.
- Coordinates are as the chip reads them:
  - corners are 13 bits signed;
  - clipping is 13 bits unsigned;
  - the local origin is 11 bits signed.
- These are as the chip draws them: the command list's links and wrap, zoom points, 64- and
  128-colour dots, Gouraud shading, lines and texture steps.
- Under high speed shrink an end code is not drawn, and ends no line (Mednafen). Fighting Vipers ends
  its fence posts' rows with them.
- Gouraud shading counts as the chip does, in whole steps (Mednafen's stepper): each edge moves its
  levels on as it moves, each line once a step along its major axis, the dot a minor step adds
  taking the next step's levels. Each line's levels are worked out with its walk
  (`Vdp1ShadeLine()`, `vidsoftquad.c`), so a quad's lines can be drawn in any order. A polyline's
  sides go A to B, B to C, C to D and D to A, each from its start's table entry.
- A texel through a colour lookup table is transparent by its code (0), not its colour: a colour of
  0 from the table is drawn, and shaded.
- Shading and half luminance keep the dot's top bit. A palette dot stays a palette index with its three
  5-bit parts shaded: libyaul's vdp1-uv-coords maps a texture that way.
- MSB-on sets the top bit of each dot the command draws, a colour-0 dot drawn for SPD included, and
  writes nothing else. Need for Speed dims its menu items with such polygons.
- The mesh tests a dot's coordinate before double interlace halves it, so the two fields make one
  checkerboard (Mednafen). Virtua Fighter 2 draws its shadows so.
- VDP1's two drawing threads split a list by rows. Each kind of list, by its draw mode (PTMR) and
  whether it erases, keeps its own drawing time and balance row (`Vdp1ListKind`, `vidsoftvdp1.c`).
  Burning Rangers draws a small list, then its scene, every frame: both are split.
- Framebuffer reads are 32-bit.
- The erase window stops before X3.
- In the automatic mode the frame change erases, with or without a list to draw (PTMR 0 or 1).
- The VBlank erase is decided at VBlank-OUT, from VBE at either end of the VBlank. That is before
  the frame change and its list.
- Its registers start at zero.

**VDP2**
- The line scroll table steps from line 0.
- A manual frame change ends VDP1's frame status (CEF) at VBlank-IN or VBlank-OUT, wherever it is
  taken.
- The sprite layer's priorities and colour calculation condition and ratios are read per line.
- Rotation is worked out as Mednafen does it: the per-line terms with ten bits of fraction in 32 bits,
  a dot's position unsigned with 22 bits of whole dots, so one far outside the map is outside it
  (`Vdp2RotSum()`, `Vdp2RotCoord()`, `vidshared.h`). With coefficients per dot (a VRAM bank set to them
  or colour RAM), one read from another bank is 0; with none set, the line's serves every dot, in
  every coefficient mode.
- A window's rows are a latch on the line counter (Mednafen): it opens on the line equal to its
  start and closes after the line equal to its end. An end it never meets leaves it open into the next
  frame; an end before its start leaves it shut (`Vdp2WindowRows()`, `vidshared.c`).
- Extended colour calculation and gradation are as Mednafen has them, line by line, in normal
  resolution (`TitanSetLineExcc()`, `titan.c`). Extended: the second screen's colour is mixed half and
  half with the third's, or the line colour with the dot under it. Gradation: the second screen's
  colour is the chosen screen's line blurred over three dots, and line colour isn't inserted.
  On those lines the NEON compositor hands its fours with a blended dot to the full path, and after
  one skips the next 32 dots.
- Line colour is mixed only into a dot that takes part in colour calculation, in the add mode too.
- A colour calculation ratio of 0 mixes 31 to 1: its dots' alpha is 62, apart from the mark (63) of a
  dot without colour calculation (`VidsoftRatioAlpha()`, `vidsoftpriv.h`).
- A screen's special colour calculation acts only with its colour calculation on. A dot it, or the
  colour calculation window, keeps from mixing still carries its ratio with the second screen's ratios
  (`VidsoftAlphaOff()`, `vidsoftlayer.c`): the dot over it reads its ratio from it.
- A screen's line colour insertion (LNCLEN) is read per line when it changes inside the display. RBG0
  takes the frame's.
- The blend mode (CCCTL bits 8 and 9) is per line when it changes inside the display.
- Rotation coefficients come from colour RAM when CRKTE is set.
- It is checked against Mednafen and Ymir (`checks/vdp2`). The checks cover:
  - NTSC's 224 and 240 lines;
  - RAMCTL read back;
  - NBG2 and NBG3 a cell late;
  - line scroll by entry;
  - rotation in ten bits of fraction, and its screen-over modes;
  - scroll fractions in 1/256 dot;
  - shadows;
  - 2,048-colour transparency;
  - blends in 32nds;
  - the colour offset after colour calculation.

**VDP2: drawing**
- Pictures are drawn in bands of lines by three workers. Each worker draws and composites its band
  while the emulation goes on.
- The frontend can hide a frame (`GET_AUDIO_VIDEO_ENABLE`). A hidden frame's screens are neither
  drawn nor composited (`Vdp2PictureShown`).
- VDP1's lists are kept, as under frameskip. A list is drawn when a shown picture or the CPU needs
  its framebuffer (`VIDSoftVdp1LazyCall`). The list a frame likely shown needs is drawn during the
  frame before it. The guess follows the frontend's turns of hidden frames.
- A field of a woven interlaced screen is drawn all the same too: the next picture holds its lines.
- A picture made with the display off shows the back screen alone. When that is one colour, its rows
  are filled without compositing (`TitanBackOnlyDot`, `TitanBackOnlyFill`), in the per-pixel path's
  setups too. Once the whole picture holds the colour, it is not handed over again while unchanged,
  and the frontend shows the last one (`Vdp2PictureRepeat`, off with `YAB_EXACTSKIP=0`).

**SCSP**
- There is one sound model, and it works per sample. It is d356's, as YabaSanshiro 1.20.55 brought
  it.
- It is made to agree with Mednafen's. That includes its levels and its output stage (DAC18B, the
  27/32 analogue stage).
- The MIDI output sends a byte every 14 samples, as Mednafen's, so its buffer empties. Programs print
  messages there and wait for room.
- A sample is finished with all 32 slots in it. Their writes to the sound stack alone wait for the
  next sample, as on the chip.
- The envelope bypass (slot register 5, bit 15) and the CPUs' writes to the sound stack (0x600-0x6FF)
  are modelled.
- These are as the chip: loops, noise, FM, the sound stack, the slot monitor, the key-on
  sample and the envelope's edges.
- Silent slots skip their stages.
- A sample in which no slot modulates (MDL 4 or less) runs each slot's stages in one go, and writes
  the sound stack around them as the pipeline does (`generate_sample`). A sample with modulation
  keeps the pipeline.
- The effect DSP is bit for bit as Mednafen's: the CD inputs 8 bits up, a 26-bit accumulator, signed
  ADRS, and MIXS wrapping at 20 bits.
- The effect DSP is decoded once per program, the same on either byte order. On ARM64 hosts it is recompiled (`scsp_dsp_a64.c`).
  - A changed program is interpreted until it has run 128 samples unchanged, then recompiled. A
    driver writes its program over many samples. Recompiled at each change, Virtua Fighter 2's
    opening takes 41-50 recompiles, about 30 ms, in each of five frames on the RK3566. The
    interpreter and the recompiled code give the same results.
- The chip makes a sample every 256 cycles of the 68000. With the core option Sound Sample Timing on
  Sample, the default, each sample is made after the 68000 chunk it falls in. On Line, a line's
  samples are made at its end. With the sound thread, the samples' places ride in the entries the
  chunks already queue (`scsp.c`, "A line's samples among the 68K's chunks").
- With the core option Sound CPU on Second Core, a second thread runs the 68000 and the timers,
  and makes the samples behind them (`scsp.c`, "Sound queue").
  - The samples are made from a sound RAM and slots of their own. Each write a CPU makes is queued
    for them, in order with the lines.
  - Byte writes to adjacent sound RAM addresses, rising or falling, are queued as one entry
    (`sq_run`): a fill when the bytes have one value, else up to 64 bytes with their data. The
    entry goes in before anything else is queued or waited for, before each 68000 chunk and at
    the end of each queued 68000 entry. A clear of sound RAM a byte at a time (Virtua Fighter 2,
    Fighters Megamix) so takes an entry or two a line, against one a byte (about 117,000 a frame)
    without the runs.
  - The queue's head and tail are on cache lines of their own. The queuing side reads the tail
    again only when the queue looks full.
  - The emulation thread waits for the 68000 before it touches sound hardware. It waits for
    samples only at the frame's end, and where a CPU reads what the samples' side makes: the
    slots' output stack, the effect DSP's data registers and the sound RAM the effect DSP writes.
  - The slot monitor of a slot a driver polls is stepped beside the 68000 (`scsp_monitor_step`),
    so its reads wait for nothing. The effect DSP's coefficients, addresses and program are read
    from the CPUs' copy.
  - Once the sound side has interrupted the main CPUs, the 68000 and the timers run on the
    emulation thread while MCIEB has a bit set, in step with the main CPUs. The thread then makes
    the samples alone.
  - The sound is the same as with the option off, but for an interrupt raised from the queue
    (NOTES.md, Sound). `YAB_SCSP_QUEUE_CHECK=1` compares the two sides after every line.

**68000**
- Musashi's BCD and division flags, and its short branch of displacement 0xFF.
- Upstream Musashi's later fixes that apply: STOP and the cycles of TRAP, CHK, TRAPV, division by
  zero and unimplemented opcodes; SR set from outside takes no interrupt; a slice ended early
  reports what it ran. NOTES.md says which were left out, and why.
- MULU and MULS take the manual's time: 38 cycles and 2 for each 1 bit (MULU) or 01/10 pair (MULS)
  of the operand.
- DIVU and DIVS take a time by the operands, counted as Mednafen counts it.
- TAS, CHK's trap, the long ALU forms, the bit operations on a register and the immediate operands
  take the 68000's cycles. SingleStepTests' 680x0 set checks them (NOTES.md says where it differs).
- A divide by zero keeps its divisor's fetch time and clears N, Z, V and C.
- Its address space is as Mednafen's: nothing at 0x80000-0xFFFFF, and a halt above 0x1FFFFF.
- Idle loops are skipped. That includes a driver that polls the slot monitor. The skip is exact
  against a run in full.
- A write to sound RAM from the SH-2s or a DMA is checked first against the span of every learnt
  loop's code. Only a write inside it looks at the loops one by one.

**Save states and saves**
- A state keeps the sound chip's whole state, with where the sound frame is, the frame's samples
  made so far and the 68K's carried cycles. A state loaded into a fresh core hands out the same
  samples at the same frames as the run that saved it.
- The state's header is version 4: the signature, the byte order, the version and the size. The
  VDP1's timing section ends the state.
- Each section has its own version, and most load their older versions too. The sound section is
  at 10 and loads 7 to 9. The SH-2s' is at 3. The SH-2's pending-interrupt count and the saved picture's size are checked. The
  picture is skipped at load.
- The CD block's flags are kept as bytes, so a state reads the same on either byte order.
- A state belongs to the build that wrote it. A state from an earlier format is refused. No build
  promises to load another's.
- Backup RAM is written a second after the game writes it, atomically.
- `retro_reset` resets in place.

**Memory**
- The CD block's SH-1 and its 1 MB of buffers are gone.
- Some buffers are kept for the next game: Titan's, the recompiler's code buffer and its memory
  map. They give their pages back between games.
- The render threads end at unload.

**libretro**
- The disc list is emptied on unload.
- An `.m3u` lists a game's discs. They are swapped through the disc control interface.
- Each listed game gets the cartridge it needs, by product code, and by title too where
  Mednafen's database checks it (the Real Bout demo's code is also libyaul's). ROM cartridges come
  from the system folder. RAM sizes come from Mednafen's and Ymir's databases.
- Dark Savior draws VDP1 every frame.
- There is a Deinterlacing option (Weave, Bob).
- The picture is handed over as XRGB8888 (`USE_RGB_888=1`, the default). The VDP2's colour
  calculation keeps 8 bits a channel, so dark fades and shadows keep their steps. `USE_RGB_888=0`
  builds the RGB565 output.
- There is a 6Player option per port.
- The left stick also works as the D-pad, on the Saturn pad and on the ST-V's controls: an axis
  past half its travel presses that direction.
- The disc drive's seeks and data reads light LED 1 of libretro's LED interface. A streamed play is
  left out.
- There is no read-error light: dumps are expected to be good.
- There is no load percentage: a game never says how much it will read.

**ST-V**, Sega's arcade Saturn
- A MAME-format zip is found in Mednafen's game table by its files' names and sizes. Where sets
  share a name, the CRC-32 of a first file's first 0x80 bytes decides.
- Modelled: the cartridge ROM, the I/O board, the EEPROM, Radiant Silvergun's protection
  counter and the 315-5881.
- The 315-5881 (`stv5881.c`, from MAME's code) decrypts and decompresses data from the cartridge
  ROM. A game writes a sub-key and an address to registers at 0x04FFFFF0, then reads the data port
  at 0x04FFFFFC; each 16-bit read takes the stream's next word. The game keys are MAME's. It is in
  Astra SuperStars, Final Fight Revenge, Steep Slope Sliders, Tecmo World Cup '98 and Elan Doree.
- Decathlete's 315-5838 is not modelled.
- The cabinet's BIOS is chosen by area, from `stvbios.zip`.
- The EEPROM holds the cabinet's settings and the game's high scores. It is kept in the save
  folder as `<game>.eep`, 64 big-endian words. Without one it starts as a cabinet set up for the
  game would hold it. It is written a second after the game changes it, as backup RAM is, and at
  the end, through a temporary file renamed over it. Save states leave it out.
- Save states hold the cartridge protection's state in an `STVC` block after the last section.
  Older states, without one, load with the protection as reset.
- After a state load, the sound side's reset lines and the EEPROM's lines come from the loaded SMPC
  port registers.
- The cabinet's controls come from the RetroPad. The coin is on Select. Test and Service are on L3
  and R3.
- Vertical cabinets are turned a quarter left.

**Software renderer: its files**
- `vidsoft.c` is the frame: start and stop, the VDP2 frame's start, screens and end, the picture's
  size.
- `vidsoftvdp1.c` draws VDP1: the framebuffer mode, its two drawing threads and the lists they are
  given, lines and quads, the erase, the frame change, the CPU's framebuffer access.
  `vidsoftquad.c` draws a quad's lines last first.
- `vidsoftlayer.c` draws the VDP2 screens: NBG0 to NBG3, RBG0, the back screen and the line colour
  screen. `vidsoftkeep.c` keeps a layer line whose inputs are those of the last field.
- GCC sizes its inlining by the file. Four per-pixel helpers are always inline (`VIDSOFT_INLINE`):
  `Vdp2ColorRamGetColorCM`, `DoColorOffset`, `Vdp2FetchPixelCN` and `Vdp2FetchPixel`. Without it,
  35 calls to per-pixel helpers in `vidsoftlayer.c`'s loops stay out of line.
- `vidsoftsprite.c` draws the sprite layer from the VDP1 framebuffer. `vidsoftsprite8.c` is its loop
  for the 8-bit framebuffer. Its lean loop also takes a layer with the sprite window on (SPCTL bit 4)
  that its own window doesn't use.
- `vidsoftthread.c` has the VDP2 threads, the band workers. With fewer than four cores, or the
  thread option under 4, the layers are drawn and composited on the emulation thread.
  - A frame's bands are claimed. A worker takes its own, then any other not begun.
  - With `YAB_BAND_STEAL=1` the emulation thread draws the bands no worker has begun once it waits
    for the picture.
- `vidsoftpriv.h` holds what these files share. A per-pixel helper that more than one file draws
  with is inline there.
- `titan/titan.c` composites the screens into the picture.
  - A scroll screen's line with no dot gets a priority bound of 0 (`VidsoftLineEmpty`). The fast
    compositor (`TitanRenderLinesSimplified`) leaves such lines out of each dot's walk. The full
    compositor sorts them after every line with a dot.
  - In the full compositor (`TitanLineM`) a dot where no screen has one takes the back screen's
    with no row walked, unless the back dot takes part in colour calculation, is a line screen dot
    or a shadow, or an extended colour calculation is on. The text screens of Parodius's intro,
    VDP2 under qemu-ppc: 23.8 M to 14.9 M instructions a frame.
  - On ARM64 it does eight dots at once with NEON, every row compared with no test from dot to dot,
    and one test a row to stop once no row left can come on top (`TitanMix8`). Frames that the fast
    compositor (`TitanRenderLinesSimplified`) takes elsewhere take this path there. ARC-S at 1.104 GHz,
    the drawing workers' time against the scalar loops: Metal Slug -40 %, Burning Rangers -23 %,
    Daytona -12 %, VF2 -6 %, Fighters Megamix -4 %; Panzer Dragoon Saga +3 % (within the runs'
    spread).

**Build**
- Strict aliasing is off and floating point is IEEE (no fast math), so a build repeats a run.
- The ARC-S build is tuned for the Cortex-A55.
- The crash log and stall handlers are only in `DEV=1` builds.
- Yabause's desktop leftovers are gone: the movie recorder and frame advance, the game info reader,
  the COFF and ELF loader, the SH-2 tracer, the first profiler, the on-screen messages (OSD), the
  NetLink and Japanese modem cartridges, the debug interpreter and the desktop debuggers, the SH-2
  disassembler, and the functions no build calls. Musashi is kept whole.
- `make DEBUG=1` builds with `-O0 -g` and Yabause's log lines (`LOG`). Each line goes to the
  frontend's log at its debug level, as `CHIP file.c:line: text`, or to stderr when the frontend
  gives no log. A line repeated in a row is counted, not repeated. `DEBUG_LOG="cd scsp vdp1 vdp2
  smpc"`, or any of them, adds those chips' own lines. A release build has none.
- A `DEBUG=1` build also has the options Show NBG0 to Show RBG1 and Show Sprites. Each hides that
  layer from the picture only: VDP1 draws and the game runs as ever.
- The emulator calls the libretro port by name, through `yui.h`, for sound, input and errors. The
  68000 is Musashi, called by name. No list of cores is searched at start.
- The SH-2s run on the recompiler alone, called by name. Yabause's SH-2 interpreter is gone, with
  its tenth-line frame loop and its time-slice option. The interrupt queue is `SH2SendInterrupt`
  in `sh2core.c`.
- Yabause's emulated BIOS is gone, with the recompiler's hooks for it and its quick loader. A game
  starts on a real BIOS, and without one the core shows a screen that asks for it.
- One table remains, for a choice made at run time: `Cs2Area->cdi` is the disc image reader
  (`ISOCD`) or the reader with no disc (`DummyCD`: ST-V, or a disc that fails to open).
- The software renderer is the only one, called by name (`vidsoft.h`). The CPU reads and writes
  the VDP1 framebuffer through it.
- Frameskip leaves out only the backgrounds (VDP2) of a skipped frame. VDP1 runs every frame and
  draws what a shown frame needs, so a shown frame is the one a run without frameskip shows.

Plans and known issues are in [README.md](README.md). What is known about each open problem is in
[NOTES.md](NOTES.md).

## Building for the ARC-S

With RikuGame's plastron build volume and builder image:

```sh
docker run --rm -u "$(id -u):$(id -g)" -v plastron-work:/work:ro -v "$PWD":/src plastron-builder \
  sh -c 'cd /src/yabause/src/libretro && P=/work/output-arcs/host/bin/aarch64-buildroot-linux-gnu &&
         make -j"$(nproc)" platform=arcs CC=$P-gcc CXX=$P-g++ CC_AS=$P-gcc AR=$P-ar'
```

The core is `yabause/src/libretro/yabanjin_libretro.so`. Its core info file,
`yabanjin_libretro.info`, is beside it.

A plain `make` in the same folder builds the core for the host:

- Where the compiler targets aarch64, it has the ARM64 SH-2 recompiler.
- Where it targets x86-64, the x86-64 SH-2 recompiler (Building for x86-64, below).
- Where it targets 32-bit ARM or x86, that recompiler.
- Elsewhere, the build stops: there is no SH-2 engine but the recompilers.

`make DEV=1` adds the development switches:

- the crash log, `yabanjin_crash.log` in the save folder. It holds the PC, the registers, and
  whether the crash was in recompiled code;
- the stall handler.

The cores played on the device are built with profile guidance (PGO) and link-time optimisation
(LTO). They are 4-11 % faster a frame in the heavy 3D games: Burning Rangers, Fighting Vipers,
Panzer Dragoon Saga and Virtua Fighter 2, at a fixed 1.104 GHz. LTO alone gains nothing.

A profile fits one source exactly. After any change, it is made again:

1. Build an instrumented core.
   - Run `make clean platform=arcs`. `make clean` removes only the objects of the build it is given,
     so it takes the build's own options.
   - Run the build above with `PGO=gen PGO_DIR=/src/pgo/o`.
2. Train it on the bench.
   - Put that core at `saturn/out/yaba-LABEL.so` in the workspace. In the bench's container, `/src`
     is that folder.
   - Run the workbench's `sat-bench.py run LABEL --qemu`. It runs every game: 98, in about an hour
     and a half on an Intel i3-12100F, with the four groups `sh2 cache`, `scu vdp1 vdp2`,
     `cd sound smpc` and `cart speed` side by side.
   - Each game's exit adds to `saturn/out/pgo/o`.
   - QEMU runs the same instructions as the device, so the counts are the device's.
   - The device itself does as well, slower and for fewer games. There, use `PGO_DIR=/tmp/pgo/o`,
     and run `mkdir -p /tmp/pgo/o` first.
3. Build with the profile.
   - Copy those .gcda files to `yabause/src/libretro/pgo-profile/o`. That folder is not tracked.
   - Run `make clean platform=arcs`, then the build with `PGO=use LTO=1`.
   - This tree must be at `/src`, as in the training build: the files are named after the object
     paths.
4. Run the bench against the plain build. It gives the same pictures and sound.

A small change outside the hot code can keep the old profile. A per-game list in `libretro.c` is
such a change. `CC="...-gcc -Wno-error=coverage-mismatch"` makes GCC fall back to its own estimates
for the functions whose lines moved, and warn which ones. Anything in the emulation itself needs a
new profile.

## Building for x86-64

In `yabause/src/libretro`, with the host's gcc on Linux:

```sh
make                    # clean: make clean
```

This builds `yabanjin_libretro.so` with the x86-64 SH-2 recompiler.
The SCU and SCSP DSPs run their interpreters here: their recompilers are for ARM64 only.

Speed on an Intel i3-12100F, in ms a frame (gcc 16, `-O3`, no PGO, every frame drawn):

| Game | ms a frame | Headroom at 60 fps |
|---|---|---|
| Burning Rangers | 1.16 | 14x |
| Panzer Dragoon II | 0.89 | 19x |
| Radiant Silvergun | 1.01 | 16x |
| Marvel vs. SF | 1.40 | 12x |
| X-Men vs. SF | 1.39 | 12x |

## Building for Android

With the Android NDK (r27c), from `yabause/src/libretro`:

```sh
$NDK/ndk-build -C jni APP_ABI=arm64-v8a APP_PLATFORM=android-24 -j"$(nproc)"
```

The core is `libs/arm64-v8a/libretro.so`. It has the ARM64 SH-2 recompiler (`DYNAREC 4` in
`jni/Android.mk`). The DSP recompilers turn on by themselves on AArch64.

To load it in RetroArch:

- RetroArch lists cores named `*_libretro_android.so`. It loads them only from its own `cores`
  folder.
- Android's Files app copies a core there through RetroArch's document provider.
- RetroArch's own browser does not see files another app put in shared storage.
- A core in `/data/local/tmp` or on the SD card cannot be executed.
- An `am start` intent then starts it. `-e LIBRETRO` names that file and `-e ROM` names a disc.

Checked on Android 16 (crDroid, Galaxy Tab A8): 60 fps, and Darius Gaiden at 240-280 fps in fast
forward.
