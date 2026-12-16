#!/bin/sh
# Usage: ./build.sh /path/to/DA145xx_SDK/6.0.22.1401 [extra cmake args...]
# Needs: arm-none-eabi-gcc on PATH (13.x tested), cmake, python3, your own copy of the Renesas SDK
# 6.0.22.1401, and a ring key (tools/gen-key.sh once, or pass -DRING_KEY=<32 hex>).
# Output: build/DA14531_App.bin (the flasher wraps it in its 64-byte header).
set -e
cd "$(dirname "$0")"
[ $# -ge 1 ] || { sed -n 2,6p "$0"; exit 1; }
SDK=$1; shift
python3 tools/fetch-sdk-files.py "$SDK"
KEYARG=""
case " $* " in *" -DRING_KEY="*|*" -DRING_KEY_FILE="*) ;; *) KEYARG="-DRING_KEY_FILE=$PWD/keys/ring.key";; esac
rm -rf build
cmake -DDEVICE_NAME=DA14531_App -DCMAKE_BUILD_TYPE=DEBUG -DCMAKE_TOOLCHAIN_FILE=gcc/arm-none-eabi.cmake \
      -DGCC_TOOLCHAIN_PATH="${GCC_TOOLCHAIN_PATH:-/usr}" -DDIALOG_SDK_PATH="$SDK" $KEYARG "$@" -S . -B build
cmake --build build -j
