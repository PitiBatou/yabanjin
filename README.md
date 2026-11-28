# Yabanjin

Yabanjin is a libretro Sega Saturn core for ARM64 handhelds. It renders in software. It has SH-2
recompilers for ARM64 and, on Linux PCs, for x86-64. Its first target is the Anbernic RG ARC-S, as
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

The aim is the 2D library, and as much of the 3D one as the A55s allow, at full speed, without a GPU
renderer. Games that stop, hang or play wrong on this base are fixed one at a time. Each fix takes
Mednafen's behaviour as the reference and is checked on the device.

The other documents:

- [DEVELOPMENT.md](DEVELOPMENT.md): how the core is built, how it is checked against the hardware's
  references, and what it changes chip by chip.
- [NOTES.md](NOTES.md): what is known about each open problem.
- [Design notes](https://pitibatou.github.io/yabanjin/): how Yabanjin was made, from the fork to
  0.5.3, with the 98 test games and why each is in the set.

## The name

Yabanjin (野蛮人) means barbarian. The name is for the barbaric way it was developed: entirely with AI
assistance, written by Claude Opus 5.5, with code reviews by Claude Fable 5.2. There is a method and a
structure behind it all, described in the [design notes](https://pitibatou.github.io/yabanjin/).
Still, it is the work of someone who cannot read or write a line of code, let alone understand the
inner workings of the Saturn. It was driven by one goal: Saturn games at full speed, with high
compatibility, on the RG ARC-S. It should be considered highly experimental, and its testing lacks
depth.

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
  recompiler. On Linux x86-64, `make DYNAREC=2` includes the x86-64 recompiler.
- **For Android:** `ndk-build` in `yabause/src/libretro/jni`.

The core is `yabanjin_libretro.so`. Its core info file is `yabanjin_libretro.info`, beside the
Makefile. Each build is described in DEVELOPMENT.md.

## Using it

A game is one of these:

- a `.cue`, `.chd`, `.ccd`, `.mds` or `.iso` disc image;
- an `.m3u` that lists a game's discs, which are swapped through the frontend's disc control;
- an ST-V game's MAME-format `.zip`.

Some listed games need a cartridge. The core chooses it by the game's product code.

A save state belongs to the build that wrote it. Another build refuses it. Across updates, a game's
own saves are the ones to rely on.

## Where it runs

- **The Anbernic RG ARC-S**, where it is tuned and played.
- **The TrimUI Brick**, briefly tested: it works decently there.
- **It should also run on a Raspberry Pi 4**, maybe even a Pi 3, and on other handhelds with an
  Allwinner H700. None of these has been tried.
- **Android:** briefly tested on a Samsung Galaxy Tab A8. Its Unisoc T618 is the chip in many Anbernic
  devices.

## License

Yabanjin is free software, licensed under the GNU General Public License version 2 or (at your
option) any later version, like Yabause. See `yabause/COPYING`.

Yabanjin changes files of Yabause, its libretro port and Yabadabadoo. Its base is elderica's
`aarch64-dynarec` branch of Yabadabadoo as of 2026-11-05 (commit a4b7c6e7). Each source file changed
since then says so in its first line, and the git history records every change and its date. Files
without a license header of their own are under `yabause/COPYING` too.

Bundled third-party code keeps its own license:

- libchdr, zlib, LZMA SDK and FLAC (`yabause/src/libchdr`);
- Musashi (`yabause/src/musashi`);
- JUnzip (`yabause/src/junzip.c`);
- the sh2d disassembler (`yabause/src/sh2d.c`, public domain);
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
- **sh2d**, the SH-2 disassembler (`sh2d.c`), by Bart Trzynadlowski, public domain.
- **Mednafen** by the Mednafen Team (GPL-2.0-or-later). The ST-V support is modelled on Mednafen
  1.32.1's:
  - `stv_db.h` is its game table (`ss/db.cpp`), with entries and order unchanged.
  - `stv.c` and `stv.h` follow its ST-V cartridge (`ss/cart/stv.cpp`), its I/O board
    (`ss/stvio.cpp`) and its AK93C45 EEPROM models.
  - Their headers carry the notice.
- Hardware behaviour is checked against Mednafen and Ymir's notes and game database.
- The per-game cartridge list takes its product codes from both databases.
- YabaSanshiro's comments pointed to the SSHON fix.

Their projects:

- Yabause: https://github.com/Yabause/yabause
- Its libretro port: https://github.com/libretro/yabause
- Yabadabadoo: https://github.com/ProRapSuperstarOriginalMaster/Yabadabadoo
- elderica's branch: https://github.com/elderica/Yabadabadoo
- Mednafen: https://mednafen.github.io/

## About this project

Yabanjin was built with AI assistance throughout: the code changes were written by AI coding agents
(Anthropic's Claude Opus and Claude Fable, via Claude Code), working under its maintainer's
direction, and tested on real hardware. It is an unofficial personal fork, not affiliated with or
endorsed by the Yabause, Yabadabadoo or YabaSanshiro authors, elderica, the Mednafen or Ymir
authors, or Anbernic. Please don't report Yabanjin problems to them.

## Plans

None of these is done.

- The SCU DSP recompiler: flags worked out only where they are read, and counters kept in host
  registers.
- ST-V: the EEPROM kept as the game's save.
- Windows: first a MinGW-w64 `.dll` on the SH-2 interpreter. Then the x86-64 recompiler with
  Win64's calling convention.
- Removal of everything that no build compiles or calls. The 32-bit ARM and x86 recompiler backends
  come first.
- The x86-64 recompiler as the default of a plain `make` on Linux x86-64.
- Recompiled code through a dual mapping. This is for Android devices and hosts that refuse memory
  that is both writable and executable.
- Other controllers: the 3D Control Pad's analog mode, light guns, the mouse.
- Upstream Musashi's 68000 fixes.
- ST-V: the 315-5881 and 315-5838 chips, and the split clone sets.
- The fixes that apply to elderica's branch, offered there.

## Known issues

The findings behind each are in [NOTES.md](NOTES.md).

- Marvel Super Heroes vs. Street Fighter runs just under full speed in fights on the ARC-S
  (59.9 fps).
- Fast forward gains nothing on a woven interlaced screen (Virtua Fighter 2, Fighting Vipers).
  With the Bob deinterlacer, the hidden fields are skipped.
- Waku Waku 7:
  - Shadows flicker at the start of a fight.
  - Voices sound brighter than on Mednafen.
  - The select music plays on over the pick's voice.
- Die Hard Trilogy's loading screen shows a garbled title. The game plays on.
- Discworld's studio logos run shorter than on Mednafen, and their sounds are cut sooner.
- Theme Park's intro movie is cut short.
- X-Men vs. Street Fighter shows a narrow dark strip on Ryu's stage during a super.
- ST-V:
  - High scores and settings reset at each start.
  - The 315-5881 and 315-5838 chips are not modelled (Final Fight Revenge, Astra SuperStars,
    Decathlete, Steep Slope Sliders).
- Controllers are the standard pad and the 6Player. Light-gun games run with a pad.
- PAL is lightly tested: two games of the test set run at 50 Hz.
- The x86-64 recompiler differs from the ARM64 one in eight pictures of a recorded Burning Rangers
  session: polygon edges are a dot off.
- With the x86-64 recompiler, King of Fighters '96's sound varies from run to run.
- On the SH-2 interpreter, Astal and Soviet Strike stay black. In the PC build, Resident Evil stops
  after the SEGA logo.
- A game can store over code that comes later in the same compiled block. The block then runs the
  old instruction until it is left. No game is known to do this.
- A save state does not hold the size of the last picture. A state loaded while the display is off
  can give a black picture of another width, until the game turns the display on.
