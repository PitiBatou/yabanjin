# Yabanjin

A libretro Sega Saturn core for ARM64 handhelds, software rendered, with SH-2 recompilers for ARM64
and, on Linux PCs, x86-64. Its first target, where it is tuned and played, is the Anbernic RG ARC-S,
as part of RikuGame.

Yabanjin is a hard fork of Yabadabadoo (ProRapSuperstarOriginalMaster's libretro fork of Yabause for
small handhelds), from elderica's `aarch64-dynarec` branch, which brings Ari64's SH-2 recompiler to
ARM64. How it is built, how it is checked against the hardware's references, and what it changes chip
by chip, are in [DEVELOPMENT.md](DEVELOPMENT.md); what is known about each open problem is in [NOTES.md](NOTES.md).

As a hard fork it is a libretro core only: it does not follow its upstream, and code the libretro
core doesn't build (other front ends, renderers, CPU cores) is removed. The line it comes
from: Yabause, with YabaSanshiro's work merged into it, then its libretro port, Yabadabadoo, then
elderica's `aarch64-dynarec` branch of Yabadabadoo, then Yabanjin.

The aim is the 2D library and as much of the 3D one as the A55s allow, at full speed, without a GPU
renderer: games that stop, hang or play wrong on this base are fixed one at a time, each against
Mednafen's behaviour as the reference, and checked on the device.

## BIOS

A real Saturn BIOS is required: the SH-2 recompiler doesn't run the HLE BIOS. Without one the core
shows a screen asking for it instead of starting the game. Put one of these files in the frontend's
system folder:

    sega_101.bin     Japan v1.01       md5 85ec9ca47d8f6807718151cbcca8b964
    mpr-17933.bin    USA/Europe v1.00  md5 3240872c70984b6cbfda1586cab68dbe
    saturn_bios.bin  any of the above, renamed

ST-V games (MAME-format zips) also need MAME's `stvbios.zip` there.

## Building

`make platform=arcs` in `yabause/src/libretro` with RikuGame's toolchain (DEVELOPMENT.md, Building for
the ARC-S), `make` for the host (`platform=unix`; on an ARM64 host it includes the recompiler, and
`make DYNAREC=2` on Linux x86-64 includes the x86-64 one) and `ndk-build` in
`yabause/src/libretro/jni` for Android. The core is `yabanjin_libretro.so`; its core info file is
`yabanjin_libretro.info` beside the Makefile. Each build is described in DEVELOPMENT.md.

## Using it

A game is a `.cue`, `.chd`, `.ccd`, `.mds` or `.iso` disc image, an `.m3u` listing a game's discs
(swapped through the frontend's disc control), or an ST-V game's MAME-format `.zip`. The cartridge
a listed game needs is chosen by its product code. A save state belongs to the build that wrote
it: another build refuses it, so a game's own saves are the ones to rely on across updates.

## License

Yabanjin is free software, licensed under the GNU General Public License version 2 or (at your
option) any later version, like Yabause. See `yabause/COPYING`.

Yabanjin changes files of Yabause, its libretro port and Yabadabadoo. Its base is elderica's
`aarch64-dynarec` branch of Yabadabadoo as of 2026-11-05 (commit a4b7c6e7). Each source file changed
since then says so in its first line, and the git history records every change and its date. Files
without a license header of their own are under `yabause/COPYING` too.

Bundled third-party code keeps its own license: libchdr, zlib, LZMA SDK and FLAC
(`yabause/src/libchdr`), Musashi (`yabause/src/musashi`), JUnzip (`yabause/src/junzip.c`), the sh2d
disassembler (`yabause/src/sh2d.c`, public domain) and libretro-common
(`yabause/src/libretro/libretro-common`). The ST-V support (`yabause/src/stv.c`, `stv.h`,
`stv_db.h`) is modelled on Mednafen's, under the same GPL-2.0-or-later. Their notices are collected
in [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).

## Credits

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

Their projects: Yabause, https://github.com/Yabause/yabause; its libretro port,
https://github.com/libretro/yabause; Yabadabadoo, https://github.com/ProRapSuperstarOriginalMaster/Yabadabadoo;
elderica's branch, https://github.com/elderica/Yabadabadoo; Mednafen, https://mednafen.github.io/.

## About this project

Yabanjin was built with AI assistance throughout: the code changes were written by AI coding agents
working under its maintainer's direction, and tested on real hardware. It is an unofficial personal
fork, not affiliated with or endorsed by the Yabause, Yabadabadoo or YabaSanshiro authors, elderica,
the Mednafen or Ymir authors, or Anbernic. Please don't report Yabanjin problems to them.

## Plans

- The SCU DSP recompiler's flags worked out only where read, its counters in host registers.
- ST-V's EEPROM kept as the game's save.
- Windows: a MinGW-w64 `.dll` on the SH-2 interpreter, then the x86-64 recompiler with Win64's
  calling convention.
- Everything no build compiles or calls removed, the 32-bit ARM and x86 recompiler backends first.
- The x86-64 recompiler as a plain `make`'s default on Linux x86-64.
- Recompiled code through a dual mapping, for Android devices and hosts that refuse writable and
  executable memory.
- Other controllers: the 3D Control Pad's analog mode, light guns, the mouse.
- Upstream Musashi's 68000 fixes.
- ST-V's 315-5881 and 315-5838 chips, and its split clone sets.
- The fixes that apply to elderica's branch offered there.

## Known issues

The findings behind each are in [NOTES.md](NOTES.md).

- Marvel Super Heroes vs. Street Fighter runs just under full speed in fights on the ARC-S
  (59.9 fps).
- Fast forward gains nothing on a woven interlaced screen (Virtua Fighter 2, Fighting Vipers);
  the Bob deinterlacer skips its hidden fields.
- Waku Waku 7: shadows flicker at the start of a fight, voices sound brighter than on Mednafen,
  and the select music plays on over the pick's voice.
- Die Hard Trilogy's loading screen shows a garbled title; the game plays on.
- Discworld's studio logos run shorter than on Mednafen, their sounds cut sooner.
- Theme Park's intro movie is cut short.
- X-Men vs. Street Fighter: a narrow dark strip on Ryu's stage during a super.
- ST-V: high scores and settings reset at each start; the 315-5881 and 315-5838 chips
  (Final Fight Revenge, Astra SuperStars, Decathlete, Steep Slope Sliders) are not modelled.
- Controllers are the standard pad and the 6Player; light-gun games run with a pad.
- PAL is lightly tested: two games of the test set run at 50 Hz.
- The x86-64 recompiler differs from the ARM64 one in eight pictures of a recorded Burning
  Rangers session (polygon edges a dot off), and King of Fighters '96's sound varies from run to
  run there.
- On the SH-2 interpreter Astal and Soviet Strike stay black, and Resident Evil stops after the
  SEGA logo in the PC build.
- A game that stores over code later in the same compiled block runs the old instruction until
  the block is left; no game is known to.
- A save state does not hold the size of the last picture: loaded while the display is off, it
  can give a black picture of another width until the game turns the display on.
