# Yabanjin: a libretro Saturn core

Yabanjin is a libretro Sega Saturn core for ARM64 handhelds. Its first target, where it is tuned and
played, is the Anbernic RG ARC-S (Rockchip RK3566, four Cortex-A55), as part of RikuGame. It continues Yabadabadoo (ProRapSuperstarOriginalMaster's libretro fork of Yabause
for small handhelds) from elderica's `aarch64-dynarec` branch, which brings Ari64's SH-2 recompiler
to ARM64. Our work starts after elderica's `a4b7c6e7`.

Yabanjin is a hard fork: a libretro core only, it does not follow its upstream, and code the
libretro core doesn't build (other front ends, renderers, CPU cores) is removed. The line it comes
from: Yabause, with YabaSanshiro's work merged into it, then its libretro port, Yabadabadoo, then
elderica's `aarch64-dynarec` branch of Yabadabadoo, then Yabanjin.

The aim is the 2D library and as much of the 3D one as the A55s allow, at full speed, without a GPU
renderer: games that stop, hang or play wrong on this base are fixed one at a time, each against
Mednafen's behaviour as the reference, and checked on the device.

## Branches

- `experimental`: the work, one fix a commit. Larger or riskier work is built on a branch of its
  own and merged once it has passed the headless bench (every test game, picture by picture and
  sound against the run before).
- Releases (`vX.Y.Z`) are tagged after the core has passed the bench and a play test on the
  device; `dev` and `main` then move to the tag by fast-forward, never otherwise.
- `upstream` (elderica's Yabadabadoo, with its `aarch64-dynarec` branch and ProRapSuperstarOriginalMaster's
  `main`) is fetched for reference, never merged. A fix taken from it is ported by hand, its commit
  naming the upstream commit and author. A fix of ours that applies to their code may be offered to
  them, saying it was made with AI assistance and checked on the device.

## Our changes

Each commit says what it changes, why, and what was checked.

