#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)"
BUILD_DIR="${1:?Usage: $0 <R36S-build-directory>}"
READELF=readelf
if [[ -n "${R36S_TOOLCHAIN:-}" ]]; then
  READELF="$R36S_TOOLCHAIN/bin/aarch64-none-linux-gnu-readelf"
fi
BIN="$BUILD_DIR/bin/pm2x"
command -v "$READELF" >/dev/null
test -s "$BIN"
file "$BIN" | grep -q 'ARM aarch64'
"$READELF" -l "$BIN" | grep -q '/lib/ld-linux-aarch64.so.1'
NEEDED="$("$READELF" -d "$BIN" | sed -n 's/.*Shared library: \[\(.*\)\].*/\1/p')"
printf '%s\n' "$NEEDED" | grep -Eq '^libSDL2(-2\.0)?\.so'
if printf '%s\n' "$NEEDED" | grep -Eq '^lib(stdc\+\+|gcc_s)\.so'; then
  echo 'FAIL: the C++ runtime must be statically linked for ArkOS' >&2; exit 1
fi
if "$READELF" -d "$BIN" | grep -E 'RPATH|RUNPATH'; then
  echo 'FAIL: executable contains RPATH/RUNPATH' >&2; exit 1
fi

check_glibc_ceiling() {
  local artifact="$1" label="$2" maximum
  maximum="$("$READELF" --version-info "$artifact" 2>/dev/null | \
    grep -oE 'GLIBC_[0-9]+\.[0-9]+' | sort -Vu | tail -1 || true)"
  if [[ -n "$maximum" ]]; then
    python3 - "$maximum" "$label" <<'PY'
import sys
v = tuple(map(int, sys.argv[1].split('_', 1)[1].split('.')))
if v > (2, 27):
    raise SystemExit(f"FAIL: {sys.argv[2]} requires {sys.argv[1]}, above the ArkOS reference ceiling GLIBC_2.27")
print(f"PASS: {sys.argv[2]} maximum GLIBC requirement {sys.argv[1]}")
PY
  fi
}
check_glibc_ceiling "$BIN" "pm2x"
bash -n "$SCRIPT_DIR/PM2X.sh"
printf 'PASS: AArch64 ArkOS loader, SDL2, static C++ runtime, no RPATH\n'
