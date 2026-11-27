# Yabanjin: a libretro Saturn core

Yabanjin is a libretro Sega Saturn core for ARM64 handhelds. Its first target, where it is tuned and
played, is the Anbernic RG ARC-S (Rockchip RK3566, four Cortex-A55), as part of RikuGame. It continues Yabadabadoo (ProRapSuperstarOriginalMaster's libretro fork of Yabause
for small handhelds) from elderica's `aarch64-dynarec` branch, which brings Ari64's SH-2 recompiler
to ARM64. Our work starts after elderica's `a4b7c6e7`.

Yabanjin is a hard fork: a libretro core only, it no longer follows its upstream. The line it comes
from: Yabause, with YabaSanshiro's work merged into it, then its libretro port, Yabadabadoo, then
elderica's `aarch64-dynarec` branch of Yabadabadoo, then Yabanjin.

The aim is the 2D library and as much of the 3D one as the A55s allow, at full speed, without a GPU
renderer: games that stop, hang or play wrong on this base are fixed one at a time, each against
Mednafen's behaviour as the reference, and checked on the device.

## Branches

- `dev`: the work, one fix a commit.
- `main`: moves only by fast-forward from `dev`, to a commit that passed the headless bench (every
  test game, picture by picture against the previous run) and was played on the device.
- `upstream` (elderica's Yabadabadoo, with its `aarch64-dynarec` branch and ProRapSuperstarOriginalMaster's
  `main`) is fetched for reference, never merged. A fix taken from it is ported by hand, its commit
  naming the upstream commit and author. A fix of ours that applies to their code may be offered to
  them, saying it was made with AI assistance and checked on the device.
- Code the libretro core doesn't build (other front ends, renderers, CPU cores) is removed.
- `experimental`: larger or riskier work from `dev` (speed work), merged into `dev` once it has passed
  the bench and play on the device.

## Our changes

Each commit says what it changes, why, and what was checked.

- **SH-2 recompiler:** counting idle loops skipped on the slave only; TRAPA keeps the lowered r15;
  a write to SR lets a pending interrupt in; register tables sized for every register; a TRAPA or a
  branch in a delay slot ends the block; a block's decoding can't back up to a branch target
  forever; a jump into another branch's delay slot assembles the slot's own instruction; per-game
  SH-2 cache effects (Astal, Dark Savior, Dragon Force II). A store of the value
  already in RAM leaves compiled code alone; the trapped writes to a code page's data are limited
  per page and frame; the linker takes a dirty block from the hash table before walking the page's
  list. An x86-64 backend after the ARM64 one, for Linux PCs ([PORTS.md](PORTS.md)).
- **SH-2:** cache data array reads return memory near the PC when no cache is modelled; the
  divider's overflow results as Mednafen models them.
- **SMPC:** a peripheral-only INTBACK answers at once; the clock change keeps its VBlanks pending;
  SSHON leaves a running slave alone.
- **SCU:** timer 1's mode bit; the DSP's DMA steps (read and count-from-RAM forms); the DSP's
  idle loop is not interpreted, and the rest with fewer writes and branches. On ARM64 hosts the
  DSP's programs are recompiled (`scu_dsp_a64.c`, [DSP-JIT.md](DSP-JIT.md)): Grandia's movies
  6 ms a frame faster at 1.104 GHz, Marvel's and X-Men's fights 1.4 ms. Immediate DMA
  ends after the transfer's time, ticked every tenth of a line on the ARM64 recompiler.
- **CD block:** periodic reports wait for the response; Initialize with bit 0 resets its software;
  the auto region prefers Japan, the USA or Europe over a minor first region; Seek 0xFFFFFF pauses
  where the pickup is; a play of a data track first waits the seek time (Mednafen's).
- **VDP1:** the erase window stops before X3; a plot-triggered list that never ends reports no
  draw end; coordinates as the chip reads them (corners 13 bits signed, clipping 13 unsigned, the
  local origin 11 signed); 32-bit framebuffer reads; the VBlank erase decided at VBlank-OUT from VBE
  at either end of the VBlank, before the frame change and its list.
- **VDP2:** the line scroll table steps from line 0; a manual frame change ends VDP1's frame status
  (CEF) at VBlank-IN or VBlank-OUT, wherever it is taken; the sprite layer's priorities and colour
  calculation ratios are read per line; rotation coefficients come from colour RAM when CRKTE is set.
- **SCSP:** EGHOLD plays the attack at full level; the effect DSP runs in the old sound model
  ('Auto': for the games listed), decoded once per program and recompiled on ARM64 hosts
  (`scsp_dsp_a64.c`; Burning Rangers 1.3 ms a frame faster at 1.104 GHz), and its SHIFT 3 passes
  the accumulator through; FNS is 11 bits, bit
  10 flipping the implied leading 1.
- **Memory:** the CD block's SH-1 and its 1 MB of buffers are gone; replaced OSD messages are freed; buffers kept for the next game
  (Titan's, the recompiler's code buffer and memory map) give their pages back between games.
- **libretro:** the disc list is emptied on unload; the cartridge each listed game needs, by
  product code (ROM cartridges from the system folder; RAM sizes from Mednafen's and Ymir's
  databases); Dark Savior draws VDP1 every frame; a Deinterlacing option (Weave, Bob); the disc
  drive's seeks and data reads as LED 1 of libretro's LED interface, a streamed play left out.

Open work is in [TODO.md](TODO.md).

## Building for the ARC-S

With RikuGame's plastron build volume and builder image:

```sh
docker run --rm -u "$(id -u):$(id -g)" -v plastron-work:/work:ro -v "$PWD":/src plastron-builder \
  sh -c 'cd /src/yabause/src/libretro && P=/work/output-arcs/host/bin/aarch64-buildroot-linux-gnu &&
         make -j"$(nproc)" platform=arcs CC=$P-gcc CXX=$P-g++ CC_AS=$P-gcc AR=$P-ar'
```

The core is `yabause/src/libretro/yabanjin_libretro.so` (core info: `yabanjin_libretro.info` beside it; before the rename, `yabadabadoo_libretro.so`). A plain `make` in the same folder builds
it for the host (interpreter only); `make DYNAREC=2` on Linux x86-64 builds it with the x86-64
SH-2 recompiler ([PORTS.md](PORTS.md)).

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
