# Yabanjin

A libretro Sega Saturn core for ARM64 handhelds, software rendered, with SH-2 recompilers for ARM64
and, on Linux PCs, x86-64. Its first target, where it is tuned and played, is the Anbernic RG ARC-S,
as part of RikuGame.

Yabanjin is a hard fork of Yabadabadoo (ProRapSuperstarOriginalMaster's libretro fork of Yabause for
small handhelds), from elderica's `aarch64-dynarec` branch, which brings Ari64's SH-2 recompiler to
ARM64. What changed, how it is built and tested, and the credits are in [YABANJIN.md](YABANJIN.md);
what is known about each open problem is in [NOTES.md](NOTES.md).

## BIOS

A real Saturn BIOS is required: the SH-2 recompiler doesn't run the HLE BIOS. Without one the core
shows a screen asking for it instead of starting the game. Put one of these files in the frontend's
system folder:

    sega_101.bin     Japan v1.01       md5 85ec9ca47d8f6807718151cbcca8b964
    mpr-17933.bin    USA/Europe v1.00  md5 3240872c70984b6cbfda1586cab68dbe
    saturn_bios.bin  any of the above, renamed

ST-V games (MAME-format zips) also need MAME's `stvbios.zip` there.

## Building

`make platform=arcs` in `yabause/src/libretro` with RikuGame's toolchain (YABANJIN.md, Building for
the ARC-S), `make` for the host (`platform=unix`; on an ARM64 host it includes the recompiler, and
`make DYNAREC=2` on Linux x86-64 includes the x86-64 one) and `ndk-build` in
`yabause/src/libretro/jni` for Android. The core is `yabanjin_libretro.so`; its core info file is
`yabanjin_libretro.info` beside the Makefile. Each build is described in YABANJIN.md.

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

- Yabause, by Guillaume Duhamel, Theo Berkau and the Yabause team and contributors (see
  `yabause/AUTHORS`): https://github.com/Yabause/yabause
- The libretro port of Yabause: https://github.com/libretro/yabause
- Yabadabadoo, by ProRapSuperstarOriginalMaster: https://github.com/ProRapSuperstarOriginalMaster/Yabadabadoo
- The ARM64 SH-2 recompiler backend, by elderica: https://github.com/elderica/Yabadabadoo
- The ST-V game table, cartridge, I/O board and EEPROM models, after Mednafen 1.32.1's, by the
  Mednafen Team: https://mednafen.github.io/
- The full list, with what each brought, is in YABANJIN.md.

## About this project

Yabanjin was built with AI assistance throughout: the code changes were written by AI coding agents
(Anthropic's Claude, via Claude Code), working under its maintainer's direction, and tested on real
hardware. It is an unofficial personal fork, not affiliated with or endorsed by the Yabause,
Yabadabadoo or YabaSanshiro authors, elderica, the Mednafen authors, or Anbernic. Please don't report
Yabanjin problems to them.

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
- After half an hour of play the ARC-S runs at 1.1-1.4 GHz, where the heaviest 3D scenes can fall
  behind.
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
