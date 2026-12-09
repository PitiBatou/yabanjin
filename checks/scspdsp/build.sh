#!/bin/bash
# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
#
# build.sh TARGET: builds the SCSP DSP check into $CHECKS_OUT/scspdsp.
#   x64, x86, a64, arm  Yabanjin's side (scspdsp.c, and the recompiler scsp_dsp_a64.c on ARM64),
#                       with the compilers of sh2/build.sh
#   ref                 Mednafen's side: its DSP step loop, lifted from the Mednafen 1.32.1 source
#                       tree MEDNAFEN= names, for writing the digests
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
Y=$(cd "$HERE/../../yabause/src" && pwd)
OUT=${CHECKS_OUT:-$HERE/../out}/scspdsp
mkdir -p "$OUT"
yab() {   # OUTPUT COMPILER...
  local o=$1; shift
  rm -f "$OUT/$o"
  "$@" -O1 -w -static -I"$Y" -o "$OUT/$o" "$HERE/scspdspcheck.c" "$Y/scspdsp.c"
  test -x "$OUT/$o"
}
case $1 in
x64) yab scspdspcheck-x64 ${CC:-cc} ;;
x86) yab scspdspcheck-x86 ${CC:-cc} -m32 ;;
a64) yab scspdspcheck-a64 ${CC_A64:-aarch64-linux-gnu-gcc} -mcpu=cortex-a53 -DWITH_JIT "$Y/scsp_dsp_a64.c" ;;
arm) yab scspdspcheck-arm ${CC_ARM:-arm-linux-gnueabihf-gcc} -marm -mfpu=neon -mfloat-abi=hard ;;
ref)
  MS=${MEDNAFEN:?MEDNAFEN= names the Mednafen 1.32.1 source tree}/mednafen/src/ss
  # Mednafen's DSP state and step loop, out of its SCSP class, behind a C interface
  {
    echo '// Mednafen 1.32.1 SCSP DSP (ss/scsp.h, ss/scsp.inc; GPL-2.0-or-later), lifted by build.sh'
    echo '#include <stdint.h>'
    echo '#include <stdio.h>'
    echo '#include <stdlib.h>'
    echo '#include <algorithm>'
    echo 'typedef uint64_t uint64; typedef uint32_t uint32; typedef uint16_t uint16; typedef uint8_t uint8;'
    echo 'typedef int64_t int64; typedef int32_t int32; typedef int16_t int16;'
    echo '#define INLINE inline'
    echo '#define sign_x_to_s32(n, v) ((int32)((uint32)(v) << (32 - (n))) >> (32 - (n)))'
    echo 'static inline unsigned MDFN_lzcount32(uint32 v) { return v ? __builtin_clz(v) : 32; }'
    echo 'struct DSPS {'
    sed -n '/^ struct DSPS$/,/^ } DSP;$/p' "$MS/scsp.h" | sed '1,2d;$d'
    echo '};'
    echo 'extern "C" { struct DSPS DSP; uint16 *RAM; unsigned RBL, RBP; int16 EXTS[2]; uint32 mdfn_dsp_lowwrites; }'
    sed -n '/^static INLINE uint32 dspfloat_to_int/,/^}/p' "$MS/scsp.inc"
    sed -n '/^static INLINE uint32 int_to_dspfloat/,/^}/p' "$MS/scsp.inc"
    echo 'extern "C" void mdfn_dsp_run(void) {'
    sed -n '/^INLINE void SS_SCSP::RunDSP(void)$/,/^}$/p' "$MS/scsp.inc" | sed '1,2d;$d' | sed '/^ for(unsigned step = 0; step < 128; step++)$/,$!d'
    echo '}'
  } > "$OUT/mdfn_dsp.cpp"
  g++ -O1 -c -o "$OUT/mdfn_dsp.o" "$OUT/mdfn_dsp.cpp"
  gcc -O1 -w -DREF -o "$OUT/scspdspcheck-ref" "$HERE/scspdspcheck.c" "$OUT/mdfn_dsp.o" -lstdc++
  ;;
*) echo "build.sh: no target $1" >&2; exit 1 ;;
esac
