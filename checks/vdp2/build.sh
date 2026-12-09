#!/bin/bash
# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
#
# build.sh TARGET: builds the VDP2 check's runners into $CHECKS_OUT/vdp2.
#   x64   yab-x64: the core built for the host (a copy of yabause/src, so the checkout keeps no
#         objects), and yab.c linked with its objects, vidsoftvdp1.c through yab_vidsoft.c
#   a64   yab-a64: the same for ARM64 (its NEON compositing), static, to run under qemu-aarch64
#   ref   mdfn: refs/mdfn.cpp with Mednafen 1.32.1's VDP2, from the source tree MEDNAFEN= names
#         (its build-x86 holds config.h); ymir: refs/ymir.cpp linked with a Ymir build (YMIR= the
#         checkout, its build/ymir holding libymir-core.a)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
Y=$(cd "$HERE/../../yabause/src" && pwd)
OUT=$(mkdir -p "${CHECKS_OUT:-$HERE/../out}/vdp2" && cd "${CHECKS_OUT:-$HERE/../out}/vdp2" && pwd)
yab() {   # NAME CC AR LINKFLAGS MAKEARGS...
  local name=$1 cc=$2 ar=$3 lf=$4; shift 4
  mkdir -p "$OUT/src-$name"
  rsync -a --delete --exclude '*.o' --exclude '*.d' --exclude '*.so' "$Y/" "$OUT/src-$name/src/"
  local L=$OUT/src-$name/src/libretro
  make -C "$L" -j"${JOBS:-4}" "$@" CC="$cc" CC_AS="$cc" AR="$ar" >"$OUT/$name.make.log" 2>&1 ||
    { tail -30 "$OUT/$name.make.log"; exit 1; }
  # the core's own compile line for vidsoftvdp1.c, less its output and source
  local line flags objs
  line=$(make -C "$L" -n -W ../vidsoftvdp1.c "$@" CC="$cc" 2>/dev/null | grep -- '-o../vidsoftvdp1.c.o' | head -1)
  [ -n "$line" ] || { echo "build.sh: no compile line for vidsoftvdp1.c" >&2; exit 1; }
  flags=$(echo "$line" | sed -e 's/^[^ ]* -c -o[^ ]* [^ ]* //')
  # the core's objects, less the file yab_vidsoft.c includes and the libretro port's own
  objs=$(make -C "$L" -n -B "$@" CC="$cc" 2>/dev/null | grep -E -- '-shared' | tr ' ' '\n' | grep '\.o$' |
         grep -v -e 'vidsoftvdp1\.c\.o$' -e 'libretro\.c\.o$' -e 'devsession\.c\.o$')
  (
    cd "$L"
    # eval: the flags carry the Makefile's quoted version strings
    eval "$cc -c -w $flags -I'$HERE' -I.. -o '$OUT/$name.vidsoft.o' '$HERE/yab_vidsoft.c'"
    eval "$cc -c -w $flags -I'$HERE' -I.. -o '$OUT/$name.main.o' '$HERE/yab.c'"
    # (the core is C)
    $cc $lf -pthread -o "$OUT/$name" "$OUT/$name.main.o" "$OUT/$name.vidsoft.o" $objs -lm
  )
}
case $1 in
x64) yab yab-x64 "${CC:-cc}" ar "" platform=unix ;;
a64) yab yab-a64 "${CC_A64:-aarch64-linux-gnu-gcc}" "${AR_A64:-aarch64-linux-gnu-ar}" -static platform=arcs ;;
ref)
  M=${MEDNAFEN:?MEDNAFEN= names the Mednafen 1.32.1 source tree}
  {
    echo '// Mednafen 1.32.1, ss/vdp1.cpp, GetLine up to its erase (GPL-2.0-or-later), lifted by build.sh'
    sed -n '/^bool GetLine(/,/^ if(EraseYCounter <= EraseParams.y_end)$/p' "$M/mednafen/src/ss/vdp1.cpp" | sed '$d'
    echo ' return ret;'
    echo '}'
  } > "$OUT/mdfn_getline.inc"
  g++ -O2 -w -std=gnu++17 -DHAVE_CONFIG_H -fno-strict-aliasing -fwrapv \
    -I"$M/build-x86/include" -I"$M/mednafen/include" -I"$M/mednafen/src/ss" -I"$HERE" -I"$OUT" \
    -o "$OUT/mdfn" "$HERE/refs/mdfn.cpp" -static -Wl,--unresolved-symbols=ignore-all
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