- **SH-2 recompiler:** counting idle loops skipped on the slave only; TRAPA keeps the lowered r15;
  a write to SR lets a pending interrupt in; register tables sized for every register; a TRAPA or a
  branch in a delay slot ends the block; a block's decoding can't back up to a branch target
  forever; a jump into another branch's delay slot assembles the slot's own instruction; per-game
  SH-2 cache effects (Astal, Dark Savior, Dragon Force II). A store of the value
  already in RAM leaves compiled code alone; the trapped writes to a code page's data are limited
  per page and frame; the linker takes a dirty block from the hash table before walking the page's
  list. Code the game rewrites is invalidated block by block: a changed word takes out only the
  blocks holding it. A page whose writes take its protection whole stays without it for a second,
  its blocks comparing their source on entry, and the dirty block found moves to its list's head
  (Burning Rangers' 3D routines, 0.5.3). Checked against Mednafen and Ymir (`workbench/saturn/sh2fuzz`, 0.5.1):
  delay slots as the chip runs them (RTE, PC-relative loads, a MAC's sum, PR and SR in slots),
  register jumps, cycle counts and block links, constants; stress modes for testing
  (`YAB_DRC_JUNK`, `YAB_DRC_STUBS`, `YAB_DRC_TINY`). SLEEP branches on the flags of its own cycle
  count.
- **The x86-64 backend** (`assem_x64.c`, `linkage_x64.s`, 0.5.3), for Linux PCs: the ARM64 backend
  with x86-64 instructions, behind the same interface (`DRC_64`, defined by `assem_arm64.h` and
  `assem_x64.h`), so the shared code takes the same paths on both hosts, allocates the same
  registers and compiles the same blocks with the same cycle counts; a difference between the two
  can only come from an emitter. The allocator's registers 0-12 are rax, rsi, rdx, rcx, rbx, rbp,
  r12, r13, r14, r8, r15 (the cycle count), none, and r9; r10 is the temporary, rdi and r11 the
  code generator's scratch. x86-64 has six callee-saved registers where ARM64 lends the allocator
  nine, so `emit_call` keeps r8 and r9 around a call into C and copies rax to rdi. The code buffer
  (16 MB) and `dynarec_local` are in the core's `.bss`, within 2 GB of each other: jumps, calls
  and variable accesses are rip-relative, host pointers into guest memory are 64-bit immediates,
  and the core is a position-independent shared object with no absolute relocations. The shared
  code tests the flags only straight after `emit_cmpimm`, `emit_test`, `emit_testimm` or
  `emit_addimm_and_set_flags`; `emit_add`, `emit_addimm`, `emit_mov`, `emit_movimm` and
  `emit_zeroreg` keep them (lea and mov), and `-DX64_FLAGCHECK` reports a conditional jump emitted
  on stale flags. The stack holds nothing of the generated code's: its pointer is a multiple of 16
  there, so calls into C need no adjusting; the master's slice end is a jump with the return
  address in r11, the slave's has it in r14. The 98 test games give the ARM64 build's pictures
  and sound, the stress modes and `sh2fuzz`'s programs the same end states on both.
- **SH-2:** cache data array reads return memory near the PC when no cache is modelled; invalid
  opcodes stack their own address; the divider's overflow results as Mednafen models them, -2^31
  as Ymir and MiSTer's divider, and -2^31 / -1 without the host's division (a trap on x86).
- **SMPC:** a peripheral-only INTBACK answers at once; the clock change keeps its VBlanks pending;
  SSHON leaves a running slave alone; SYSRES resets the system. The 6Player as Sega's: it reads as
  connected whatever is behind it, each port counts its own players, and port 1's Auto turns it on
  for a disc whose boot header lists it.
- **SCU:** timer 1's mode bit; the DSP's DMA steps (read and count-from-RAM forms); the DSP's
  conditions, accumulator, MVI and counters as Mednafen has them; the DSP's idle loop is not
  interpreted, and the rest with fewer writes and branches. On ARM64 hosts the DSP's programs are
  recompiled (`scu_dsp_a64.c`, its encodings in `a64_emit.h`): one compiled body per program with
  an entry point per PC, the eight most recent programs kept by their contents
  (`scu_dsp_prog_gen` counts the writes to program RAM). The state stays in `ScuDsp`, loaded into
  host registers on entry and stored at every exit and before every call into C (the DMA
  commands, END and ENDI), so the interpreter takes over at any instruction boundary: a step with
  SCU DMA active, a jump pending on entry, a jump in a delay slot, a counter written out of
  range, an opcode the compiler doesn't know. Each instruction costs one step of the slice's
  budget and the idle loop ends the slice, as in the interpreter, which stays the reference:
  `YAB_DSPJIT_CHECK=1` runs each run of compiled code again by the interpreter and reports
  differences, `YAB_SCU_DSP_JIT=0` turns the recompiler off, `YAB_DSPJIT_LOG=1` logs each
  compile. On the ARC-S at 1.104 GHz Grandia's movie takes 10.68 ms a frame against the
  interpreter's 16.69, a Marvel vs. SF fight 16.21 against 17.61, an X-Men vs. SF fight 13.65
  against 15.11. DMA addresses of 27 bits, copies and fills to the
  byte; a DMA off the A, B and C buses, or within one bus, copies nothing; immediate DMA ends after
  the transfer's time, ticked every tenth of a line on either recompiler. Interrupts reach the
  master one at a time, the rest waiting in IST under IMS.
- **CD block:** the drive on Mednafen's model (`cs2drive.c`): a state machine on the drive's own
  clock, seeks timed by their distance, a sector read in one period and handed on in the next, the
  periodic report after each sector, CD audio clocked by the drive. Periodic reports wait for the
  response; Initialize with bit 0 resets its software and sets its end flags; the auto region
  prefers Japan, the USA or Europe over a minor first region; the file system's scope as Mednafen
  answers it. The low-level CD block (its SH-1) is removed.
- **VDP1:** every list is timed: its status changes at the first HBlank and its draw end comes at
  its modelled end; a plot-triggered list that never ends reports no draw end. Coordinates as the
  chip reads them (corners 13 bits signed, clipping 13 unsigned, the local origin 11 signed); the
  command list's links and wrap, zoom points, 64- and 128-colour dots, Gouraud shading, lines and
  texture steps as the chip draws them (0.5.1); 32-bit framebuffer reads; the erase window stops
  before X3; the VBlank erase decided at VBlank-OUT from VBE at either end of the VBlank, before the
  frame change and its list; its registers start at zero.
- **VDP2:** the line scroll table steps from line 0; a manual frame change ends VDP1's frame status
  (CEF) at VBlank-IN or VBlank-OUT, wherever it is taken; the sprite layer's priorities and colour
  calculation ratios are read per line; rotation coefficients come from colour RAM when CRKTE is set.
  Checked against Mednafen and Ymir (`vdp2fuzz`, 0.5.1): NTSC's 224 and 240 lines, RAMCTL read
  back, NBG2 and NBG3 a cell late, line scroll by entry, rotation in ten bits of fraction and its
  screen-over modes, scroll fractions in 1/256 dot, shadows, 2,048-colour transparency, blends in
  32nds, the colour offset after colour calculation. Pictures are drawn in bands of lines by three
  workers, each drawing and compositing its band while the emulation goes on; a frame the frontend
  hides (`GET_AUDIO_VIDEO_ENABLE`) has its screens neither drawn nor composited
  (`Vdp2PictureShown`); VDP1's lists are drawn all the same, as games read them back, and so is a
  field of a woven interlaced screen, whose lines the next picture holds.
- **SCSP:** one sound model, per sample: d356's, as YabaSanshiro 1.20.55 brought it, made to agree
  with Mednafen's, its levels and output stage (DAC18B, the 27/32 analogue stage) included; loops,
  noise, FM, the sound stack, the slot monitor, the key-on sample and the envelope's edges as the
  chip (0.5.1). Silent slots skip their stages. The effect DSP bit for bit as Mednafen's (the CD
  inputs 8 bits up, a 26-bit accumulator, signed ADRS, MIXS wrapping at 20 bits), decoded once per
  program and recompiled on ARM64 hosts (`scsp_dsp_a64.c`).
- **68000:** Musashi's BCD and division flags and its short branch of displacement 0xFF; its
  address space as Mednafen's (nothing at 0x80000-0xFFFFF, a halt above 0x1FFFFF); idle loops
  skipped (a driver polling the slot monitor included), exact against a run in full.
- **Save states and saves:** a state keeps the sound chip's whole state and belongs to the build
  that wrote it: a state from an earlier format is refused, and no build promises to load another's.
  Backup RAM is written a second after the game writes it, atomically; `retro_reset` resets in
  place.
- **Memory:** the CD block's SH-1 and its 1 MB of buffers are gone; replaced OSD messages are freed; buffers kept for the next game
  (Titan's, the recompiler's code buffer and memory map) give their pages back between games; the
  render threads end at unload.
- **libretro:** the disc list is emptied on unload; an `.m3u` lists a game's discs, swapped through
  the disc control interface; the cartridge each listed game needs, by product code (ROM cartridges
  from the system folder; RAM sizes from Mednafen's and Ymir's databases); Dark Savior draws VDP1
  every frame; a Deinterlacing option (Weave, Bob); a 6Player option per port. The disc drive's
  seeks and data reads light LED 1 of libretro's LED interface, a streamed play left out. There is no
  read-error light (dumps are expected to be good) and no load percentage (a game never says how
  much it will read).
- **ST-V**, Sega's arcade Saturn: a MAME-format zip is found in Mednafen's game table by its files'
  names and sizes (the CRC-32 of a first file's first 0x80 bytes where sets share a name); the
  cartridge ROM, the I/O board, the EEPROM and Radiant Silvergun's protection counter; the
  cabinet's BIOS by area, from `stvbios.zip`; the cabinet's controls from the RetroPad, the coin on
  Select, Test and Service on L3 and R3; vertical cabinets turned a quarter left.
- **Build:** strict aliasing off and IEEE floating point (no fast math), so a build repeats a run;
  the ARC-S build tuned for the Cortex-A55; the crash log and stall handlers only in `DEV=1` builds.

Plans and known issues are in [README.md](README.md); what is known about each open problem is
in [NOTES.md](NOTES.md).

## Building for the ARC-S

With RikuGame's plastron build volume and builder image:

```sh
docker run --rm -u "$(id -u):$(id -g)" -v plastron-work:/work:ro -v "$PWD":/src plastron-builder \
  sh -c 'cd /src/yabause/src/libretro && P=/work/output-arcs/host/bin/aarch64-buildroot-linux-gnu &&
         make -j"$(nproc)" platform=arcs CC=$P-gcc CXX=$P-g++ CC_AS=$P-gcc AR=$P-ar'
```

The core is `yabause/src/libretro/yabanjin_libretro.so` (core info: `yabanjin_libretro.info`
beside it). A plain `make` in the same folder builds it for the host: with the ARM64 SH-2
recompiler where the compiler targets aarch64, the interpreter alone elsewhere; `make DYNAREC=2`
on Linux x86-64 builds it with the x86-64 SH-2 recompiler (Building for x86-64, below). `make DEV=1`
adds the development switches: the crash log (`yabanjin_crash.log` in the save folder: the PC,
registers and whether in recompiled code) and the stall handler.

The cores played on the device are built with profile guidance and link-time optimisation, 4-11 %
faster a frame in the heavy 3D games (Burning Rangers, Fighting Vipers, Panzer Dragoon Saga, Virtua
Fighter 2, at a fixed 1.104 GHz); LTO alone gains nothing. A profile fits one source exactly: after
any change it is made again.

1. `make clean platform=arcs` (a plain `make clean` leaves the SH-2 recompiler's objects, which
   only that platform lists), then the build above with `PGO=gen PGO_DIR=/src/pgo/o` (an
   instrumented core).
2. The workbench's `sat-bench.py run LABEL --qemu` with that core as
   `saturn/out/yaba-LABEL.so` in the workspace (in its container `/src` is that folder): every game (98,
   about 3 hours with the four groups `sh2 cache`, `scu vdp1 vdp2`, `cd sound smpc` and
   `cart speed` side by side), each game's exit adding to `saturn/out/pgo/o`. QEMU runs
   the same instructions as the device, so the counts are the device's; the device itself does as
   well (`PGO_DIR=/tmp/pgo/o`, `mkdir -p /tmp/pgo/o` there first), slower and for fewer games.
3. Those .gcda files copied to `yabause/src/libretro/pgo-profile/o` (not tracked), then
   `make clean platform=arcs` and the build with `PGO=use LTO=1`, with this tree at `/src` as in the training
   build: the files are named after the object paths.
4. The bench against the plain build: the same pictures and sound.

A small change outside the hot code (a per-game list in `libretro.c`) can keep the old profile:
`CC="...-gcc -Wno-error=coverage-mismatch"` makes GCC fall back to its own estimates for the
functions whose lines moved, and warns which ones; anything in the emulation itself needs a new
profile.

## Building for x86-64

In `yabause/src/libretro`, with the host's gcc on Linux:

```sh
make DYNAREC=2          # clean: make clean DYNAREC=2
```

The core is `yabanjin_libretro.so` with the x86-64 SH-2 recompiler, the default SH-2 core in that
build as in the ARM64 ones (`YAB_SH2_INTERP=1` in the environment for the interpreter). A plain
`make` builds the interpreter alone. The DSP recompilers are ARM64's only; their interpreters run
here.

On an Intel i3-12100F (gcc 16, `-O3`, no PGO), ms a frame after frame 600 of each game's bench
run, the sound thread and the four worker threads on, every frame drawn; the interpreter is the
same build in tenth-line slices:

| Game | Interpreter | Recompiler | Recompiler against 16.7 ms |
|---|---|---|---|
| Burning Rangers | 3.21 | 1.16 | 14x |
| Panzer Dragoon II | 2.69 | 0.89 | 19x |
| Radiant Silvergun | 1.42 | 1.01 | 16x |
| Marvel vs. SF | 3.74 | 1.40 | 12x |
| X-Men vs. SF | 3.01 | 1.39 | 12x |

## Building for Android

With the Android NDK (r27c) from `yabause/src/libretro`:

```sh
$NDK/ndk-build -C jni APP_ABI=arm64-v8a APP_PLATFORM=android-24 -j"$(nproc)"
```

The core is `libs/arm64-v8a/libretro.so`, with the ARM64 SH-2 recompiler (`DYNAREC 4` in
`jni/Android.mk`); the DSP recompilers turn on by themselves on AArch64. RetroArch lists cores
named `*_libretro_android.so` and loads them only from its own `cores` folder: Android's Files
app copies one there through RetroArch's document provider (RetroArch's own browser does not
see files another app put in shared storage; a core in `/data/local/tmp` or on the SD card
cannot be executed). An `am start` intent with `-e LIBRETRO` naming that file and `-e ROM` a
disc then starts it. Checked on Android 16 (crDroid, Galaxy Tab A8): 60 fps, Darius Gaiden
240-280 fps in fast forward.

## Licence and credits

GPL-2.0-or-later, as Yabause (`yabause/COPYING`). Each source file changed since the base (elderica's
a4b7c6e7) opens with a line saying it was changed for Yabanjin, the GPL's notice of changes; a file
changed for the first time gets that line in the same commit.

- **Yabause** by Guillaume Duhamel, Theo Berkau and its contributors (`yabause/AUTHORS`).
- **The SH-2 recompiler** by Ari64 (2009-2011, in Yabause); its ARM64 backend (`assem_arm64.c`,
  `linkage_arm64.s`) by elderica, whose `aarch64-dynarec` branch of Yabadabadoo is our base. The
  x86-64 backend (`assem_x64.c`, `linkage_x64.s`) is that ARM64 backend rewritten for x86-64; it
  replaces Ari64's own x86-64 backend, which stays in the history.
- **Yabadabadoo**, the libretro fork for small handhelds, by ProRapSuperstarOriginalMaster.
- **devMiyax** (YabaSanshiro, earlier uoYabause): his work merged into Yabause is in this tree,
  among it the SH-2 cache model used to find the cache effects we model per game, and Yabadabadoo
  took a recompiler fix from YabaSanshiro (MAC.L after DMULS.L). The per-sample SCSP model in
  `scspnew.c` is d356's model as YabaSanshiro 1.20.55 brought it (its `scsp.cpp`, GPL-2.0-or-later
  in its header, devMiyax's notice kept). YabaSanshiro is a sibling fork, not this one's base; its
  own recompiler (`sh2_dynarec_devmiyax`) is not used here.
- **sh2d**, the SH-2 disassembler (`sh2d.c`), by Bart Trzynadlowski, public domain.
- **Mednafen** by the Mednafen Team (GPL-2.0-or-later): the ST-V support is modelled on Mednafen
  1.32.1's. `stv_db.h` is its game table (`ss/db.cpp`), entries and order unchanged; `stv.c` and
  `stv.h` follow its ST-V cartridge (`ss/cart/stv.cpp`), I/O board (`ss/stvio.cpp`) and AK93C45
  EEPROM models. Their headers carry the notice.
- Hardware behaviour checked against Mednafen and Ymir's notes and game database; the per-game
  cartridge list takes its product codes from both databases. YabaSanshiro's comments pointed to
  the SSHON fix.

## About this project

Yabanjin was built with AI assistance throughout: the code changes were written by AI coding agents
(Anthropic's Claude, via Claude Code), working under my direction. I chose the approach, made the
design decisions, and tested the changes on real hardware, but I did not write the code by hand, and
it has not been reviewed line by line by an experienced developer.

Yabanjin is an unofficial personal fork. It is not affiliated with or endorsed by the Yabause,
Yabadabadoo or YabaSanshiro authors, elderica, the Mednafen or Ymir authors, or Anbernic. Please don't
report Yabanjin problems to them.
