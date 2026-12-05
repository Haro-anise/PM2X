#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)"
SDK_ROOT="${1:-${R36S_SDK_ROOT:-$HOME/.cache/pm2x-r36s-sdk}}"
DOWNLOADS="$SDK_ROOT/downloads"
SYSROOT_ARCHIVE="$DOWNLOADS/gcc-arm-9.2-2019.12-x86_64-aarch64-none-linux-gnu.tar.xz"
SYSROOT_TOOLCHAIN="$SDK_ROOT/gcc-arm-9.2-2019.12-x86_64-aarch64-none-linux-gnu"
ARM_ARCHIVE="$DOWNLOADS/arm-gnu-toolchain-11.3.rel1-x86_64-aarch64-none-linux-gnu.tar.xz"
ARM_TOOLCHAIN="$SDK_ROOT/arm-gnu-toolchain-11.3.rel1-x86_64-aarch64-none-linux-gnu"
mkdir -p "$DOWNLOADS"

download() {
  local url="$1" destination="$2"
  if [[ ! -s "$destination" ]]; then
    curl -fL --retry 3 --retry-delay 2 "$url" -o "$destination"
  fi
}
verify() {
  printf '%s  %s\n' "$1" "$2" | sha256sum -c -
}

# GCC 9.2 and the Ubuntu Eoan SDL2 sysroot provide the target sysroot. GCC 11.3 supplies the C++20 library used by PM2X. The
# R36S compatibility object binds the newer libstdc++ math references to the
# GLIBC_2.17 ABI and supplies Eoan's missing single-thread marker.
if [[ ! -x "$SYSROOT_TOOLCHAIN/bin/aarch64-none-linux-gnu-g++" ]]; then
  if [[ -n "${R36S_GCC9_ARCHIVE:-}" ]]; then
    cp "$R36S_GCC9_ARCHIVE" "$SYSROOT_ARCHIVE"
  else
    download \
      'https://armkeil.blob.core.windows.net/developer/Files/downloads/gnu-a/9.2-2019.12/binrel/gcc-arm-9.2-2019.12-x86_64-aarch64-none-linux-gnu.tar.xz' \
      "$SYSROOT_ARCHIVE"
  fi
  verify 8dfe681531f0bd04fb9c53cf3c0a3368c616aa85d48938eebe2b516376e06a66 "$SYSROOT_ARCHIVE"
  if xz -t "$SYSROOT_ARCHIVE" >/dev/null 2>&1; then
    tar -xJf "$SYSROOT_ARCHIVE" -C "$SDK_ROOT" --no-same-owner --no-same-permissions
  else
    tar -xf "$SYSROOT_ARCHIVE" -C "$SDK_ROOT" --no-same-owner --no-same-permissions
  fi
fi

if [[ ! -x "$ARM_TOOLCHAIN/bin/aarch64-none-linux-gnu-g++" ]]; then
  download \
    'https://developer.arm.com/-/media/Files/downloads/gnu/11.3.rel1/binrel/arm-gnu-toolchain-11.3.rel1-x86_64-aarch64-none-linux-gnu.tar.xz' \
    "$ARM_ARCHIVE"
  verify 50cdef6c5baddaa00f60502cc8b59cc11065306ae575ad2f51e412a9b2a90364 "$ARM_ARCHIVE"
  tar -xJf "$ARM_ARCHIVE" -C "$SDK_ROOT" --no-same-owner --no-same-permissions
fi

while read -r checksum package; do
  [[ -n "${checksum:-}" ]] || continue
  local_archive="$DOWNLOADS/$package"
  case "$package" in
    libsdl2-2.0-0_*|libsdl2-dev_*) url="https://old-releases.ubuntu.com/ubuntu/pool/universe/libs/libsdl2/$package" ;;
    *) echo "Unknown sysroot package: $package" >&2; exit 1 ;;
  esac
  download "$url" "$local_archive"
  verify "$checksum" "$local_archive"
done < "$SCRIPT_DIR/sysroot-packages.sha256"

SYSROOT="$SYSROOT_TOOLCHAIN/aarch64-none-linux-gnu/libc"
while read -r _ package; do
  [[ -n "${package:-}" ]] || continue
  dpkg-deb -x "$DOWNLOADS/$package" "$SYSROOT"
done < "$SCRIPT_DIR/sysroot-packages.sha256"
if [[ ! -e "$SYSROOT/lib/ld-linux-aarch64.so.1" && -f "$SYSROOT/lib64/ld-2.30.so" ]]; then
  mkdir -p "$SYSROOT/lib"
  ln -s ../lib64/ld-2.30.so "$SYSROOT/lib/ld-linux-aarch64.so.1"
fi

GXX="$ARM_TOOLCHAIN/bin/aarch64-none-linux-gnu-g++"
[[ "$("$GXX" -dumpmachine)" == "aarch64-none-linux-gnu" ]] || {
  echo "Unexpected compiler target from $GXX" >&2; exit 1;
}
[[ "$("$GXX" -dumpfullversion)" == "11.3.1" ]] || {
  echo "Expected Arm GNU 11.3.1 at $GXX" >&2; exit 1;
}
grep -Eq '^#[[:blank:]]*define[[:blank:]]+__GLIBC_MINOR__[[:blank:]]+30[[:blank:]]*$' "$SYSROOT/usr/include/features.h" || {
  echo "Expected the pinned Eoan glibc 2.30 sysroot at $SYSROOT" >&2; exit 1;
}
[[ -f "$SYSROOT/usr/include/SDL2/SDL.h" ]] || {
  echo "SDL2 development headers are missing from $SYSROOT" >&2; exit 1;
}

printf 'R36S_SDK_ROOT=%s\n' "$SDK_ROOT"
printf 'R36S_TOOLCHAIN=%s\n' "$ARM_TOOLCHAIN"
printf 'R36S_SYSROOT=%s\n' "$SYSROOT"
