#!/bin/bash

PORT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)" || exit 72
APP_DIR="$PORT_DIR/pm2x"
GAME_DIR="${PM2X_GAME_DIR:-$APP_DIR/game}"
SAVE_DIR="${PM2X_SAVE_DIR:-$APP_DIR/saves}"
LOG_DIR="$APP_DIR/logs"
LOG_FILE="$LOG_DIR/pm2x-launch.log"
if ! mkdir -p "$LOG_DIR" 2>/dev/null || ! ( : > "$LOG_FILE" ) 2>/dev/null; then
  LOG_FILE="$(mktemp /tmp/pm2x-launch.XXXXXX)" || exit 73
  printf '[PM2X-R36S] Startup log: %s\n' "$LOG_FILE" >&2
fi
exec >> "$LOG_FILE" 2>&1
log() { printf '[PM2X-R36S] %s\n' "$*"; }
log "launcher=$0 port=$PORT_DIR app=$APP_DIR"
if ! mkdir -p "$SAVE_DIR"; then
  log "Cannot create save directory: $SAVE_DIR"
  exit 73
fi

# PortMaster helpers expect controlfolder and may read unset firmware variables.
for controlfolder in \
  "${PORTMASTER_HOME:-}" \
  /opt/system/Tools/PortMaster \
  /opt/tools/PortMaster \
  "${XDG_DATA_HOME:-$HOME/.local/share}/PortMaster" \
  "$PORT_DIR/PortMaster" \
  /roms/tools/PortMaster \
  /roms2/tools/PortMaster \
  /roms/ports/PortMaster \
  /roms2/ports/PortMaster; do
  [[ -n "$controlfolder" && -r "$controlfolder/control.txt" ]] && break
done
if [[ -r "$controlfolder/control.txt" ]]; then
  log "PortMaster control: $controlfolder/control.txt"
  source "$controlfolder/control.txt"
  if [[ -n "${CFW_NAME:-}" && -r "$controlfolder/mod_${CFW_NAME}.txt" ]]; then
    source "$controlfolder/mod_${CFW_NAME}.txt"
  fi
  if type get_controls >/dev/null 2>&1; then get_controls; fi
else
  log 'PortMaster control.txt not found; using firmware SDL environment'
fi

R36S_MAP='1900bb3e4b4800000011000000010000,GO-Super Gamepad,a:b1,b:b0,x:b2,y:b3,leftshoulder:b4,rightshoulder:b5,lefttrigger:b6,righttrigger:b7,dpup:b8,dpdown:b9,dpleft:b10,dpright:b11,back:b12,start:b13,guide:b14,leftstick:b15,rightstick:b16,leftx:a0,lefty:a1,rightx:a2,righty:a3,platform:Linux,'
BASE_CONTROLLER_MAP="${sdl_controllerconfig:-${SDL_GAMECONTROLLERCONFIG:-}}"
if [[ -n "$BASE_CONTROLLER_MAP" ]]; then
  export SDL_GAMECONTROLLERCONFIG="$BASE_CONTROLLER_MAP"$'\n'"$R36S_MAP"
else
  export SDL_GAMECONTROLLERCONFIG="$R36S_MAP"
fi
export PM2X_PORT_ROOT="$APP_DIR"
export PM2X_SAVE_DIR="$SAVE_DIR"
export PM2X_GM_SF2="${PM2X_GM_SF2:-$APP_DIR/soundfonts/TimGM6mb.sf2}"
export PM2X_MT32_ROM_DIR="${PM2X_MT32_ROM_DIR:-$APP_DIR/roms}"
export LD_LIBRARY_PATH="$APP_DIR/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export LANG="${LANG:-C.UTF-8}"

finish() {
  local status="$1"
  log "exit_status=$status"
  type pm_finish >/dev/null 2>&1 && pm_finish || true
  exit "$status"
}
log "start=$(date -u '+%Y-%m-%dT%H:%M:%SZ') arch=$(uname -m) SDL_VIDEODRIVER=${SDL_VIDEODRIVER:-unset} SDL_AUDIODRIVER=${SDL_AUDIODRIVER:-unset}"
log "app=$APP_DIR game=$GAME_DIR"
if [[ ! -x "$APP_DIR/pm2x" ]]; then log 'missing executable pm2x'; finish 69; fi
if [[ ! -f "$GAME_DIR/LIBINDEX.DIR" || ! -f "$GAME_DIR/FONT.BMP" ]]; then
  log 'Japanese PC-98 game data are incomplete; see game/README.txt'; finish 2
fi
if command -v ldd >/dev/null 2>&1; then ldd "$APP_DIR/pm2x" || true; fi
# Read-only snapshot for distinguishing PCM routing from a muted codec.
if [[ -r /proc/asound/cards ]]; then
  log 'ALSA cards:'
  cat /proc/asound/cards
  if command -v amixer >/dev/null 2>&1; then
    rk817_card="$(awk 'tolower($0) ~ /rk817/ && $1 ~ /^[0-9]+$/ {print $1; exit}' /proc/asound/cards)"
    if [[ -n "$rk817_card" ]]; then
      log "ALSA RK817 card $rk817_card mixer:"
      amixer -c "$rk817_card" scontents || true
    fi
  fi
fi
cd "$APP_DIR" || finish 72
while :; do
  "$APP_DIR/pm2x" "$GAME_DIR"
  status=$?
  [[ "$status" == 75 ]] || break
  log "game reset requested; restarting PM2X"
  sleep 0.3
done
finish "$status"
