# Ports: x86-64 and Android

What the core needs to run with its recompilers away from the ARC-S, and the order to do it in.
The interpreter build (`DYNAREC=0`) already runs on any host; these are about the speed paths.

## x86-64 (desktop): the SH-2 recompiler

**Runs** (branch `x64`). In `yabause/src/libretro`, with the host's gcc:

```sh
make DYNAREC=2          # clean: make clean DYNAREC=2
```

builds `yabanjin_libretro.so` for Linux x86-64 with the SH-2 recompiler: a position-independent
shared object, no absolute relocations (`readelf -r` shows no `R_X86_64_32`), the recompiler the
default as in the ARM64 builds (`YAB_SH2_INTERP=1` for the interpreter). A plain `make` still
builds the interpreter alone.

- **What it is.** Not Ari64's x86-64 backend brought forward: `assem_x64.c` and `linkage_x64.s`
  are `assem_arm64.c` and `linkage_arm64.s` with x86-64 instructions. His backend addressed its
  globals and its code in absolute 32 bits, kept 4-byte hash table entries, and allocated six
  registers by x86's names; the shared code had since been written against the ARM64 one (calls
  with their first argument and their result in register 0, a scratch register, the cycle count
  kept across calls, DIV1 and MAC in fixed registers), and its x86 paths had not run since 2016.
  With the ARM64 backend's interface the shared code takes the same paths on both hosts
  (`DRC_64`, defined by `assem_arm64.h` and `assem_x64.h`), allocates the same registers and
  compiles the same blocks with the same cycle counts: what was fixed and checked on ARM64 holds
  here, and a difference between the two can only come from an emitter.
- **Registers** (`assem_x64.h`): the allocator's 0-12 are rax, rsi, rdx, rcx, rbx, rbp, r12, r13,
  r14, r8, r15 (the cycle count), none (ARM64's `&dynarec_local`; here everything is addressed
  from rip), r9; r10 is the temporary; rdi and r11 are the code generator's scratch. x86-64 has
  six callee-saved registers where ARM64 lends the allocator nine, so `emit_call` keeps r8 and r9
  around a call into C, and copies rax to rdi (the first argument; rsi, rdx and rcx are already
  the second to fourth).
- **Memory.** The code buffer (16 MB) and `dynarec_local` (the registers, the mini hash tables,
  `memory_map`) are in the core's `.bss`, the buffer made executable with `mprotect`, as on
  ARM64; code and variables are within 2 GB of each other, so jumps, calls and variable accesses
  are rip-relative, and host pointers into guest memory are 64-bit immediates. `MMREG` holds
  `memory_map`'s address.
- **Flags.** ARM64's emitters mostly leave the flags alone; x86's change them. The shared code
  tests them only straight after `emit_cmpimm`, `emit_test`, `emit_testimm` or
  `emit_addimm_and_set_flags`, and `emit_add`, `emit_addimm`, `emit_mov`, `emit_movimm` and
  `emit_zeroreg` keep them here too (lea and mov). `-DX64_FLAGCHECK` reports a conditional jump
  emitted on stale flags. The 98 games gave one place, SLEEP (`system_assemble` added its cycles
  with `emit_addimm`, then `emit_jns`), stale on ARM64 as well (an add that sets none), each host
  acting on what its own instruction before left. The add is `emit_addimm_and_set_flags` now
  (branch `sleep-flags`), and the 98 games give no report. The BIOS has a SLEEP, compiled in 27 of
  the 98 games, and Die Hard Trilogy three of its own.
- **The stack** holds nothing of the generated code's: its pointer is a multiple of 16 there, so
  calls into C need no adjusting; the master's slice end is a jump with the return address in
  r11, the slave's has it in r14. `verify_code` on a changed block and the BIOS hooks drop a
  return address, which a shadow stack (CET) would not allow; Linux turns none on by default.
