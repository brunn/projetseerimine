#!/bin/bash
# CAT-MAP klahv 'A' shell-skript: Tailscale peer-i valimine zenity-iga.
# Salvestab valiku ~/.config/cat-map/peaarvuti.cfg.
set -euo pipefail

KONF_DIR="$HOME/.config/cat-map"
KONF="$KONF_DIR/peaarvuti.cfg"
mkdir -p "$KONF_DIR"

# Oma Tailscale IP → tuvasta PR<N>
MY_TSIP=$(tailscale ip -4 2>/dev/null | head -1)
case "$MY_TSIP" in
    100.64.90.40)   PR=1 ;;  # x395
    100.74.185.19)  PR=2 ;;  # dellv
    100.67.36.111)  PR=3 ;;  # t420
    100.103.0.51)   PR=4 ;;  # sonic
    100.86.222.1)   PR=5 ;;  # m7
    100.88.143.78)  PR=6 ;;  # della
    100.74.207.51)  PR=7 ;;  # dellb
    *)              PR=1 ;;  # vaikim. — kasutaja saab muuta
esac

# Tailscale peers, online
PEERS=$(tailscale status --json 2>/dev/null | jq -r '
    .Peer | to_entries[] |
    select(.value.Online == true) |
    "\(.value.HostName)|\(.value.TailscaleIPs[0])|\(.value.User)"
' 2>/dev/null) || true

if [[ -z "$PEERS" ]]; then
    zenity --error --text="Tailscale peers ei vasta. Kontrolli kas tailscale jookseb." 2>/dev/null || \
        echo "ERR: Tailscale peers list tühi" >&2
    exit 1
fi

# Zenity list — vali peaarvuti
# Veerud: host, tsip, kasutaja (info)
SEL=$(echo "$PEERS" | awk -F'|' 'BEGIN{print "Host\tTailscale IP\tKasutaja"} {print $1"\t"$2"\t"$3}' | \
    zenity --list --title="CAT-MAP — vali show-peaarvuti" \
           --text="PR$PR ($MY_TSIP) ühenduvalt — kuhu show admin paneb käivituvad signaalid?" \
           --column="Host" --column="Tailscale IP" --column="Kasutaja" \
           --width=600 --height=400 \
           --print-column=2 2>/dev/null) || true

if [[ -z "$SEL" ]]; then
    # Tühistus = "tühista võrgu show"
    if [[ -f "$KONF" ]]; then
        # küsi kinnitust enne kustutamist
        if zenity --question --text="Tühistada praegune seos $(grep ^TSIP $KONF | cut -d= -f2)?" 2>/dev/null; then
            rm -f "$KONF"
            echo "OK kustutatud"
        fi
    fi
    exit 0
fi

# leidme valitud peeri kasutaja-nime
ROW=$(echo "$PEERS" | grep -E "\|${SEL}\|" || true)
if [[ -z "$ROW" ]]; then
    echo "ERR: valitud rida ei leidu" >&2
    exit 1
fi
HOST=$(echo "$ROW" | cut -d'|' -f1)
USER_NAME=$(echo "$ROW" | cut -d'|' -f3 | cut -d'@' -f1)

# küsi kasutaja-nime kinnitust (kuna Tailscale user pole alati Linuxi user)
USER_OVERRIDE=$(zenity --entry --title="SSH kasutaja-nimi" \
    --text="SSH kasutaja $HOST ($SEL) jaoks (vaikim: $USER_NAME):" \
    --entry-text="$USER_NAME" 2>/dev/null) || USER_OVERRIDE="$USER_NAME"

cat > "$KONF" <<EOF
# CAT-MAP show-peaarvuti
# Loodud: $(date -Iseconds)
USER=$USER_OVERRIDE
TSIP=$SEL
PR=$PR
EOF

zenity --info --text="Salvestatud:\n  Peaarvuti: $HOST ($SEL)\n  SSH kasutaja: $USER_OVERRIDE\n  See arvuti: PR$PR\n\nCAT-MAP hakkab pollima iga 3s." 2>/dev/null || \
    cat "$KONF"
