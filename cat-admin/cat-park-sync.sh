#!/usr/bin/env bash
# ╔══════════════════════════════════════════════════════════════════════╗
# ║  CAT-PARK-SYNC — ühtlusta CAT-ADMIN + CAT-TV + CAT-MAP kogu pargis    ║
# ║                                                                       ║
# ║  Käivita kui KÕIK arvutid on pargis (Tailscale-võrgus) üleval.        ║
# ║  Kopeerib selle (x395 = tõe-allikas) arvuti lähtekoodi igale masinale ║
# ║  vastavalt rollile, ehitab kohapeal (make), seab cat-admini.          ║
# ║  Tulemus: kogu park jookseb IDENTSET versiooni → töötab kooskõlas.    ║
# ║                                                                       ║
# ║  Kasutus:                                                             ║
# ║    bash cat-park-sync.sh            # küsib kinnitust, sünkib online   ║
# ║    bash cat-park-sync.sh --dry-run  # näita mida teeks, ära tee       ║
# ║    bash cat-park-sync.sh --yes      # ära küsi kinnitust              ║
# ╚══════════════════════════════════════════════════════════════════════╝
set -u

SRC="$HOME"                                   # lähtekood siin (x395)
MESH_KEY="$HOME/.ssh/cat_map_ed25519"
DRY=0; YES=0
for a in "$@"; do case "$a" in --dry-run) DRY=1;; --yes|-y) YES=1;; esac; done

R=$'\e[0m'; B=$'\e[1m'; ROH=$'\e[32m'; PUN=$'\e[31m'; KOL=$'\e[33m'; TYR=$'\e[36m'; HALL=$'\e[90m'

# ── Park: nimi  TS-IP  ssh-user  TV?  MAP?  (sama register kui cat-admin/MASINAD) ──
PARK=(
  "x395  100.64.90.40   kasutaja  tv  map"
  "m5    100.103.33.3   brunn     tv  map"
  "m7    100.86.222.1   kasutaja  tv  map"
  "t420  100.67.36.111  brunn     tv  map"
  "dellv 100.74.185.19  kasutaja  tv  map"
  "sonic 100.103.0.51   user      tv  map"
  "della 100.88.143.78  kasutaja  tv  map"
  "dellb 100.74.207.51  kasutaja  tv  map"
  "msi   100.66.154.114 user      tv  map"
  "surf  100.111.178.105 brunn     tv  map"
  "e31   100.76.35.125  kasutaja  tv  map"
  "dells 100.105.63.107 kasutaja  tv  map"
)
# Masinad mida sünk EI puuduta (nimi tühikutega ümbritsetud)
SKIP_HOSTS=" e31 "
MYIP=$(tailscale ip -4 2>/dev/null | head -1)

# rsync-i välistused — ainult allikas, mitte build-praht ega git
EXCL=(--exclude '.git' --exclude '*.o' --exclude '.converting' --exclude '.thumbs')

SSH() { ssh -o ConnectTimeout=4 -o BatchMode=yes -o StrictHostKeyChecking=no -i "$MESH_KEY" "$@"; }
say()  { echo -e "$@"; }

online() { # $1=user@ip  (timeout ei saa shell-funktsiooni käivitada → ssh otse)
  [ "$DRY" = 1 ] && { return 0; }
  timeout 8 ssh -o ConnectTimeout=4 -o BatchMode=yes -o StrictHostKeyChecking=no \
    -i "$MESH_KEY" "$1" 'echo ok' 2>/dev/null | grep -q ok
}

# rsync üks projekt-kaust masinasse + ehita
juuruta() { # $1=user@ip  $2=projekt (cat-tv|cat-map|cat-admin)
  local dst="$1" proj="$2"
  if [ "$DRY" = 1 ]; then say "    ${HALL}[dry] rsync ~/$proj/ → $dst:~/$proj/  + make${R}"; return 0; fi
  rsync -rltz --delete "${EXCL[@]}" -e "ssh -o ConnectTimeout=4 -o StrictHostKeyChecking=no -i $MESH_KEY" \
        "$SRC/$proj/" "$dst:~/$proj/" >/dev/null 2>&1 || { say "    ${PUN}✗ rsync $proj${R}"; return 1; }
  if [ "$proj" = "cat-admin" ]; then
    SSH "$dst" "chmod +x ~/cat-admin/cat-admin ~/cat-admin/*.sh 2>/dev/null" >/dev/null 2>&1
    say "    ${ROH}✓ $proj (kopeeritud)${R}"
  else
    if SSH "$dst" "cd ~/$proj && make >/tmp/${proj}-build.log 2>&1"; then
      say "    ${ROH}✓ $proj (ehitatud)${R}"
    else
      say "    ${PUN}✗ $proj make ebaõnnestus (vt sihtmasinal /tmp/${proj}-build.log)${R}"; return 1
    fi
  fi
}

say "${B}${TYR}═══ CAT-PARK-SYNC ═══${R}  ühtlusta CAT-ADMIN/CAT-TV/CAT-MAP üle pargi"
say "${DIM:-}Allikas: ${KOL}x395${R} ($MYIP).  $([ $DRY = 1 ] && echo "${KOL}DRY-RUN${R}")"
say ""

if [ "$YES" != 1 ] && [ "$DRY" != 1 ]; then
  printf "Sünkin lähtekoodi + ehitan KÕIGIS online-masinates. Jätka? (j/e): "
  read -r k; [ "$k" = "j" ] || { echo "katkestatud"; exit 0; }
fi

OK=0; SKIP=0; FAIL=0
for rida in "${PARK[@]}"; do
  set -- $rida; nimi="$1"; ip="$2"; user="$3"; on_tv="$4"; on_map="$5"
  say "${B}$nimi${R} ${HALL}($ip, $user · tv=$on_tv map=$on_map)${R}"
  if [[ "$SKIP_HOSTS" == *" $nimi "* ]]; then
    say "    ${HALL}— välja jäetud (SKIP_HOSTS)${R}"; SKIP=$((SKIP+1)); continue
  fi
  if [ "$ip" = "$MYIP" ]; then
    say "    ${HALL}— allikmasin ise, vahele${R}"; SKIP=$((SKIP+1)); continue
  fi
  if ! online "$user@$ip"; then
    say "    ${PUN}offline — vahele (käivita sünk uuesti kui see masin pargis)${R}"; SKIP=$((SKIP+1)); continue
  fi
  rc=0
  juuruta "$user@$ip" cat-admin || rc=1
  [ "$on_tv"  = "tv"  ] && { juuruta "$user@$ip" cat-tv  || rc=1; }
  [ "$on_map" = "map" ] && { juuruta "$user@$ip" cat-map || rc=1; }
  if [ "$rc" = 0 ]; then OK=$((OK+1)); else FAIL=$((FAIL+1)); fi
done

say ""
say "${B}Kokkuvõte:${R} ${ROH}$OK ühtlustatud${R} · ${KOL}$SKIP vahele${R} · ${PUN}$FAIL viga${R}"
[ "$SKIP" -gt 1 ] && say "${HALL}Mõned masinad olid offline — käivita sünk uuesti kui kõik pargis, et kogu park oleks identne.${R}"
[ "$DRY" = 1 ] && say "${KOL}(dry-run — midagi ei muudetud)${R}"
