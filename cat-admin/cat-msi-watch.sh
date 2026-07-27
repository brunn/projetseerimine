#!/usr/bin/env bash
# ── MSI-vaht ──────────────────────────────────────────────────────────────
# Cron jooksutab iga 5 min. Kui MSI tuleb online ja pole veel paigaldatud:
# paigalda CAT projekt (deps + cat-admin/cat-tv/cat-map + ehita + test), sea lipp.
# Kui valmis, lipp `~/cat-admin/.msi-synced` väldib kordust (kustuta käsitsi et uuesti).
set -u
FLAG="$HOME/cat-admin/.msi-synced"
SSH="ssh -o ConnectTimeout=6 -o BatchMode=yes -o StrictHostKeyChecking=no"
TS="$(date '+%Y-%m-%d %H:%M:%S')"

[ -f "$FLAG" ] && exit 0                                   # juba tehtud

$SSH msi 'echo ok' 2>/dev/null | grep -q ok || { echo "$TS  MSI offline — ootan"; exit 0; }

echo "$TS  MSI ONLINE → paigaldan CAT projekti"
DEPS="build-essential libsdl2-dev libsdl2-ttf-dev libgl-dev libavformat-dev libavcodec-dev libswscale-dev libavutil-dev"
echo "  [deps] apt install..."
$SSH msi "echo 1234 | sudo -S -p '' bash -c 'DEBIAN_FRONTEND=noninteractive apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -y $DEPS'" 2>&1 | tail -2

for p in cat-admin cat-tv cat-map; do
  rsync -rltz --delete --exclude '.git' --exclude '*.o' --exclude '.thumbs' --exclude '.converting' \
        -e "$SSH" "$HOME/$p/" "msi:~/$p/" >/dev/null 2>&1 && echo "  [rsync] $p ✓" || echo "  [rsync] $p ✗"
done
$SSH msi 'chmod +x ~/cat-admin/cat-admin ~/cat-admin/*.sh 2>/dev/null'

ok=1
for p in cat-tv cat-map; do
  if $SSH msi "cd ~/$p && make >/tmp/$p-build.log 2>&1"; then echo "  [build] $p EHITATUD"
  else echo "  [build] $p VIGA (msi:/tmp/$p-build.log)"; ok=0; fi
done
echo "  [test]$($SSH msi 'for p in cat-tv cat-map; do [ -x ~/$p/$p ] && printf " %s:ldd-miss=%s" "$p" "$(ldd ~/$p/$p 2>/dev/null | grep -c "not found")"; done' 2>/dev/null)"

if [ "$ok" = 1 ]; then touch "$FLAG"; echo "$TS  MSI CAT paigaldatud ✓ — lipp seatud, vaht peatub"
else echo "$TS  MSI paigaldus poolik — proovin järgmisel korral uuesti"; fi
