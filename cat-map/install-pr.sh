#!/bin/bash
# CAT-MAP paigaldus uuele PR-arvutile.
# Kasutus:   bash install-pr.sh <TARGET_SSH_HOST>      # nt: t420  v  sonic
#
# Eeldused:
#   - SSH ligipääs sihtmasinale (Tailscale)
#   - Sihtmasinal Ubuntu 22.04+ v sarnane
#   - Pärast: vajuta CAT-MAP-i klahv 'A', vali peaarvuti = x395

set -euo pipefail

TARGET="${1:-}"
if [[ -z "$TARGET" ]]; then
    echo "Kasutus: $0 <ssh_host>  (nt: t420, sonic, dellv)"
    exit 1
fi

# 1) Tuvasta sihtmasin Tailscale ID-st
TARGET_IP=$(ssh "$TARGET" 'tailscale ip -4 2>/dev/null | head -1')
case "$TARGET_IP" in
    100.64.90.40)  PR=1; HOST_NIMI=x395  ;;
    100.74.185.19) PR=2; HOST_NIMI=dellv ;;
    100.67.36.111) PR=3; HOST_NIMI=t420  ;;
    100.103.0.51)  PR=4; HOST_NIMI=sonic ;;
    100.86.222.1)  PR=5; HOST_NIMI=m7    ;;
    100.88.143.78) PR=6; HOST_NIMI=della ;;
    100.74.207.51) PR=7; HOST_NIMI=dellb ;;
    *) echo "Tundmatu Tailscale IP: $TARGET_IP — pole PR1..7 hulgas"; exit 2 ;;
esac

echo "→ Sihtmasin: $HOST_NIMI (PR$PR, $TARGET_IP)"

# 2) Sõltuvuste paigaldus
echo "→ Paigaldan sõltuvused..."
ssh "$TARGET" 'sudo -n apt-get install -y libsdl2-dev libsdl2-ttf-dev libavformat-dev libavcodec-dev libswscale-dev libavutil-dev jq zenity 2>&1 | tail -3 || echo "MÄRKUS: sudo võis küsida parooli — paigalda käsitsi kui ebaõnnestus"'

# 3) Rsync source
echo "→ Rsync ~/cat-map → $TARGET:~/cat-map"
rsync -av --exclude='*.o' --exclude='cat-map' --exclude='.git' --exclude='projmap.cfg' \
    ~/cat-map/ "$TARGET":~/cat-map/

# 4) Kompimine
echo "→ Kompimine..."
ssh "$TARGET" 'cd ~/cat-map && make clean && make 2>&1 | tail -3'

# 5) SSH-võti polling-iks (peaarvutiga ühenduda)
echo "→ SSH-võti polling-iks..."
PUB=$(ssh "$TARGET" 'test -f ~/.ssh/cat_map_ed25519 || ssh-keygen -t ed25519 -N "" -f ~/.ssh/cat_map_ed25519 -C "cat-map@$(hostname)" >/dev/null; cat ~/.ssh/cat_map_ed25519.pub')
echo "  public key: $PUB"

# 6) Lisa peaarvuti (X395) authorized_keys-i
echo "→ Lisan X395 authorized_keys-i..."
if ! grep -qF "$PUB" ~/.ssh/authorized_keys 2>/dev/null; then
    echo "$PUB" >> ~/.ssh/authorized_keys
    echo "  ✓ lisatud"
else
    echo "  juba seal"
fi

# 7) Test SSH-poll
echo "→ Test SSH-poll $HOST_NIMI → x395..."
RESULT=$(ssh "$TARGET" 'ssh -i ~/.ssh/cat_map_ed25519 -o BatchMode=yes -o StrictHostKeyChecking=accept-new -o ConnectTimeout=5 kasutaja@100.64.90.40 "cat /var/www/html/show/show_config.json" | jq -j ".kontsept_aktiivne, \" \", .pr.\"'$PR'\".enabled, \" \", .pr.\"'$PR'\".start_offset_s"' 2>&1)
echo "  vastus: $RESULT"

# 8) Menüü-kirje
echo "→ Menüü-kirje..."
ssh "$TARGET" "mkdir -p ~/.local/share/applications && cat > ~/.local/share/applications/cat-map.desktop <<EOF
[Desktop Entry]
Version=1.0
Type=Application
Name=CAT-MAP
Comment=Projection mapping + Portiaz Show controller (PR$PR)
Exec=/home/$(ssh $TARGET whoami)/cat-map/cat-map
Path=/home/$(ssh $TARGET whoami)/cat-map
Icon=/home/$(ssh $TARGET whoami)/cat-map/projmap.svg
Terminal=true
Categories=AudioVideo;Graphics;
EOF
update-desktop-database ~/.local/share/applications/ 2>/dev/null"

echo
echo "✓ Paigaldus valmis: $HOST_NIMI = PR$PR"
echo "  Sihtmasinal käivita CAT-MAP, vajuta klahv 'A', vali peaarvuti = x395 (100.64.90.40)"
