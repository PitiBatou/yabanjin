#!/bin/bash
# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
#
# run.sh TARGET [CHECK...]: builds Yabanjin's parts for one recompiler backend and checks them
# without discs or BIOS. Each check prints one summary line; run.sh compares those lines with
# baseline.txt and exits 1 on any difference or failure.
#
#   TARGET  x64  x86-64, natively
#           x86  32-bit x86, natively (gcc -m32)
#           a64  ARM64, under qemu-aarch64
#           arm  32-bit ARM, under qemu-arm
#   CHECK   sh2-fuzz   random SH-2 programs against the references' agreed answers
#           sh2-hand   hand-written SH-2 programs, the same way
#           sh2-vectors  Ymir's own divider and MAC test vectors
#           m68k       the 68000 over SingleStepTests' single-instruction tests
#           scudsp     the SCU DSP against Mednafen's digests (on ARM64, its recompiler)
#           scspdsp    the SCSP's effect DSP against Mednafen's digests (on ARM64, its recompiler)
#           scsp       the SCSP's voices against Mednafen's digests
#           vdp1       the VDP1's drawing against Mednafen's and Ymir's digests (x64 only: the
#                      drawing is the same C on every host)
#           vdp2       the VDP2's pictures against Mednafen's and Ymir's digests (x64, and a64 for
#                      its NEON compositing)
#           (all of them by default)
#
# Output goes to $CHECKS_OUT (default checks/out). UPDATE=1 writes the target's lines into
# baseline.txt instead of comparing.
set -o pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
export CHECKS_OUT=${CHECKS_OUT:-$HERE/out}
T=$1; shift
case $T in
x64) BIN=yab-x64; NATIVE=1; SEEDS="2 40000" ;;
x86) BIN=yab-x86; NATIVE=1; SEEDS="2 40000" ;;
a64) BIN=yab; QEMU=qemu-aarch64; SEEDS="1 20000" ;;
arm) BIN=yab-arm; QEMU=qemu-arm; SEEDS="1 20000" ;;
*) sed -n '4,27p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
CHECKS=${*:-sh2-fuzz sh2-hand sh2-vectors m68k scudsp scspdsp scsp}
[ $# = 0 ] && [ "$T" = x64 ] && CHECKS="$CHECKS vdp1 vdp2"
[ $# = 0 ] && [ "$T" = a64 ] && CHECKS="$CHECKS vdp2"
mkdir -p "$CHECKS_OUT"
case " $CHECKS " in *" sh2-"*)
  bash "$HERE/sh2/build.sh" "$T" || { echo "run.sh: the $T SH-2 runner did not build" >&2; exit 1; } ;;
esac
case " $CHECKS " in *" scudsp "*)
  bash "$HERE/scudsp/build.sh" "$T" || { echo "run.sh: the $T SCU DSP runner did not build" >&2; exit 1; } ;;
esac
case " $CHECKS " in *" scspdsp "*)
  bash "$HERE/scspdsp/build.sh" "$T" || { echo "run.sh: the $T SCSP DSP runner did not build" >&2; exit 1; } ;;
esac
case " $CHECKS " in *" scsp "*)
  bash "$HERE/scsp/build.sh" "$T" || { echo "run.sh: the $T SCSP runner did not build" >&2; exit 1; } ;;
esac
case " $CHECKS " in *" vdp1 "*)
  [ "$T" = x64 ] || { echo "run.sh: vdp1 runs on x64 only" >&2; exit 2; }
  bash "$HERE/vdp1/build.sh" x64 || { echo "run.sh: the VDP1 runner did not build" >&2; exit 1; } ;;
esac
case " $CHECKS " in *" vdp2 "*)
  case $T in x64|a64) ;; *) echo "run.sh: vdp2 runs on x64 and a64 only" >&2; exit 2 ;; esac
  bash "$HERE/vdp2/build.sh" "$T" || { echo "run.sh: the $T VDP2 runner did not build" >&2; exit 1; } ;;
esac
case " $CHECKS " in *" m68k "*)
  bash "$HERE/m68k/build.sh" "$T" || { echo "run.sh: the $T 68000 runner did not build" >&2; exit 1; } ;;
esac

sh2() {   # SCRIPT ARGS...: one of the SH-2 check's scripts with this target's runner
  local s=$1; shift
  YAB=$CHECKS_OUT/sh2/$BIN YAB_NATIVE=$NATIVE YAB_QEMU=${QEMU:-qemu-aarch64} \
    python3 "$HERE/sh2/$s" "$@"
}
# each prints its summary lines on stdout, prefixed with the check's name
run_one() {
  case $1 in
  sh2-fuzz) sh2 sh2check.py fuzz $SEEDS ;;
  sh2-hand) sh2 sh2check.py hand ;;
  sh2-vectors) sh2 vectors.py | grep -v '^      ' ;;
  scudsp) zcat "$HERE/scudsp/digests/random-1-30000.txt.gz" | $QEMU "$CHECKS_OUT/scudsp/scudspcheck-$T" check 30000 1 ;;
  scspdsp) zcat "$HERE/scspdsp/digests/random-2000.txt.gz" | $QEMU "$CHECKS_OUT/scspdsp/scspdspcheck-$T" check 2000 ;;
  scsp) zcat "$HERE/scsp/digests/random-1-2000.txt.gz" | $QEMU "$CHECKS_OUT/scsp/scspcheck-$T" check 2000 1 ;;
  vdp1) python3 "$HERE/vdp1/vdp1check.py" check ;;
  vdp2) VDP2_QEMU=$QEMU python3 "$HERE/vdp2/vdp2check.py" check "$T" ;;
  m68k) RUNNER=$CHECKS_OUT/m68k/m68ktest-$T M68K_QEMU=$QEMU python3 "$HERE/m68k/m68kcheck.py" ;;
  *) echo "run.sh: no check $1" >&2; return 1 ;;
  esac
}

got=$(mktemp); trap 'rm -f "$got"' EXIT
fail=0
for c in $CHECKS; do
  if ! run_one "$c" | sed "s/^/$T $c: /" | tee -a "$got"; then
    echo "$T $c: FAILED"; fail=1
  fi
done
if [ -n "$UPDATE" ]; then
  keys=$(for c in $CHECKS; do echo "$T $c:"; done)
  { grep -v -F -f <(echo "$keys") "$HERE/baseline.txt" 2>/dev/null; cat "$got"; } > "$HERE/baseline.txt.new"
  mv "$HERE/baseline.txt.new" "$HERE/baseline.txt"
  echo "baseline.txt: $T updated"
  exit $fail
fi
if ! diff <(grep -F -f <(printf '%s %s:\n' $(for c in $CHECKS; do echo "$T $c"; done)) "$HERE/baseline.txt") "$got" > "$got.diff"; then
  echo "run.sh: $T differs from baseline.txt:"; sed 's/^/  /' "$got.diff"; fail=1
fi
rm -f "$got.diff"
[ $fail = 0 ] && echo "run.sh: $T matches baseline.txt"
exit $fail
