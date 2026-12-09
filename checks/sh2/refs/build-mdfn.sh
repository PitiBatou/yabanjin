#!/bin/bash
# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
# build-mdfn.sh OUT: the SH-2 check's Mednafen reference, mdfn.cpp with Mednafen 1.32.1's SH-2 included
# from its source tree (MEDNAFEN=, required; its build-x86
# holds the config.h configure made).
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
M=${MEDNAFEN:?MEDNAFEN= names the Mednafen 1.32.1 source tree}
g++ -O2 -w -std=gnu++17 -DHAVE_CONFIG_H -fno-strict-aliasing -fwrapv \
  -I"$M/build-x86/include" -I"$M/mednafen/include" -I"$M/mednafen/src/ss" -I"$HERE/.." \
  -o "$1/mdfn" "$HERE/mdfn.cpp" -static -Wl,--unresolved-symbols=ignore-all
