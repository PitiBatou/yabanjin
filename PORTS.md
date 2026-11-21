# Ports: x86-64 and Android

What the core needs to run with its recompilers away from the ARC-S, and the order to do it in.
The interpreter build (`DYNAREC=0`) already runs on any host; these are about the speed paths.

## x86-64 (desktop): the SH-2 recompiler

Ari64's x86-64 backend (`sh2_dynarec/assem_x64.c`, 3,562 lines; `linkage_x64.s`, 746) was left
behind when the shared code moved on with the ARM64 work. Branch `x64`:

- **Done:** the shared code's interfaces: `get_bounds` and `add_to_linker` take host addresses,
  `do_map_r_branch` / `do_map_w_branch` store pointers, and `emit_addv` / `emit_subv` (ADDV, SUBV:
  T from the signed overflow, carried into SR as `emit_addc` does). The core compiles.
- **Left, the real work:** the backend addresses its globals absolutely, in 32 bits:
  `linkage_x64.s` with `R_X86_64_32S` relocations (`master_ip`, the cycle counters, the hash
  tables), and the generated code with `(int)&global` immediates (57 places: `mini_ht_master`,
  `memory_map`, `dynarec_local`'s fields). That only works in an executable mapped in the low 2 GB:
  a libretro core is a shared object loaded anywhere (the link fails: "relocation R_X86_64_32S ...
  can not be used when making a shared object"). The ARM64 backend solves this with
  `dynarec_local`, one block holding what the generated code reads and writes, reached through a
  register (x28) for the whole run. The same for x86-64:
  1. Lay out `dynarec_local` for x86-64 as `assem_arm64.c` does (its `DL_*` offsets), the globals
     the linkage and the generated code touch moved into it.
  2. Pick a callee-saved register for its base (r15 or rbp; the backend allocates from the low
     eight today) and address everything as `[base + offset]`; the few true globals left (the
     memory map, the hash table) through pointers stored in the block.
  3. `linkage_x64.s` rewritten RIP-relative / base-relative, position independent (`-fPIC`).
  4. The code buffer: `mmap` anywhere (no `MAP_32BIT` assumption); jumps between blocks stay
     rel32 within the buffer, calls into C go through a register (`call *%rax`) where the target
     may be over 2 GB away.
  5. Check: the bench's games under the PC build (`sat-bench.py --pc`), pictures against the ARM64
     build's bench run; `sh2int` lockstep where a game differs.
- **Found (2026-11-22), a shorter way than the base register:** most of `assem_x64.c`'s memory
  emitters already encode RIP-relative operands (`emit_writeword`, `emit_writebyte`,
  `emit_writeword_imm`: "rip-relative in 64-bit mode"), and their `int` arithmetic is right as long as
  the code and the global are within 2 GB. So: the code buffer as a static array in the core's own
  `.bss` (`BASE_ADDR` as `assem_arm64.h`'s `&sh2_dynarec_target`, made executable with `mprotect`
  as on ARM64, not `mmap` at 0x70000000), and every global and C function is in range. Left:
  - `linkage_x64.s`: 52 `R_X86_64_32S` operands (`master_ip`, `master_cc`, `slave_*`, `MSH2`,
    `SSH2`, the `*_p` timing pointers...) to `symbol(%rip)`; 17 `R_X86_64_32` indexed tables
    (`hash_table`, `restore_candidate`, `jump_in`, `jump_dirty`, `cached_code` with `bt`) through
    a `lea symbol(%rip)` into a free register.
  - **The tables' layout:** the shared code holds `hash_table` as `pointer [65536][4]` (8-byte
    entries); the linkage still reads 4-byte ones (`hash_table+4(%edi)`, `+8`): its lookup and
    insert (`dyna_linker`, `jump_vaddr`) rewritten for 8-byte entries and 64-bit code addresses
    (`jmp *%rdx`), as `linkage_arm64.s` does.
  - `sh2_dynarec.c` 4242: `emit_movimm((int)hash_table[...])` truncates a pointer: a 64-bit move.
  - The `mmap` of 4 MB at 0x80000000 (x86 only, in `sh2_dynarec_init`): find its user; on ARM64
    nothing needs it.
  - Then `make DYNAREC=2` links; the check as in 5.
- **Order:** after the open game bugs; behind `DYNAREC=2` until it passes the bench.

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
