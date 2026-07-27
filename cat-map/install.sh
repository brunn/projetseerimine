#!/bin/bash
#
# Projmap installer — Ubuntu 22.04 / 24.04
#
set -e

RED='\033[0;31m'
GREEN='\033[0;32m'
CYAN='\033[0;36m'
BOLD='\033[1m'
NC='\033[0m'

info()  { echo -e "${CYAN}▸${NC} $1"; }
ok()    { echo -e "${GREEN}✓${NC} $1"; }
fail()  { echo -e "${RED}✗${NC} $1"; exit 1; }

echo -e "${BOLD}"
echo "  ╔═══════════════════════════════════════╗"
echo "  ║   Projmap — Projection Mapping        ║"
echo "  ║   Installer Ubuntu jaoks              ║"
echo "  ╚═══════════════════════════════════════╝"
echo -e "${NC}"

# --- root check ---
if [ "$EUID" -eq 0 ]; then
    fail "Ära käivita root'ina. Installer küsib sudo parooli ise."
fi

INSTALL_DIR="/opt/projmap"
BIN_LINK="/usr/local/bin/projmap"
DESKTOP_FILE="$HOME/.local/share/applications/projmap.desktop"
ICON_DIR="$HOME/.local/share/icons/hicolor/scalable/apps"
SESSION_DIR="$HOME/Dokumendid/portiaz_projektsioonid"
SRC_DIR="$(cd "$(dirname "$0")" && pwd)"

# --- dependencies ---
info "Kontrollin sõltuvusi..."

DEPS="build-essential libsdl2-dev libgl-dev libavformat-dev libavcodec-dev libswscale-dev libavutil-dev"
MISSING=""
for pkg in $DEPS; do
    if ! dpkg -s "$pkg" >/dev/null 2>&1; then
        MISSING="$MISSING $pkg"
    fi
done

if [ -n "$MISSING" ]; then
    info "Paigaldan puuduvad paketid:${BOLD}$MISSING${NC}"
    sudo apt-get update -qq
    sudo apt-get install -y $MISSING
    ok "Sõltuvused paigaldatud"
else
    ok "Kõik sõltuvused olemas"
fi

# --- compile ---
info "Kompileerin..."
cd "$SRC_DIR"
make clean >/dev/null 2>&1 || true
make
ok "Kompileerimine õnnestus"

# --- install binary ---
info "Paigaldan programmi..."
sudo mkdir -p "$INSTALL_DIR"
sudo cp projmap "$INSTALL_DIR/"
sudo chmod 755 "$INSTALL_DIR/projmap"
sudo ln -sf "$INSTALL_DIR/projmap" "$BIN_LINK"
ok "Binary paigaldatud: $BIN_LINK"

# --- working directory ---
sudo mkdir -p "$INSTALL_DIR/config"
sudo chmod 777 "$INSTALL_DIR/config"

# --- icon ---
info "Paigaldan ikooni..."
mkdir -p "$ICON_DIR"
cp "$SRC_DIR/projmap.svg" "$ICON_DIR/projmap.svg"
ok "Ikoon paigaldatud"

# --- desktop entry ---
info "Loon menüükirje..."
mkdir -p "$(dirname "$DESKTOP_FILE")"
cat > "$DESKTOP_FILE" << DESKTOP
[Desktop Entry]
Type=Application
Name=Projmap
GenericName=Projection Mapping
Comment=Multi-zone projection mapping lavakujunduseks
Exec=$INSTALL_DIR/projmap
Path=$INSTALL_DIR/config
Icon=projmap
Terminal=false
Categories=AudioVideo;Video;
StartupNotify=false
Keywords=projector;mapping;video;projection;
DESKTOP
update-desktop-database "$HOME/.local/share/applications/" 2>/dev/null || true
ok "Menüükirje loodud (Heli ja video)"

# --- session directory ---
mkdir -p "$SESSION_DIR"
ok "Seansikaust loodud: $SESSION_DIR"

# --- done ---
echo ""
echo -e "${GREEN}${BOLD}  Paigaldamine õnnestus!${NC}"
echo ""
echo "  Käivitamine:"
echo "    • Menüüst: Rakendused → Heli ja video → Projmap"
echo "    • Terminalist: projmap"
echo "    • Videoga:  projmap video1.mp4 video2.mp4"
echo ""
echo "  Desinstallimine:"
echo "    sudo rm -rf $INSTALL_DIR $BIN_LINK"
echo "    rm -f $DESKTOP_FILE"
echo ""
