#!/bin/bash
# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
#
# build.sh TARGET: builds the SCSP check into $CHECKS_OUT/scsp.
#   x64, x86, a64, arm  Yabanjin's side (scspnew.c), with the compilers of sh2/build.sh
#   ref                 Mednafen's side, from the Mednafen 1.32.1 source tree MEDNAFEN= names (its
#                       build-x86 holds config.h), for writing the digests
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
Y=$(cd "$HERE/../../yabause/src" && pwd)
OUT=${CHECKS_OUT:-$HERE/../out}/scsp
mkdir -p "$OUT"
yab() {   # OUTPUT COMPILER...
  local o=$1; shift
  # Only the voices are linked: the rest of scspnew.c's references are never reached
  "$@" -O2 -w -static -DHAVE_STDINT_H=1 -D__LIBRETRO__ -DHAVE_THREADS=1 -I"$Y" -I"$Y/libretro/libretro-common/include" \
    -o "$OUT/$o" "$HERE/scspcheck.c" -lm -Wl,--unresolved-symbols=ignore-all
}
case $1 in
x64) yab scspcheck-x64 ${CC:-cc} ;;
x86) yab scspcheck-x86 ${CC:-cc} -m32 ;;
a64) yab scspcheck-a64 ${CC_A64:-aarch64-linux-gnu-gcc} -mcpu=cortex-a53 ;;
arm) yab scspcheck-arm ${CC_ARM:-arm-linux-gnueabihf-gcc} -marm -mfpu=neon -mfloat-abi=hard ;;
ref)
  M=${MEDNAFEN:?MEDNAFEN= names the Mednafen 1.32.1 source tree}
  g++ -O1 -w -std=gnu++17 -DHAVE_CONFIG_H -fno-strict-aliasing -fwrapv -I"$M/build-x86/include" -I"$M/mednafen/include" \
    -I"$M/mednafen/src/ss" -c -o "$OUT/mdfn_ref.o" "$HERE/mdfn_ref.cpp"
  # (no PIE: the unresolved references of scsp.inc would need PLT entries)
  gcc -O1 -w -no-pie -DREF -o "$OUT/scspcheck-ref" "$HERE/scspcheck.c" "$OUT/mdfn_ref.o" -lstdc++ -lm -Wl,--unresolved-symbols=ignore-all
  ;;
*) echo "build.sh: no target $1" >&2; exit 1 ;;
esac
