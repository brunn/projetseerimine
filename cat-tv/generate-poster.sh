#!/bin/bash
#
# Portiaz HCTN 21-22-03 poster generator
# Kasutab Leonardo.ai API-d
#
set -e

CYAN='\033[0;36m'
GREEN='\033[0;32m'
BOLD='\033[1m'
NC='\033[0m'

API_KEY="${LEONARDO_API_KEY:-}"
OUTPUT_DIR="$HOME/Dokumendid/portiaz_projektsioonid/posterid"
API_URL="https://cloud.leonardo.ai/api/rest/v1/generations"

if [ -z "$API_KEY" ]; then
    echo -e "${CYAN}Leonardo.ai API võti puudub.${NC}"
    echo ""
    echo "  1. Ava https://leonardo.ai → API Access → Create New Key"
    echo "  2. Käivita:"
    echo "     LEONARDO_API_KEY=sinu-voti ./generate-poster.sh"
    echo ""
    echo "  Või salvesta võti:"
    echo "     echo 'export LEONARDO_API_KEY=sinu-voti' >> ~/.bashrc"
    exit 1
fi

mkdir -p "$OUTPUT_DIR"

generate() {
    local name="$1"
    local prompt="$2"
    local width="${3:-1024}"
    local height="${4:-768}"

    echo -e "${CYAN}▸${NC} Genereerin: ${BOLD}$name${NC}"

    # Start generation
    local resp
    resp=$(curl -s --request POST \
        --url "$API_URL" \
        --header "accept: application/json" \
        --header "authorization: Bearer $API_KEY" \
        --header "content-type: application/json" \
        --data "{
            \"height\": $height,
            \"width\": $width,
            \"num_images\": 1,
            \"prompt\": \"$prompt\",
            \"alchemy\": true,
            \"ultra\": false
        }")

    local gen_id
    gen_id=$(echo "$resp" | python3 -c "import sys,json; print(json.load(sys.stdin)['sdGenerationJob']['generationId'])" 2>/dev/null)

    if [ -z "$gen_id" ]; then
        echo "  Viga: $resp"
        return 1
    fi

    echo "  Generation ID: $gen_id"
    echo "  Ootan tulemust..."

    # Poll for result
    for i in $(seq 1 60); do
        sleep 5
        local result
        result=$(curl -s \
            --url "https://cloud.leonardo.ai/api/rest/v1/generations/$gen_id" \
            --header "accept: application/json" \
            --header "authorization: Bearer $API_KEY")

        local status
        status=$(echo "$result" | python3 -c "import sys,json; print(json.load(sys.stdin)['generations_by_pk']['status'])" 2>/dev/null)

        if [ "$status" = "COMPLETE" ]; then
            local url
            url=$(echo "$result" | python3 -c "import sys,json; imgs=json.load(sys.stdin)['generations_by_pk']['generated_images']; print(imgs[0]['url'])" 2>/dev/null)

            if [ -n "$url" ]; then
                local outfile="$OUTPUT_DIR/${name}.jpg"
                curl -sL "$url" -o "$outfile"
                echo -e "  ${GREEN}✓${NC} Salvestatud: $outfile"
                return 0
            fi
        elif [ "$status" = "FAILED" ]; then
            echo "  Genereerimine ebaõnnestus"
            return 1
        fi
        printf "  [%d/60] Olek: %s\r" "$i" "$status"
    done
    echo "  Timeout"
    return 1
}

echo -e "${BOLD}"
echo "  ╔═══════════════════════════════════════════╗"
echo "  ║  Portiaz HCTN 21-22-03 Poster Generator  ║"
echo "  ╚═══════════════════════════════════════════╝"
echo -e "${NC}"

# --- Main poster ---
generate "hctn-main" \
    "Dark dramatic hackathon event poster, deep blue and cyan color palette with electric purple accents, futuristic tech aesthetic. Large bold text PORTIAZ centered top, below it HCTN in glowing neon letters, date 21-22 MARCH 2026 at bottom. Abstract circuit board patterns and flowing data streams in background, particle effects, dark moody atmosphere perfect for wall projection. Minimalist design, no people, no faces. 4K quality, sharp typography." \
    1024 768

# --- Ambient background 1 ---
generate "hctn-ambient1" \
    "Abstract dark tech background for projection mapping, deep ocean blue and electric cyan flowing energy streams, digital particle waves, subtle grid patterns dissolving into darkness. No text, no people. Moody atmospheric, perfect for large wall projection in dark room. 4K cinematic quality." \
    1024 768

# --- Ambient background 2 ---
generate "hctn-ambient2" \
    "Dark futuristic abstract background, purple and blue nebula-like digital clouds with geometric wireframe structures floating, glowing nodes connected by thin light lines forming a network. No text, no people. Deep space feeling, suitable for wall projection. Cinematic 4K quality." \
    1024 768

# --- Code aesthetic ---
generate "hctn-code" \
    "Dark background with faintly glowing lines of C source code cascading diagonally, syntax highlighted in cyan and green on deep navy. Overlaid with subtle holographic grid. The code gradually dissolves into particles at the edges. No faces, abstract tech art for projection. Cinematic atmospheric." \
    1024 768

echo ""
echo -e "${GREEN}${BOLD}Valmis!${NC} Posterid kaustas: $OUTPUT_DIR"
echo ""
echo "Projektorile kuvamiseks:"
echo "  cd ~/projmap"
echo "  ./projmap $OUTPUT_DIR/hctn-main.jpg $OUTPUT_DIR/hctn-ambient1.jpg $OUTPUT_DIR/hctn-ambient2.jpg $OUTPUT_DIR/hctn-code.jpg"
