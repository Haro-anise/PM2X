#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)"
SOURCE_DIR="$(CDPATH= cd -- "$SCRIPT_DIR/../.." && pwd -P)"
BUILD_DIR="${1:?Usage: $0 <R36S-build-directory> [output.zip]}"
OUTPUT="${2:-$BUILD_DIR/PM2X_R36S.zip}"
OUTPUT="$(mkdir -p "$(dirname -- "$OUTPUT")" && realpath "$OUTPUT")"
bash "$SCRIPT_DIR/validate-r36s.sh" "$BUILD_DIR"
STAGE="$(mktemp -d "$BUILD_DIR/package.XXXXXX")"
trap 'rm -rf -- "$STAGE"' EXIT
PORT="$STAGE/ports"
APP="$PORT/pm2x"
mkdir -p "$APP"/{lib,game,saves,config,logs,soundfonts,roms,licenses}
install -m 0755 "$BUILD_DIR/bin/pm2x" "$APP/pm2x"
install -m 0755 "$SCRIPT_DIR/PM2X.sh" "$PORT/PM2X.sh"

install -m 0644 "$SOURCE_DIR/LICENSE" "$APP/licenses/LICENSE"
install -m 0644 "$SOURCE_DIR/THIRD_PARTY_NOTICES.md" "$APP/licenses/THIRD_PARTY_NOTICES.md"
install -m 0644 "$SOURCE_DIR/third_party/98fmplayer/LICENSE" "$APP/licenses/98fmplayer-LICENSE"
install -m 0644 "$SOURCE_DIR/platform/r36s/README-R36S.txt" "$APP/README.txt"
install -m 0644 "$SOURCE_DIR/platform/r36s/game-README.txt" "$APP/game/README.txt"
install -m 0644 "$SCRIPT_DIR/default-pm2x.cfg" "$APP/default-pm2x.cfg"
touch "$APP/config/.keep" "$APP/saves/.keep" "$APP/logs/.keep"
touch "$APP/soundfonts/.keep" "$APP/roms/.keep"
(cd "$STAGE" && {
  find ports -type f -print0 | sort -z | xargs -0 -r sha256sum
} > SHA256SUMS.txt)
(cd "$STAGE" && zip -qr PM2X_R36S.zip ports SHA256SUMS.txt)
unzip -t "$STAGE/PM2X_R36S.zip" >/dev/null
mv -f -- "$STAGE/PM2X_R36S.zip" "$OUTPUT"
printf 'Created R36S deployment: %s\n' "$OUTPUT"
