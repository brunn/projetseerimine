#!/bin/bash
# CAT-MAP + show/ paigaldus Sonic-le (Eimari läpakas, PR4).
# Käivita kui sonic on Tailscale-võrgus üleval:  bash ~/cat-map/install-sonic.sh
#
# Sonic eripära: kasutaja `user`, sudo parool `12345` (NB! erinev memorys salvestatud)

set -e
TARGET=sonic

echo "→ 1/8 Kontrollin Sonic-ühendust"
if ! timeout 5 ssh "$TARGET" 'echo ok' 2>/dev/null | grep -q ok; then
    echo "VIGA: Sonic ei vasta. Käivita see ja proovi uuesti."
    exit 1
fi

echo "→ 2/8 Paigalda sõltuvused"
ssh "$TARGET" 'echo "12345" | sudo -S apt-get install -y \
    libsdl2-dev libsdl2-ttf-dev \
    libavformat-dev libavcodec-dev libswscale-dev libavutil-dev \
    apache2 php php-cli libapache2-mod-php \
    jq zenity 2>&1 | tail -3'

echo "→ 3/8 rsync ~/cat-map → sonic:~/cat-map"
rsync -a --exclude='*.o' --exclude='cat-map' --exclude='.git' \
    --exclude='projmap.cfg' \
    ~/cat-map/ "$TARGET":~/cat-map/

echo "→ 4/8 Kompimine"
ssh "$TARGET" 'cd ~/cat-map && make 2>&1 | tail -3'

echo "→ 5/8 Show/ kataloog"
scp /tmp/show-kood.tar.gz "$TARGET":/tmp/
ssh "$TARGET" 'echo "12345" | sudo -S bash -c "
    cd /var/www/html
    rm -rf show
    tar -xzf /tmp/show-kood.tar.gz
    mkdir -p show/uploads/.converting show/uploads/.thumbs show/show_config_history
    chown -R www-data:www-data show
    PHP_INI=\$(ls /etc/php/*/apache2/conf.d/ -d 2>/dev/null | head -1)
    cat > \$PHP_INI/99-show-upload.ini <<EOF
upload_max_filesize = 16G
post_max_size = 16G
memory_limit = 512M
max_execution_time = 3600
EOF
    systemctl restart apache2
    echo OK
"'

echo "→ 6/8 SSH-võti polling-iks"
PUB=$(ssh "$TARGET" 'test -f ~/.ssh/cat_map_ed25519 || ssh-keygen -t ed25519 -N "" -f ~/.ssh/cat_map_ed25519 -C "cat-map@sonic" >/dev/null 2>&1; cat ~/.ssh/cat_map_ed25519.pub')
echo "  $PUB"

echo "→ 7/8 Lisan X395 authorized_keys-i"
if ! grep -qF "$PUB" ~/.ssh/authorized_keys 2>/dev/null; then
    echo "$PUB" >> ~/.ssh/authorized_keys
fi

echo "→ 8/8 Test SSH polling sonic → X395"
ssh "$TARGET" 'ssh -i ~/.ssh/cat_map_ed25519 -o BatchMode=yes -o StrictHostKeyChecking=accept-new -o ConnectTimeout=5 kasutaja@100.64.90.40 "cat /var/www/html/show/show_config.json" | jq -j ".kontsept_aktiivne, \" \", .pr.\"4\".enabled, \" \", .pr.\"4\".start_offset_s"'

# Menüü-kirjed
ssh "$TARGET" 'USER_HOME=$HOME
    mkdir -p ~/.local/share/applications
    cat > ~/.local/share/applications/cat-map.desktop <<EOF
[Desktop Entry]
Version=1.0
Type=Application
Name=CAT-MAP
Comment=Projection mapping + Portiaz Show controller (PR4)
Exec=$USER_HOME/cat-map/cat-map
Path=$USER_HOME/cat-map
Icon=$USER_HOME/cat-map/projmap.svg
Terminal=true
Categories=AudioVideo;Graphics;
EOF
    cat > ~/.local/share/applications/cat-map-man.desktop <<EOF
[Desktop Entry]
Version=1.0
Type=Application
Name=CAT-MAP-MAN
Comment=CAT-MAP kasutusjuhend
Exec=xdg-open $USER_HOME/cat-map/MANUAL.md
Path=$USER_HOME/cat-map
Icon=text-x-markdown
Terminal=false
Categories=AudioVideo;Documentation;
EOF
    update-desktop-database ~/.local/share/applications/ 2>/dev/null'

echo
echo "✓ Sonic (PR4) paigaldus VALMIS"
echo "  Show admin: http://100.103.0.51/show/show_admin.html"
echo "  CAT-MAP käivita: ~/cat-map/cat-map → klahv A → vali peaarvuti"
