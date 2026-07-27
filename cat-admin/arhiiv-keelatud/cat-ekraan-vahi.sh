#!/usr/bin/env bash
# CAT ekraani-vaht v7 — MODE-teadlik, cat-map FULLSCREEN mõlemas režiimis.
#  - MODE=maping  → mapping SÜLEARVUTI ekraanil fullscreen. HDMI peegeldab eDP-d TÄIS-resolutsioonil
#    (--same-as eDP samal resolutsioonil), nii et cat-map täidab sülearvuti ekraani ja projektor näitab sama.
#  - MODE=toolaud → mapping PROJEKTORIL fullscreen. HDMI = PROJ_MODE (1024x768) laiendatud eDP-st paremale.
#  - Idempotent iga 3s (parandab GNOME/transmitter lähtestuse). cat-map relaunch režiimi/geom-muutusel.
#  - Kasutaja q väljub: EI resurrekteeri (käivitab ainult muutusel). flock = üks instants.
LOCK="$HOME/.cache/cat-ekraan-vahi.lock"; mkdir -p "$HOME/.cache" 2>/dev/null
exec 9>"$LOCK"; flock -n 9 || exit 0
export DISPLAY=:0
CFG="$HOME/.config/cat-admin/ekraanid.cfg"
PROJ_MODE="$(cat "$HOME/.config/cat-map/projektor-mode" 2>/dev/null)"; [ -z "$PROJ_MODE" ] && PROJ_MODE=1024x768
loe_mode(){ ( MODE=toolaud; [ -f "$CFG" ] && . "$CFG"; echo "${MODE:-toolaud}" ); }
edp_out(){ xrandr 2>/dev/null | grep -oE "^eDP[^ ]*" | head -1; }
edp_res(){ xrandr 2>/dev/null | sed -n 's/^eDP[^ ]* connected primary \([0-9]*x[0-9]*\).*/\1/p' | head -1; }
edp_w(){ xrandr 2>/dev/null | sed -n 's/^eDP[^ ]* connected primary \([0-9]*\)x.*/\1/p' | head -1; }
hdmi_geom(){ xrandr 2>/dev/null | grep "^$1 connected" | grep -oE "[0-9]+x[0-9]+\+[0-9]+\+[0-9]+"; }
valised(){ xrandr 2>/dev/null|grep " connected"|grep -vE "^(eDP|LVDS|DSI)"|awk '{print $1}'; }
loe_valine(){ valised | sort | tr '\n' ','; }
mode_olemas(){ xrandr 2>/dev/null | sed -n "/^$1 connected/,/ connected/p" | grep -qw "$2"; }
# Jõusta paigutus vastavalt MODE. Tagastab 0 (tõene) kui midagi muutus.
sea_ekraan(){
  local m muudetud=1 eo er ew o want cur
  m=$(loe_mode); eo=$(edp_out); er=$(edp_res); ew=$(edp_w); [ -z "$ew" ] && ew=1920; [ -z "$er" ] && er=1920x1080
  for o in $(valised); do
    if [ "$m" = "maping" ]; then
      # PEEGELDUS täis-resolutsioonil → cat-map täidab sülearvuti ekraani
      want="${er}+0+0"; cur=$(hdmi_geom "$o")
      [ "$cur" = "$want" ] && continue
      if mode_olemas "$o" "$er"; then xrandr --output "$o" --mode "$er" --same-as "$eo" 2>/dev/null
      else xrandr --output "$o" --same-as "$eo" --auto 2>/dev/null; fi
    else
      # LAIENDATUD → cat-map fullscreen projektoril
      want="${PROJ_MODE}+${ew}+0"; cur=$(hdmi_geom "$o")
      [ "$cur" = "$want" ] && continue
      if mode_olemas "$o" "$PROJ_MODE"; then xrandr --output "$o" --mode "$PROJ_MODE" --pos "${ew}x0" 2>/dev/null
      else xrandr --output "$o" --auto --pos "${ew}x0" 2>/dev/null; fi
    fi
    muudetud=0
  done
  return $muudetud
}
kaivita(){ pkill -x cat-map 2>/dev/null; sleep 1; setsid bash -c 'cd "$HOME/cat-map" && exec ./cat-map' >/tmp/cat-map.log 2>&1 </dev/null & disown 2>/dev/null; }
prev="$(loe_valine)"; prevmode="$(loe_mode)"
sea_ekraan; sleep 2
[ -n "$prev" ] && kaivita
while true; do
  sea_ekraan && korrigeeriti=1 || korrigeeriti=0
  cur="$(loe_valine)"; mode="$(loe_mode)"
  if [ "$cur" != "$prev" ] || [ "$mode" != "$prevmode" ]; then
    prev="$cur"; prevmode="$mode"
    if [ -n "$cur" ]; then sea_ekraan; kaivita
      echo "$(date +%H:%M:%S) väline=$cur mode=$mode → cat-map fullscreen" >> "$HOME/cat-ekraan-vahi.log"
    else pkill -x cat-map 2>/dev/null; echo "$(date +%H:%M:%S) väline kadus → seis" >> "$HOME/cat-ekraan-vahi.log"; fi
  elif [ "$korrigeeriti" = "1" ] && [ -n "$cur" ] && pgrep -x cat-map >/dev/null; then
    kaivita; echo "$(date +%H:%M:%S) geom korrigeeritud ($mode) → cat-map taas-fullscreen" >> "$HOME/cat-ekraan-vahi.log"
  fi
  sleep 3
done