- **Also needed:** the on-chip divider's -2^31 / -1 took the host's division, which traps on x86
  (`sh2core.c`); `make` rebuilding `sh2_dynarec.c` when a backend file changes.

**Checked** (2026-11-27, the workbench's `sat-bench.py run LABEL --pc` with `SATBENCH_PC_REV=1`:
the recompiler with a `--qemu` run's settings, save RAM blank, the clock in UTC):

- The 98 games against the ARM64 build's run under QEMU (`b1-def`): pictures (every 300 frames,
  dot for dot) and sound (a hash of every second) the same in all 98 (`x64-b1`; about ten minutes,
  two games at a time, where QEMU takes three hours). The seven pairs of `pairs.tsv`, one game
  after another in one process: the second game's pictures as when it runs alone. With
  experimental's 0.5.2 merged (the 68000's idle skip made exact, which changes ten games' sound):
  all 98 as the ARM64 0.5.2 build's run under QEMU (`pgo052`), pictures and sound (`x64-b2`).
  `experimental` with the 6Player, fast forward's hidden frames and SLEEP's flags merged
  (4d7624f1), built with `X64_FLAGCHECK`: all 98 as the ARM64 0.5.2 run with `state-fixes` (`sf98`),
  pictures and sound, no stale flags (`m4x64`); the 8 games whose discs list the 6Player, port 1
  on Auto, as the `multitap` branch's ARM64 run (`m4auto` against `mtap-auto`).
- The stress modes, the `sh2` group's six games: `YAB_DRC_JUNK=7` with `YAB_DRC_STUBS=1` as
  `b1-def`; `YAB_DRC_TINY=1` as the ARM64 run of that mode (`b2-tiny`).
- `sh2fuzz` with its runner built for the PC (`build.sh yabx64`, `YAB_NATIVE=1`): the 1,025
  hand-made programs, Ymir's 5,012 divider and 5,002 MAC vectors, and 80,000 random programs
  (64,571 the references agree on) as Mednafen and Ymir, on the interpreter and on the recompiler
  in one slice, in short slices and as the slave. One program differs, on the recompiler alone: it
  overwrites its own end marker and never ends, on ARM64 as here.
- The two recompilers against each other, 20,000 of those programs through both runners (ARM64's
  under QEMU, built from this branch): the end states (registers, memory, the number of slices)
  are the same bit for bit, the programs the references refuse included; one endless loop apart,
  which the runner's clock cuts where it finds it. Another 20,000 with `YAB_DRC_JUNK=7`: the
  16,181 the references agree on end the same on both; a dozen of the others (programs gone wild,
  whose leftovers the next ones read) differ after one that the runner's five-second clock cuts
  under QEMU and not here, and each of them alone ends the same on both.
- Marvel vs. SF, 30,000 frames of scripted play (`SCENEPAD=fighter,1`): to the end, and the same
  pictures and sound with a 4 MB code buffer, which wraps on the way.
