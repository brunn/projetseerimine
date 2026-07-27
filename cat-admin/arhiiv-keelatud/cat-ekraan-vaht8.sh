#!/usr/bin/env bash
# CAT ekraani-vaht v8 — ROLLI-TEADLIK + RESTRAINED (2026-07-24)
# Loeb ~/.config/cat-admin/ekraanid.cfg: DESKTOP_OUT, TV_OUT, PROJ_OUT, MODE
#   TV_OUT set   → LAIENDATUD (TV oma ekraan) + cat-tv fullscreen        (üks-instants)
#   PROJ_OUT set → cat-map (üks-instants); MODE=maping→peegeldus(kalibr), toolaud→laiendatud
#                  Iris Xe + peegeldus → LIBGL_ALWAYS_SOFTWARE=1 (Mesa-krahhi fix)
#   roll puudub / STOP-fail → EI forceeri (tava-kasutus + tava-maping VABA)
#   flock = üks vaht. Õrn keepalive (relaunch kui app suri). Ei võitle ekraaniga.
set +e
LOCK="$HOME/.cache/cat-vaht8.lock"; mkdir -p "$HOME/.cache" 2>/dev/null
exec 9>"$LOCK"; flock -n 9 || exit 0
export DISPLAY=:0
CFG="$HOME/.config/cat-admin/ekraanid.cfg"
ON="$HOME/.config/cat-admin/show-on"      # OPT-IN: show käib AINULT kui see lipp olemas (CAT-ADMIN loob/eemaldab)
LOG="$HOME/cat-vaht8.log"
log(){ echo "$(date +%H:%M:%S) $*" >> "$LOG" 2>/dev/null; }

is_iris(){ lspci 2>/dev/null | grep -qi "Iris Xe"; }
desktop_out(){ [ -n "$DESKTOP_OUT" ] && { echo "$DESKTOP_OUT"; return; }; xrandr 2>/dev/null | grep -oE '^(eDP|LVDS|DSI)[^ ]*' | head -1; }
mode_has(){ xrandr 2>/dev/null | sed -n "/^$1 connected/,/^[A-Za-z].* connected/p" | grep -qw "$2"; }
set_out(){ if [ -n "$2" ] && mode_has "$1" "$2"; then xrandr --output "$1" --mode "$2" --pos "$3" 2>/dev/null; else xrandr --output "$1" --auto --pos "$3" 2>/dev/null; fi; }

sea_ekraan(){
  local d ew px
  d=$(desktop_out); [ -z "$d" ] && return
  xrandr --output "$d" --primary --auto --pos 0x0 2>/dev/null
  ew=$(xrandr 2>/dev/null | sed -n "s/^$d connected[^0-9]*\([0-9]*\)x.*/\1/p" | head -1); [ -z "$ew" ] && ew=1920
  px=$ew
  if [ -n "$TV_OUT" ]; then
    set_out "$TV_OUT" "1920x1080" "${px}x0"          # TV LAIENDATUD, kõrge res (size-detekt → cat-tv)
    px=$(( px + 1920 ))
  fi
  if [ -n "$PROJ_OUT" ]; then
    if [ "$MODE" = "maping" ]; then
      xrandr --output "$PROJ_OUT" --same-as "$d" --auto 2>/dev/null   # peegeldus kalibreerimiseks
    else
      set_out "$PROJ_OUT" "1280x720" "${px}x0"        # projektor LAIENDATUD, MADALAM res (size-detekt → cat-map)
    fi
  fi
}

kaivita_tv(){ pgrep -x cat-tv >/dev/null && return; ( cd "$HOME/cat-tv" 2>/dev/null && setsid ./cat-tv >/tmp/cat-tv.log 2>&1 </dev/null & ); log "cat-tv käivitatud"; }
kaivita_map(){ pgrep -x cat-map >/dev/null && return; local pre=""; is_iris && pre="LIBGL_ALWAYS_SOFTWARE=1"; ( cd "$HOME/cat-map" 2>/dev/null && setsid env $pre ./cat-map >/tmp/cat-map.log 2>&1 </dev/null & ); log "cat-map käivitatud ($pre)"; }
stop_apps(){ pkill -x cat-tv 2>/dev/null; pkill -x cat-map 2>/dev/null; }
# ühendatud väliste-ekraanide hetktõmmis (nimi:res) — muutub hotplug'il VÕI res-revertil
ext_snapshot(){ xrandr 2>/dev/null | grep " connected" | grep -vE "^(eDP|LVDS|DSI)" | while read -r l; do o=$(echo "$l"|awk '{print $1}'); r=$(echo "$l"|grep -oE '[0-9]+x[0-9]+'|head -1); echo -n "$o:${r:-off},"; done; }

prev=""
while true; do
  # OPT-IN: show käib ainult show-on lipuga. Puudub → seiska show-appid ÜKS kord, siis masin VABA (tava-kasutus/tava-maping).
  if [ ! -f "$ON" ]; then [ "$prev" != "OFF" ] && { stop_apps; log "show-on puudub → tava-kasutus vaba"; prev="OFF"; }; sleep 4; continue; fi
  DESKTOP_OUT=""; TV_OUT=""; PROJ_OUT=""; MODE="toolaud"; [ -f "$CFG" ] && . "$CFG"
  if [ -z "$TV_OUT" ] && [ -z "$PROJ_OUT" ]; then prev="none"; sleep 4; continue; fi   # roll puudub → ära forceeri
  # Võti = config + ühendatud-väliste hetktõmmis. HOTPLUG (projektor lahti/tagasi, res-revert) → võti muutub → TAASTUS.
  # Kasutaja exit ILMA display-muutuseta → võti sama → jääb exit (ei resurrekteeri).
  key="on|$TV_OUT|$PROJ_OUT|$MODE|$(ext_snapshot)"
  if [ "$key" != "$prev" ]; then
    stop_apps; sleep 1                 # seiska (et appid uue geomeetria haaraks; väldib vana-ekraani cat-map)
    sea_ekraan; sleep 2                # sea õige layout (res+positsioon)
    [ -n "$TV_OUT" ] && kaivita_tv
    [ -n "$PROJ_OUT" ] && kaivita_map
    sleep 1
    prev="on|$TV_OUT|$PROJ_OUT|$MODE|$(ext_snapshot)"   # POST-setup olek → sea_ekraan res-muutus ei käivita lõputut tsüklit
    log "aktiveeritud/taastatud: $prev"
  fi
  # KEEPALIVE (ainult show-on): taasta surnud appid — crash-taastus (nt Iris Xe).
  # Peatamiseks eemalda show-on (siis stop_apps ülal). Vt cron hoiab vahi ennast elus.
  [ -n "$TV_OUT" ] && kaivita_tv
  [ -n "$PROJ_OUT" ] && kaivita_map
  sleep 4
done
