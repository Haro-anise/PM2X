#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)"
SOURCE_DIR="$(CDPATH= cd -- "$SCRIPT_DIR/../.." && pwd -P)"
SDK_ROOT="${R36S_SDK_ROOT:-$HOME/.cache/pm2x-r36s-sdk}"
BUILD_DIR="${1:-$SOURCE_DIR/build-r36s}"
BUILD_DIR="$(mkdir -p "$BUILD_DIR" && CDPATH= cd -- "$BUILD_DIR" && pwd -P)"
if [[ "${R36S_SKIP_SDK_PREPARE:-0}" != 1 ]]; then
  "$SCRIPT_DIR/prepare-sdk-r36s.sh" "$SDK_ROOT"
fi

export R36S_TOOLCHAIN="${R36S_TOOLCHAIN:-$SDK_ROOT/arm-gnu-toolchain-11.3.rel1-x86_64-aarch64-none-linux-gnu}"
export R36S_SYSROOT="${R36S_SYSROOT:-$SDK_ROOT/gcc-arm-9.2-2019.12-x86_64-aarch64-none-linux-gnu/aarch64-none-linux-gnu/libc}"
export R36S_COMPAT_INCLUDE="${R36S_COMPAT_INCLUDE:-$SDK_ROOT/pm2x-r36s-compat-include}"
mkdir -p "$R36S_COMPAT_INCLUDE"
ln -sfn "$R36S_SYSROOT/usr/include/pthread.h" "$R36S_COMPAT_INCLUDE/pthread.h"
CMAKE="${R36S_CMAKE:-cmake}"
TRIPLE=aarch64-none-linux-gnu
test -x "$R36S_TOOLCHAIN/bin/$TRIPLE-g++"
command -v "$CMAKE" >/dev/null
test -f "$R36S_SYSROOT/usr/include/SDL2/SDL.h"

"$CMAKE" -S "$SOURCE_DIR" -B "$BUILD_DIR/cmake" \
  -DCMAKE_TOOLCHAIN_FILE="$SCRIPT_DIR/toolchain-r36s.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_SKIP_RPATH=TRUE \
  -DCMAKE_SKIP_INSTALL_RPATH=TRUE \
  -DCMAKE_BUILD_WITH_INSTALL_RPATH=FALSE \
  -DPM2X_R36S_PORT=ON \
  -DBUILD_TESTING=OFF \
  -DPM2X_ENABLE_MT32EMU="${PM2X_ENABLE_MT32EMU:-ON}"

JOBS="${R36S_BUILD_JOBS:-4}"
"$CMAKE" --build "$BUILD_DIR/cmake" --target pm2x -j"$JOBS"
mkdir -p "$BUILD_DIR/bin"
cp "$BUILD_DIR/cmake/pm2x" "$BUILD_DIR/bin/pm2x"
"$R36S_TOOLCHAIN/bin/$TRIPLE-strip" --strip-unneeded "$BUILD_DIR/bin/pm2x"
bash "$SCRIPT_DIR/validate-r36s.sh" "$BUILD_DIR"
file "$BUILD_DIR/bin/pm2x"
printf 'Built PM2X for R36S: %s\n' "$BUILD_DIR/bin/pm2x"
