# Yabanjin

Yabanjin is a libretro Sega Saturn and ST-V core for ARM64 handhelds. It renders in software. It
has SH-2 recompilers for ARM64 and, on Linux PCs, for x86-64. Its 32-bit ARM and x86 recompilers
pass the same checks but run on no device. Its first target is the Anbernic RG ARC-S, as
part of RikuGame: that is where it is tuned and played.

Yabanjin is a hard fork of Yabadabadoo. Yabadabadoo is ProRapSuperstarOriginalMaster's libretro fork
of Yabause for small handhelds. Yabanjin starts from elderica's `aarch64-dynarec` branch of it. That
branch brings Ari64's SH-2 recompiler to ARM64.

The line it comes from:

1. Yabause, with YabaSanshiro's work merged into it.
2. Yabause's libretro port.
3. Yabadabadoo.
4. elderica's `aarch64-dynarec` branch of Yabadabadoo.
5. Yabanjin.

As a hard fork, Yabanjin is a libretro core only. It does not follow its upstream. Code the libretro
core doesn't build is removed: other front ends, renderers and CPU cores.

The aim is to play as many games at full speed as the RG ARC-S's Cortex-A55s allow, without a GPU
renderer. Yabadabadoo had already done most of the work, especially speed in 3D games, so our
attention went to fixing 2D games. Each fix takes Mednafen's or Ymir's behaviour as the reference
and is checked on the device. See the [design notes](https://pitibatou.github.io/yabanjin/).

The other documents:

- [DEVELOPMENT.md](DEVELOPMENT.md): how the core is built, how it is checked against the hardware's
  references, and what it changes chip by chip.
- [NOTES.md](NOTES.md): what is known about each open problem.
- [Design notes](https://pitibatou.github.io/yabanjin/): how Yabanjin was made, from the fork to
  0.6.0 ([the road to 0.6.0](https://pitibatou.github.io/yabanjin/road-0.6.0.html)), with the 98
  test games and why each is in the set.

## The name

Yabanjin (野蛮人) is Japanese for barbarian. It is for the barbaric way it was developed: entirely
with AI assistance, written by Claude Opus 5.5 and Claude Fable 5.2. There is a
method and a structure behind it all, described in the [design notes](https://pitibatou.github.io/yabanjin/).
Still, it is the work of someone who cannot read or write a line of code, let alone understand the
inner workings of the Saturn. It was driven by one goal: Saturn games at full speed, with high
compatibility, on the RG ARC-S. It should be considered highly experimental, and its testing lacks
any kind of depth: there have been no long play sessions.

## BIOS

A real Saturn BIOS is required, because the SH-2 recompiler doesn't run the HLE BIOS. Without one,
the core shows a screen asking for it instead of starting the game. Put one of these files in the
frontend's system folder:

    sega_101.bin     Japan v1.01       md5 85ec9ca47d8f6807718151cbcca8b964
    mpr-17933.bin    USA/Europe v1.00  md5 3240872c70984b6cbfda1586cab68dbe
    saturn_bios.bin  any of the above, renamed

ST-V games (MAME-format zips) also need MAME's `stvbios.zip` there.

## Building

The Makefile is in `yabause/src/libretro`.

- **For the ARC-S:** `make platform=arcs`, with RikuGame's toolchain (DEVELOPMENT.md, Building for
  the ARC-S).
- **For the host:** `make`. This is `platform=unix`. On an ARM64 host it includes the ARM64
  recompiler, and on Linux x86-64 the x86-64 recompiler.
- **For Android:** `ndk-build` in `yabause/src/libretro/jni`.
- **For Windows:** `make platform=win CC=x86_64-w64-mingw32-gcc`, with MinGW-w64. This build runs
  the SH-2 interpreter.

The core is `yabanjin_libretro.so`, or `yabanjin_libretro.dll` on Windows. Its core info file is `yabanjin_libretro.info`, beside the
Makefile. Each build is described in DEVELOPMENT.md.

## Using it

A game is one of these:

- a `.cue`, `.chd`, `.ccd`, `.mds` or `.iso` disc image;
- a `.zip` that holds a BIN/CUE disc image;
- an `.m3u` that lists a game's discs, which are swapped through the frontend's disc control;
- an ST-V game's MAME-format `.zip`.

Some listed games need a cartridge. The core chooses it by the game's product code.

An ST-V game's settings and high scores are kept as `<game>.eep` in the save folder.

A save state belongs to the build that wrote it. A state of another layout is refused, and no build
promises to load another's. Across updates, a game's own saves are the ones to rely on.

## Where it runs

The baseline is a Cortex-A53 or Cortex-A55 SoC, and anything above it:

- **Rockchip RK3566:** the RG ARC-S, RG353V/VS, RGB30. Tested on the RG ARC-S only.
- **Allwinner A133P:** the TrimUI Brick and TrimUI Smart Pro. Briefly tested on the Brick: it works
  decently there.
- **Allwinner H700:** the RG35XX H, RG35XX SP, RG34XX H and RG40XX V. None of these has been tried.
- **Raspberry Pi 4,** maybe even a Pi 3.
- **x86-64 PCs:** Linux with the x86-64 recompiler; Windows with the interpreter, tested under Wine
  only.
- **Unisoc T618, on Android:** tested on a Samsung Galaxy Tab A8. By extension, the Retroid Pocket 3+,
  RG405M and RG405V, RG505 and RG Rotate should run it.

## License

Yabanjin is free software, licensed under the GNU General Public License version 2 or (at your
option) any later version, like Yabause. See `yabause/COPYING`.

Yabanjin changes files of Yabause, its libretro port and Yabadabadoo. Its base is elderica's
`aarch64-dynarec` branch of Yabadabadoo at commit a4b7c6e7. Each source file changed from that base
says so in its first line, and the git history records every change and its date. Files
without a license header of their own are under `yabause/COPYING` too.

Bundled third-party code keeps its own license:

- libchdr, with miniz, Zstandard, the LZMA SDK and dr_flac (`yabause/src/libchdr`);
- Musashi (`yabause/src/musashi`);
- JUnzip (`yabause/src/junzip.c`);
- MAME's 315-5881 code, BSD-3-Clause (`yabause/src/stv5881.c`);
- libretro-common (`yabause/src/libretro/libretro-common`).

The ST-V support (`yabause/src/stv.c`, `stv.h`, `stv_db.h`) is modelled on Mednafen's, under the
same GPL-2.0-or-later.

Their notices are collected in [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).

## Credits

- **Yabause** by Guillaume Duhamel, Theo Berkau and its contributors (`yabause/AUTHORS`).
- **The SH-2 recompiler** by Ari64 (2009-2011, in Yabause).
  - Its ARM64 backend (`assem_arm64.c`, `linkage_arm64.s`) is by elderica, whose `aarch64-dynarec`
    branch of Yabadabadoo is our base.
  - The x86-64 backend (`assem_x64.c`, `linkage_x64.s`) is that ARM64 backend rewritten for x86-64.
    It replaces Ari64's own x86-64 backend, which stays in the history.
- **Yabadabadoo**, the libretro fork for small handhelds, by ProRapSuperstarOriginalMaster.
- **devMiyax** (YabaSanshiro, earlier uoYabause):
  - His work merged into Yabause is in this tree. It includes the SH-2 cache model, which is used
    to find the cache effects we model per game.
  - Yabadabadoo took a recompiler fix from YabaSanshiro (MAC.L after DMULS.L).
  - The per-sample SCSP model in `scspnew.c` is d356's model as YabaSanshiro 1.20.55 brought it.
    That is its `scsp.cpp`, GPL-2.0-or-later in its header. devMiyax's notice is kept.
  - YabaSanshiro is a sibling fork, not this one's base. Its own recompiler
    (`sh2_dynarec_devmiyax`) is not used here.
- **Mednafen** by Ryphecha (GPL-2.0-or-later; its files' notices read "Mednafen Team"). It is the
  first reference for how the hardware behaves. The ST-V support is modelled on Mednafen 1.32.1's:
  - `stv_db.h` is its game table (`ss/db.cpp`), with entries and order unchanged.
  - `stv.c` and `stv.h` follow its ST-V cartridge (`ss/cart/stv.cpp`), its I/O board
    (`ss/stvio.cpp`) and its AK93C45 EEPROM models.
  - Their headers carry the notice.
- **MAME**: the ST-V's 315-5881 chip (`stv5881.c`) is ported from MAME's `315-5881_crypt.cpp` by
  Andreas Naive, Olivier Galibert and David Haywood (BSD-3-Clause), with the games' keys from its
  ST-V driver. MAME also serves as the reference for the protected ST-V games.
- **Ymir** by StrikerX3 and its contributors: the second reference. Yabanjin's output, picture and
  sound, is compared with Mednafen's and Ymir's. Ymir's notes on finicky games and Mednafen's game
  database are where most of the test games come from.
- **MiSTer's Saturn core** by Sergiy Dvodnenko (srg320). It rebuilds the Saturn's chips in FPGA logic,
  so it shows the hardware's timing and what the manuals leave out. Where Mednafen and Ymir disagree,
  it settles the question with the manuals. It gave the SH-2 divider's result for −2³¹ and the SCU
  DSP's clocking and DMA timing.
- The per-game cartridge list takes its product codes from both databases.
- YabaSanshiro's comments pointed to the SSHON fix.
- armSAT by Magnominus showed NEON compositing and the SCU DSP's state in host registers. Both are
  written anew here.
- Tests: SingleStepTests' 680x0 set, libyaul's examples, YabauseUT, StrikerX3's SCU DMA test.

Their projects:

- Yabause: https://github.com/Yabause/yabause
- Its libretro port: https://github.com/libretro/yabause
- Yabadabadoo: https://github.com/ProRapSuperstarOriginalMaster/Yabadabadoo
- elderica's branch: https://github.com/elderica/Yabadabadoo
- Mednafen: https://mednafen.github.io/
- MAME: https://www.mamedev.org/
- Ymir: https://github.com/ymir-emu/Ymir
- MiSTer's Saturn core: https://github.com/MiSTer-devel/Saturn_MiSTer

## About this project

Yabanjin was built with AI assistance throughout: the code changes were written by AI coding agents
(Anthropic's Claude Opus and Claude Fable, via Claude Code), working under its maintainer's
direction, and tested on real hardware. It is an unofficial personal fork, not affiliated with or
endorsed by the Yabause, Yabadabadoo or YabaSanshiro authors, elderica, the Mednafen or Ymir
authors, the MAME authors, or Anbernic. Please don't report Yabanjin problems to them.

## Plans

None of these is done.

- Windows: the x86-64 recompiler with Win64's calling convention. The `.dll` runs the SH-2
  interpreter.
- Recompiled code through a dual mapping. This is for Android devices and hosts that refuse memory
  that is both writable and executable.
- Other controllers: the 3D Control Pad's analog mode, light guns, the mouse.
- A safety pass: save states read within their size, the address sanitizer over all 98 games,
  and fuzzers for the disc and state loaders.
- ST-V: Decathlete's 315-5838 chip, and the split clone sets.
- The fixes that apply to elderica's branch, offered there.

## Known issues

[NOTES.md](NOTES.md) has the findings behind each, and the games seen playing wrong on an earlier
release, still to check.

- Fast forward gains nothing on a woven interlaced screen (Virtua Fighter 2, Fighting Vipers).
  With the Bob deinterlacer, the hidden fields are skipped.
- ST-V: Decathlete's 315-5838 chip is not modelled.
- Controllers are the standard pad and the 6Player. Light-gun games run with a pad.
- PAL is lightly tested: two games of the test set run at 50 Hz.
- The x86-64 recompiler differs from the ARM64 one in eight pictures of a recorded Burning Rangers
  session: polygon edges are a dot off.
- With the x86-64 recompiler, King of Fighters '96's sound varies from run to run.
- On the SH-2 interpreter, Astal and Soviet Strike stay black. In the PC build, Resident Evil stops
  after the SEGA logo.
- A game can store over code that comes later in the same compiled block. The block then runs the
  old instruction until it is left. No game is known to do this.
- A truncated or altered save state is read past its end.
- A save state does not hold the size of the last picture. A state loaded while the display is off
  can give a black picture of another width, until the game turns the display on.