- The ARM64 build of this branch (the shared code's `DRC_64` paths, `cc_check_kind`): Batsugun,
  Marvel Super Heroes and Marvel vs. SF under QEMU as `b1-def`; Batsugun and Fighters Megamix
  with `YAB_DRC_JUNK=7` and `YAB_DRC_STUBS=1` too.

**Speed** on an Intel i3-12100F (gcc 16, `-O3`, no PGO): ms a frame after frame 600 of each
game's bench run, one game at a time, the device's settings (the sound thread and the four worker
threads on); the interpreter is the same build with `YAB_SH2_INTERP=1`, in tenth-line slices.

| Game | Interpreter | Recompiler | Recompiler against 16.7 ms |
|---|---|---|---|
| Burning Rangers | 3.21 | 1.16 | 14x |
| Panzer Dragoon II | 2.69 | 0.89 | 19x |
| Radiant Silvergun | 1.42 | 1.01 | 16x |
| Marvel vs. SF | 3.74 | 1.40 | 12x |
| X-Men vs. SF | 3.01 | 1.39 | 12x |

The interpreter as a plain `--pc` run sets it up (the sound thread off) takes 3.47, 3.08, 2.12,
3.76 and 2.78 ms. These were timed while another job kept two of the PC's eight threads busy, the
quietest the PC was that day; with four such jobs running the recompiler took 1.7 to 2.5 ms and
the interpreter 3.7 to 5.2. The last column is the room for fast forward: the core draws every
frame whether the frontend shows it or not (with handover's `SKIP=4` the frames not shown cost
what the others do), so there is no more to gain there than the frame time gives. Of the 98
games the slowest is World Series Baseball, 5 ms a frame on either SH-2 core: not the SH-2's time.

**Left:**

- **The default.** `DYNAREC=2` is asked for; a plain `make` on x86-64 could turn it on once it
  has been played, not only benched.
- **Windows.** The backend and the linkage assume the System V convention (arguments in rdi,
  rsi, rdx, rcx; r8 and r9 saved by `emit_call`): Win64 passes rcx, rdx, r8, r9, wants 32 bytes
  of shadow space, and keeps rsi and rdi. `emit_call`, the helpers in `linkage_x64.s` and the
  frame loop's calls need a second form; `mprotect` becomes `VirtualProtect`.
- **macOS, and hosts that refuse writable and executable memory** (SELinux's `execmem`): the
  buffer mapped twice, as said for Android below.
- **MAC.W** always goes through `DynarecMacW`; ARM64 has the unsaturated case in assembly.
- **The DSP recompilers** (next section) and PGO: not needed for full speed here.

## The DSP recompilers on other hosts

- `scu_dsp_a64.c` and `scsp_dsp_a64.c` compile to nothing off AArch64 (`SCU_DSP_A64`,
  `SCSP_DSP_A64`): the interpreters run, exact. On x86-64 they are worth porting only if the
  desktop needs the speed (it won't for full speed; maybe for fast forward): the emitters are
  small (encodings in `a64_emit.h`), so an `x64_emit.h` and the same structure.
- `scsp_dsp_jit.cpp` (Play! library) serves only the unused new SCSP model.

## Android (ARM64 phones and tablets)

**Runs** (branch `android`): the NDK build with the ARM64 recompiler (`jni/Android.mk`, DYNAREC 4;
the ARM64 linkage's macro-line comments moved for clang's assembler) plays in RetroArch 1.22.2 on
Android 16 (crDroid, Galaxy Tab A8): 60 fps, Darius Gaiden 240-280 fps in fast forward. The RWX
buffers were accepted there (RetroArch targets SDK 28). Installing: YABANJIN.md on that branch.
X-Men vs. SF's hang at the Capcom logo seen there was the core's (no input in the intro, under QEMU
too; TODO.md), not Android's.

The ARM64 code runs as is; what differs is the platform:

- **Executable memory.** The SH-2 recompiler `mprotect`s a static buffer RWX; the DSP recompilers
  `mmap` RWX. Android allows RWX anonymous memory to apps today, but newer devices and some
  vendors refuse it (W^X); the robust way is a dual mapping (`memfd_create` or ashmem, mapped
  once writable and once executable at another address), each recompiler writing through one and
  running from the other. Needs: the buffers allocated through one helper; the recompilers' code
  that stores into the buffer (and their patching of links) using the writable view.
- **Cache flushing:** `__builtin___clear_cache` as now (on the executable view).
- **Threads:** the layer, VDP1, sound and priority threads (rthreads) run as on Linux; Android's
  scheduler policy calls (`SCHED_BATCH` for the sound thread) need a guard.
- **Build:** the libretro `jni/` (Android.mk) or the Makefile's `android` platform with the NDK;
  `-march=armv8-a` (not `-mcpu=cortex-a53`).
- **Check:** the bench's games on a device through RetroArch, as `sat-bench.py` does on the ARC-S
  (the harness, `handover.c`, builds for Android too: a command-line binary over adb).
