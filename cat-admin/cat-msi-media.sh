#!/usr/bin/env bash
# Lõpeta MSI CATMAP-media sünk (resume --partial) kui MSI online ja pole täielik.
set -u
FLAG="$HOME/cat-admin/.msi-media-done"
LOCK="$HOME/cat-admin/.msi-media.lock"
SSH="ssh -o ConnectTimeout=6 -o BatchMode=yes -o StrictHostKeyChecking=no"
TS="$(date '+%Y-%m-%d %H:%M:%S')"
[ -f "$FLAG" ] && exit 0
exec 9>"$LOCK"; flock -n 9 || exit 0            # väldi kattuvaid jookse
$SSH msi 'echo ok' 2>/dev/null | grep -q ok || { echo "$TS  MSI offline — ootan"; exit 0; }
src=$(ls "$HOME"/Videod/CATMAP/WEBM/*.webm 2>/dev/null | wc -l)
dst=$($SSH msi 'ls ~/Videod/CATMAP/WEBM/*.webm 2>/dev/null | wc -l' 2>/dev/null); dst=${dst:-0}
if [ "$src" -gt 0 ] && [ "$dst" -ge "$src" ]; then
  echo "$TS  MSI CATMAP täielik ($dst/$src) — lipp, vaht peatub"; touch "$FLAG"; exit 0
fi
echo "$TS  MSI CATMAP $dst/$src — jätkan rsync (--partial)"
$SSH msi 'mkdir -p ~/Videod/CATMAP'
rsync -rlt --partial --timeout=180 -e "$SSH" "$HOME"/Videod/CATMAP/ msi:Videod/CATMAP/ >/dev/null 2>&1
dst=$($SSH msi 'ls ~/Videod/CATMAP/WEBM/*.webm 2>/dev/null | wc -l' 2>/dev/null); dst=${dst:-0}
if [ "$dst" -ge "$src" ]; then touch "$FLAG"; echo "$TS  MSI CATMAP VALMIS ($dst) ✓"
else echo "$TS  MSI CATMAP $dst/$src — pooleli, jätkan järgmisel korral"; fi
