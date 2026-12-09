#!/bin/bash
# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
#
# build.sh TARGET: builds the 68000 check's runner, m68ktest.c with the core's Musashi, for one
# target (x64, x86, a64, arm; the compilers as in sh2/build.sh) into $CHECKS_OUT/m68k.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
M=$(cd "$HERE/../../yabause/src/musashi" && pwd)
OUT=${CHECKS_OUT:-$HERE/../out}/m68k
mkdir -p "$OUT"
case $1 in
x64) CCX="${CC:-cc}" ;;
x86) CCX="${CC:-cc} -m32" ;;
a64) CCX="${CC_A64:-aarch64-linux-gnu-gcc} -mcpu=cortex-a53" ;;
arm) CCX="${CC_ARM:-arm-linux-gnueabihf-gcc} -marm -mfpu=neon -mfloat-abi=hard" ;;
*) echo "build.sh: no target $1" >&2; exit 1 ;;
esac
rm -f "$OUT/m68ktest-$1"
# shellcheck disable=SC2086
$CCX -O2 -static -w -I"$M" -o "$OUT/m68ktest-$1" "$HERE/m68ktest.c" "$M/m68kcpu.c" "$M/m68kops.c" \
  "$M/m68kopac.c" "$M/m68kopdm.c" "$M/m68kopnz.c" -lm
test -x "$OUT/m68ktest-$1"
