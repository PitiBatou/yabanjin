# Yabanjin: a Saturn core for the Anbernic RG ARC-S

Yabanjin is a libretro Sega Saturn core for the Anbernic RG ARC-S (Rockchip RK3566, four Cortex-A55),
part of RikuGame. It is Yabause, by way of Yabadabadoo (ProRapSuperstarOriginalMaster's libretro fork
for small handhelds), on elderica's `aarch64-dynarec` branch, which brings Yabause's SH-2 recompiler
to ARM64. Our work starts after elderica's `a4b7c6e7`.

The aim is the 2D library and as much of the 3D one as the A55s allow, at full speed, without a GPU
renderer: games that stop, hang or play wrong on this base are fixed one at a time, each against
Mednafen's behaviour as the reference, and checked on the device.

## Branches

- `dev`: the work, one fix a commit.
- `main`: moves only by fast-forward from `dev`, to a commit that passed the headless bench (every
  test game, picture by picture against the previous run) and was played on the device.
- elderica's `aarch64-dynarec` is the upstream; it comes in by merge.

## Our changes

Each commit says what it changes, why, and what was checked.

- **SH-2 recompiler:** counting idle loops skipped on the slave only; TRAPA keeps the lowered r15;
  a write to SR lets a pending interrupt in; register tables sized for every register; a TRAPA in a
  delay slot ends the block; per-game SH-2 cache effects (Astal, Dark Savior).
- **SH-2:** cache data array reads return memory near the PC when no cache is modelled.
- **SMPC:** a peripheral-only INTBACK answers at once; the clock change keeps its VBlanks pending;
  SSHON leaves a running slave alone.
- **SCU:** timer 1's mode bit; the DSP's DMA steps (read and count-from-RAM forms).
- **CD block:** periodic reports wait for the response; Initialize with bit 0 resets its software;
  the auto region prefers Japan, the USA or Europe over a minor first region.
- **VDP1:** the erase window stops before X3; a plot-triggered list that never ends reports no
  draw end.
- **SCSP:** EGHOLD plays the attack at full level.
- **libretro:** the disc list is emptied on unload; KOF '95 and Ultraman get their ROM cartridge
  from the system folder.

## Building for the ARC-S

With RikuGame's plastron build volume and builder image:

```sh
docker run --rm -u "$(id -u):$(id -g)" -v plastron-work:/work:ro -v "$PWD":/src plastron-builder \
  sh -c 'cd /src/yabause/src/libretro && P=/work/output-arcs/host/bin/aarch64-buildroot-linux-gnu &&
         make -j"$(nproc)" platform=h700 CC=$P-gcc CXX=$P-g++ CC_AS=$P-gcc AR=$P-ar'
```

The core is `yabause/src/libretro/yabadabadoo_libretro.so`. A plain `make` in the same folder builds
it for the host (interpreter only).

## Licence and credits

GPL-2.0-or-later, as Yabause (`yabause/COPYING`). Yabause by Guillaume Duhamel, Theo Berkau and its
contributors (`yabause/AUTHORS`); Yabadabadoo by ProRapSuperstarOriginalMaster; the ARM64 recompiler
work by elderica. Hardware behaviour checked against Mednafen (GPL-2.0-or-later) and Ymir's notes;
YabaSanshiro's comments pointed to the SSHON fix.

## About this project

Yabanjin was built with AI assistance throughout: the code changes were written by AI coding agents
(Anthropic's Claude, via Claude Code), working under my direction. I chose the approach, made the
design decisions, and tested the changes on real hardware, but I did not write the code by hand, and
it has not been reviewed line by line by an experienced developer.

Yabanjin is an unofficial personal fork. It is not affiliated with or endorsed by the Yabause,
Yabadabadoo or YabaSanshiro authors, elderica, the Mednafen or Ymir authors, or Anbernic. Please don't
report Yabanjin problems to them.
