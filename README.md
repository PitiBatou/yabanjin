# Yabanjin

A libretro Sega Saturn core for ARM64 handhelds, software rendered, with SH-2 recompilers for ARM64
and, on Linux PCs, x86-64. Its first target, where it is tuned and played, is the Anbernic RG ARC-S,
as part of RikuGame.

Yabanjin is a hard fork of Yabadabadoo (ProRapSuperstarOriginalMaster's libretro fork of Yabause for
small handhelds), from elderica's `aarch64-dynarec` branch, which brings Ari64's SH-2 recompiler to
ARM64. What changed, how it is built and tested, and the credits are in [YABANJIN.md](YABANJIN.md);
open work is in [TODO.md](TODO.md).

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
`make DYNAREC=2` on Linux x86-64 includes the x86-64 one), `ndk-build` in `yabause/src/libretro/jni`
for Android, and MinGW-w64 for Windows (the interpreter, not yet tried). The core is
`yabanjin_libretro.so` (`.dll` on Windows); its core info file is `yabanjin_libretro.info` beside the
Makefile.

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
