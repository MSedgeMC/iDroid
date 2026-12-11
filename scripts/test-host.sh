#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later

# Builds and runs the host-side tests (tests/host) on the device, or on this machine with
# IDROID_TARGET=local (scripts/device.sh). Only there may a build/host test brought from
# another machine's build be run, where there is no NDK (it has none for arm64 Linux).
#   scripts/test-host.sh [build]    build: only builds (for another machine to run)
set -e
cd "$(dirname "$0")/.."
export ANDROID_SERIAL="${ANDROID_SERIAL:-emulator-5554}"
NDK="${ANDROID_NDK:-$HOME/dev/env/android-sdk/ndk/29.0.14206865}"
CXX="$(ls -d "$NDK"/toolchains/llvm/prebuilt/*/bin 2>/dev/null | head -1)/clang++"
TARGET="${IDROID_TARGET:-shell}"
case "$TARGET" in
  shell|app|local) ;;
  *) echo "IDROID_TARGET=$TARGET: shell, app or local" >&2; exit 1 ;;
esac
mkdir -p build/host
if [ -x "$CXX" ]; then
  "$CXX" --target=aarch64-linux-android33 -std=gnu++20 -O2 -static -fno-exceptions -fno-rtti \
    tests/host/locktest.cpp kernel/shm.cpp -o build/host/locktest
  # proctest drives kernel/proc.cpp's process table; --gc-sections drops what it
  # does not reach, so only the pieces it calls have to be there.
  "$CXX" --target=aarch64-linux-android33 -std=gnu++20 -O2 -static -fno-exceptions -fno-rtti \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    tests/host/proctest.cpp kernel/proc.cpp kernel/shm.cpp -o build/host/proctest
elif [ "$1" = build ] || [ "$TARGET" != local ]; then
  echo "test-host.sh: no NDK ($NDK)" >&2; exit 1
elif [ ! -f build/host/locktest ] || [ ! -f build/host/proctest ]; then
  echo "test-host.sh: no NDK ($NDK) and no build/host tests from another machine" >&2; exit 1
fi
[ "$1" = build ] && exit 0
if [ "$TARGET" = local ]; then
  . scripts/device.sh
  chmod 755 build/host/locktest build/host/proctest
  build/host/locktest
  exec build/host/proctest
fi
adb push -q build/host/locktest /data/local/tmp/idroid/locktest >/dev/null
adb shell /data/local/tmp/idroid/locktest
adb push -q build/host/proctest /data/local/tmp/idroid/proctest >/dev/null
adb shell /data/local/tmp/idroid/proctest
