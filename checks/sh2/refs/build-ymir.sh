#!/bin/bash
# Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
# build-ymir.sh OUT: the SH-2 check's Ymir reference, ymir.cpp linked with the Ymir checkout's own build
# of its core (YMIR=, required; its build holds libymir-core.a,
# built with the flags below).
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
Y=${YMIR:?YMIR= names the Ymir checkout, built}
B=$Y/build/ymir
g++ -O2 -w -std=c++20 -DNDEBUG -DYmir_DEV_ASSERTIONS=0 -DYmir_DEV_BUILD=0 -DYmir_ENABLE_DEVLOG=0 -DYmir_EXTRA_INLINING=0 \
  -DYmir_FF_HOST_CD_DRIVES=0 -DYmir_core_STATIC_DEFINE -DYMIR_PLATFORM_HAS_DIRECT3D=0 -DYMIR_PLATFORM_HAS_METAL=0 -DYMIR_PLATFORM_HAS_VULKAN=0 \
  -I"$Y/libs/ymir-core/include" -I"$B/libs/ymir-core/include" -I"$Y/vendor/fmt/include" -I"$Y/vendor/mio/include" \
  -I"$Y/vendor/concurrentqueue/concurrentqueue" -I"$Y/vendor/xxHash/xxHash" -I"$HERE/.." \
  -o "$1/ymir" "$HERE/ymir.cpp" "$B/libs/ymir-core/libymir-core.a" "$B/vendor/fmt/libfmt.a" "$B/vendor/xxHash/libxxHash.a" \
  "$B/vendor/libchdr/libchdr-static.a" "$B/vendor/libchdr/libchdr/deps/lzma-26.02/libchdr-lzma.a" \
  "$B/vendor/libchdr/libchdr/deps/zstd-1.5.7/libzstd.a" "$B/vendor/libchdr/libchdr/deps/miniz-3.1.2/libminiz.a" -lpthread
