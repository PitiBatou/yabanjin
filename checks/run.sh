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
*) sed -n '4,19p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
CHECKS=${*:-sh2-fuzz sh2-hand sh2-vectors}
mkdir -p "$CHECKS_OUT"
bash "$HERE/sh2/build.sh" "$T" || { echo "run.sh: the $T runner did not build" >&2; exit 1; }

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
  { grep -v "^$T " "$HERE/baseline.txt" 2>/dev/null; cat "$got"; } > "$HERE/baseline.txt.new"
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
