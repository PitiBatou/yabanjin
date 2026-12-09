#!/bin/bash
# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
#
# build.sh RUNNER...: builds the SH-2 check's runners from this repository's source into
# $CHECKS_OUT/sh2 (by default checks/out/sh2). Each runner links Yabanjin's SH-2 alone: its
# interpreter, its recompiler with one backend, and the memory map.
#
#   a64   ARM64 backend, run under qemu-aarch64 (yab)          CC_A64, default aarch64-linux-gnu-gcc
#   x64   x86-64 backend, run natively (yab-x64)               CC, default cc
#   x86   32-bit x86 backend, run natively (yab-x86)           CC, with -m32
#   arm   32-bit ARM backend, run under qemu-arm (yab-arm)     CC_ARM, default arm-linux-gnueabihf-gcc
#   mdfn  the Mednafen reference, from MEDNAFEN= (refs/build-mdfn.sh)
#   ymir  the Ymir reference, from YMIR= (refs/build-ymir.sh)
#
# ASSERT=1 keeps the recompiler's assertions, which the core's own builds leave out.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
Y=$(cd "$HERE/../../yabause/src" && pwd)
OUT=${CHECKS_OUT:-$HERE/../out}/sh2
mkdir -p "$OUT"
F="-D__LIBRETRO__ -DHAVE_STDINT_H=1 -DSH2_DYNAREC -DHAVE_THREADS=1 -DHAVE_SYS_PARAM_H -DSIZEOF_DOUBLE=8
   -fno-strict-aliasing -std=gnu99 -O3 -w -I$Y -I$Y/libretro/libretro-common/include"
[ -n "$ASSERT" ] || F="$F -DNDEBUG"
SH2="$Y/sh2int.c $Y/sh2core.c $Y/sh2idle.c $Y/sh2cache.c $Y/memory.c $Y/sh2_dynarec/sh2_dynarec.c"
# Only the SH-2 is linked: the rest of the core's symbols stay unresolved and are never reached,
# and exit() is wrapped so that a recompiler error ends the program it was running, not the runner
L="-static -Wl,--unresolved-symbols=ignore-all -Wl,--wrap=exit"

build() {   # OUTPUT COMPILER [FLAGS ...] SOURCES
  local o=$1; shift
  rm -f "$OUT/$o"
  # shellcheck disable=SC2086
  "$@" $L -o "$OUT/$o"
  test -x "$OUT/$o"
}

for t in "$@"; do case $t in
a64) build yab ${CC_A64:-aarch64-linux-gnu-gcc} -mcpu=cortex-a53 $F "$HERE/yab.c" "$HERE/yab_enter.s" $SH2 "$Y/sh2_dynarec/linkage_arm64.s" ;;
x64) build yab-x64 ${CC:-cc} $F "$HERE/yab.c" "$HERE/yab_enter_x64.s" $SH2 "$Y/sh2_dynarec/linkage_x64.s" ;;
# -z notext: the 32-bit x86 backend writes absolute addresses into its own code
x86) build yab-x86 ${CC:-cc} -m32 -mstackrealign $F "$HERE/yab.c" "$HERE/yab_enter_c.c" $SH2 "$Y/sh2_dynarec/linkage_x86.s" -Wl,-z,notext ;;
arm) build yab-arm ${CC_ARM:-arm-linux-gnueabihf-gcc} -marm -mfpu=neon -mfloat-abi=hard $F "$HERE/yab.c" "$HERE/yab_enter_c.c" $SH2 "$Y/sh2_dynarec/linkage_arm.s" ;;
mdfn) bash "$HERE/refs/build-mdfn.sh" "$OUT" ;;
ymir) bash "$HERE/refs/build-ymir.sh" "$OUT" ;;
*) echo "build.sh: no runner $t" >&2; exit 1 ;;
esac; done
