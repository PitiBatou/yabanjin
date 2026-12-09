#!/bin/bash
# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
#
# build.sh TARGET: builds the SCU DSP check into $CHECKS_OUT/scudsp.
#   x64, x86, a64, arm  Yabanjin's side (scu.c, and the recompiler scu_dsp_a64.c on ARM64), with
#                       the compilers of sh2/build.sh
#   ref                 Mednafen's side, from the Mednafen 1.32.1 source tree MEDNAFEN= names (its
#                       build-x86 holds config.h), for writing the digests
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
Y=$(cd "$HERE/../../yabause/src" && pwd)
OUT=${CHECKS_OUT:-$HERE/../out}/scudsp
mkdir -p "$OUT"
F="-O2 -w -static -DHAVE_STDINT_H=1 -D__LIBRETRO__ -DHAVE_THREADS=1 -I$Y -I$Y/libretro/libretro-common/include"
yab() {   # OUTPUT COMPILER...
  local o=$1; shift
  rm -f "$OUT/$o"
  # Only the DSP is linked: the rest of scu.c's references are never reached
  "$@" $F -o "$OUT/$o" "$HERE/scudspcheck.c" "$Y/scu.c" "$Y/scu_dsp_a64.c" -Wl,--unresolved-symbols=ignore-all
  test -x "$OUT/$o"
}
case $1 in
x64) yab scudspcheck-x64 ${CC:-cc} ;;
x86) yab scudspcheck-x86 ${CC:-cc} -m32 ;;
a64) yab scudspcheck-a64 ${CC_A64:-aarch64-linux-gnu-gcc} -mcpu=cortex-a53 -DSH2_DYNAREC ;;
arm) yab scudspcheck-arm ${CC_ARM:-arm-linux-gnueabihf-gcc} -marm -mfpu=neon -mfloat-abi=hard ;;
ref)
  M=${MEDNAFEN:?MEDNAFEN= names the Mednafen 1.32.1 source tree}
  MI="-I$M/build-x86/include -I$M/mednafen/include -I$M/mednafen/src/ss"
  for f in gen mvi jmp misc; do
    g++ -O1 -w -std=gnu++17 -DHAVE_CONFIG_H -fno-strict-aliasing -fwrapv $MI -c -o "$OUT/mdfn_$f.o" "$M/mednafen/src/ss/scu_dsp_$f.cpp"
  done
  g++ -O1 -w -std=gnu++17 -DHAVE_CONFIG_H -fno-strict-aliasing -fwrapv $MI -c -o "$OUT/mdfn_ref.o" "$HERE/mdfn_ref.cpp"
  # DSP_Init is referenced by instructions random programs never hold
  gcc -O1 -w -DREF -o "$OUT/scudspcheck-ref" "$HERE/scudspcheck.c" "$OUT"/mdfn_*.o -lstdc++ -Wl,--unresolved-symbols=ignore-all
  ;;
*) echo "build.sh: no target $1" >&2; exit 1 ;;
esac
