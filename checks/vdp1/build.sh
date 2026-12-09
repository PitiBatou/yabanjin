#!/bin/bash
# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
#
# build.sh TARGET: builds the VDP1 check's runners into $CHECKS_OUT/vdp1.
#   x64   yab: the core built for the host (a copy of yabause/src, so the checkout keeps no
#         objects), and yab.c linked with its objects, vidsoftvdp1.c through yab_vidsoft.c
#   ref   mdfn: refs/mdfn.cpp with Mednafen 1.32.1's VDP1, from the source tree MEDNAFEN= names
#         (its build-x86 holds config.h); ymir: refs/ymir.cpp linked with a Ymir build (YMIR= the
#         checkout, its build/ymir holding libymir-core.a)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
Y=$(cd "$HERE/../../yabause/src" && pwd)
OUT=$(mkdir -p "${CHECKS_OUT:-$HERE/../out}/vdp1" && cd "${CHECKS_OUT:-$HERE/../out}/vdp1" && pwd)
case $1 in
x64)
  mkdir -p "$OUT/src"
  rsync -a --delete --exclude '*.o' --exclude '*.d' --exclude '*.so' "$Y/" "$OUT/src/src/"
  L=$OUT/src/src/libretro
  make -C "$L" -j"${JOBS:-4}" platform=unix >"$OUT/yab.make.log" 2>&1 || { tail -30 "$OUT/yab.make.log"; exit 1; }
  # the core's own compile line for vidsoftvdp1.c, less its output and source
  CC_LINE=$(make -C "$L" -n -W ../vidsoftvdp1.c platform=unix 2>/dev/null | grep -- '-o../vidsoftvdp1.c.o' | head -1)
  [ -n "$CC_LINE" ] || { echo "build.sh: no compile line for vidsoftvdp1.c" >&2; exit 1; }
  FLAGS=$(echo "$CC_LINE" | sed -e 's/^[^ ]* -c -o[^ ]* [^ ]* //')
  # the core's objects, less the file yab_vidsoft.c includes and the libretro port's own
  OBJS=$(make -C "$L" -n -B platform=unix 2>/dev/null | grep -E -- '-shared' | tr ' ' '\n' | grep '\.o$' |
         grep -v -e 'vidsoftvdp1\.c\.o$' -e 'libretro\.c\.o$' -e 'devsession\.c\.o$')
  cd "$L"
  # eval: the flags carry the Makefile's quoted version strings
  eval "cc -c -w $FLAGS -I'$HERE' -I.. -o '$OUT/yab.vidsoft.o' '$HERE/yab_vidsoft.c'"
  eval "cc -c -w $FLAGS -I'$HERE' -I.. -o '$OUT/yab.main.o' '$HERE/yab.c'"
  g++ -pthread -o "$OUT/yab" "$OUT/yab.main.o" "$OUT/yab.vidsoft.o" $OBJS
  ;;
ref)
  M=${MEDNAFEN:?MEDNAFEN= names the Mednafen 1.32.1 source tree}
  SS=$M/mednafen/src/ss
  F="-O2 -w -std=gnu++17 -DHAVE_CONFIG_H -fno-strict-aliasing -fwrapv -I$M/build-x86/include -I$M/mednafen/include -I$SS"
  for f in vdp1 vdp1_line vdp1_poly vdp1_sprite; do
    g++ $F -c -o "$OUT/mdfn_$f.o" "$SS/$f.cpp"
  done
  g++ $F -DV1STATE="\"$HERE/state.h\"" -c -o "$OUT/mdfn_main.o" "$HERE/refs/mdfn.cpp"
  g++ -o "$OUT/mdfn" "$OUT/mdfn_main.o" "$OUT"/mdfn_vdp1*.o -static -Wl,--unresolved-symbols=ignore-all
  YM=${YMIR:?YMIR= names a Ymir checkout with its build in build/ymir}
  B=$YM/build/ymir
  g++ -O2 -w -std=c++20 -fno-access-control -DNDEBUG -DYmir_DEV_ASSERTIONS=0 -DYmir_DEV_BUILD=0 -DYmir_ENABLE_DEVLOG=0 \
    -DYmir_EXTRA_INLINING=0 -DYmir_FF_HOST_CD_DRIVES=0 -DYmir_core_STATIC_DEFINE -DYMIR_PLATFORM_HAS_DIRECT3D=0 \
    -DYMIR_PLATFORM_HAS_METAL=0 -DYMIR_PLATFORM_HAS_VULKAN=0 \
    -I"$YM/libs/ymir-core/include" -I"$B/libs/ymir-core/include" -I"$YM/vendor/fmt/include" -I"$YM/vendor/mio/include" \
    -I"$YM/vendor/concurrentqueue/concurrentqueue" -I"$YM/vendor/xxHash/xxHash" -I"$HERE" \
    -o "$OUT/ymir" "$HERE/refs/ymir.cpp" "$B/libs/ymir-core/libymir-core.a" "$B/vendor/fmt/libfmt.a" "$B/vendor/xxHash/libxxHash.a" \
    "$B/vendor/libchdr/libchdr-static.a" "$B/vendor/libchdr/libchdr/deps/lzma-26.02/libchdr-lzma.a" \
    "$B/vendor/libchdr/libchdr/deps/zstd-1.5.7/libzstd.a" "$B/vendor/libchdr/libchdr/deps/miniz-3.1.2/libminiz.a" -lpthread
  ;;
*) echo "build.sh: no target $1" >&2; exit 1 ;;
esac
