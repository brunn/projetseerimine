# Projmap — Multi-zone Projection Mapping

<p align="center">
  <img src="projmap.svg" width="180" alt="Projmap icon"/>
</p>

**Projmap** on minimalistlik projection mapping tööriist lavakujunduseks.
C + SDL2 + OpenGL + ffmpeg — null väliseid raamistikke, ~500 rida koodi.

Iga tsoon on iseseisev nelinurk oma videoga. Nurgad lohistatavad, automaatne salvestamine,
kuni 16 samaaegset tsooni.

---

## Omadused

- **Multi-zone** — kuni 16 iseseisvat projitseerimisala
- **Iga tsoon oma meediaga** — video (MP4, MKV, AVI, WebM, MOV, GIF) + pildid (JPG, PNG, BMP, WebP, TIFF)
- **Reaalajas kalibratsioon** — lohista nurki hiirega, pilt kohandub koheselt
- **Automaatne salvestamine** — seanss salvestatakse iga 3 sekundi järel
- **Fullscreen** — käivitub otse projektoril, tuvastab teise ekraani automaatselt
- **Bilineaarne warping** — 32×32 subdivided mesh tagab sujuva pildi ka kõveratel pindadel
- **Null sõltuvust** — ainult SDL2, OpenGL 3.3, ffmpeg

## Riistvara

Testitud: **Sanyo PLC-XU305A** (1024×768 XGA, 3LCD) + **ThinkPad X395** (AMD Vega, Ubuntu 24.04)

Töötab iga projektoriga mis ühendub HDMI, VGA või DVI kaudu — projektor on lihtsalt teine monitor.

---

## Paigaldamine

### Ubuntu 22.04 / 24.04

```bash
git clone git@github.com:brunn/projetseerimine.git
cd projetseerimine
./install.sh
```

Installer:
1. Paigaldab kõik vajalikud paketid (`libsdl2-dev`, `libgl-dev`, ffmpeg teegid)
2. Kompileerib lähtekoodi
3. Paigaldab binary (`/usr/local/bin/projmap`)
4. Loob menüükirje (**Heli ja video → Projmap**)
5. Seadistab ikooni ja seansikaustad

### Käsitsi

```bash
sudo apt install build-essential libsdl2-dev libgl-dev \
    libavformat-dev libavcodec-dev libswscale-dev libavutil-dev
make
./projmap
```

---

## Kasutamine

### Käivitamine

```bash
# Test pattern (kalibreerimiseks)
projmap

# Videofailidega (iga fail = eraldi tsoon)
projmap video1.mp4 video2.mp4 video3.mp4
```

### Töövoog

<p align="center">
  <img src="doc/ui-toovoog.svg" width="700" alt="Töövoog"/>
</p>

1. **N** — lisa uus tsoon
2. **Lohista** nurki hiirega paika
3. **M** — vali video sellele tsoonile
4. **S** — salvesta (või lase automaatsel salvestamisel teha)
5. **C** — peida piirjooned → showtime!

### Kalibratsioon

<p align="center">
  <img src="doc/ui-kalibratsioon.svg" width="700" alt="Kalibratsioon"/>
</p>

- Roheline piirjoon = aktiivne tsoon
- Valged ruudud = lohistatavad nurgapunktid
- Punane ruut = hetkel lohistatav
- Kliki mis tahes nurka — valib lähima tsooni automaatselt

### Klahvid

<p align="center">
  <img src="doc/ui-klahvid.svg" width="600" alt="Klahvid"/>
</p>

| Klahv | Tegevus |
|-------|---------|
| `N` | Lisa uus tsoon |
| `Tab` / `1-9` | Vaheta aktiivne tsoon |
| `M` | Vali meediafail (dialoog) |
| `X` / `Del` | Kustuta tsoon |
| `S` | Salvesta kohe |
| `L` | Laadi konfig |
| `C` | Peida/näita piirjooned |
| `R` | Lähtesta nurgad |
| `Space` | Paus/play |
| `F` | Fullscreen toggle |
| `Q` / `Esc` | Välju |

---

## Automaatne salvestamine

Projmap loob iga käivitamisel uue seansifaili:

```
~/Dokumendid/portiaz_projektsioonid/2026-02-25_19-01-39.cfg
```

- Muudatused salvestatakse automaatselt iga 3 sekundi järel
- Väljumisel salvestatakse viimane olek
- Töökonfig (`projmap.cfg`) uuendatakse samuti — järgmisel käivitamisel laetakse automaatselt
- `L` klahv laadib eelmise seadistuse ilma ülekirjutamiseta

## Ekraaniseadistus

```bash
# Projektor paremal, natiivresolutsioonil
xrandr --output HDMI-A-0 --mode 1024x768 --right-of eDP
```

Projmap tuvastab teise ekraani automaatselt ja avab fullscreen akna projektorile.
Kui on ainult üks ekraan, avab akna sellel.

---

## Arhitektuur

```
main.c    — SDL2/OpenGL render loop, tsoonide haldus, auto-save
mesh.c    — 32×32 subdivided quad, bilineaarne interpolatsioon 4 nurgast
video.c   — ffmpeg decoder (libavformat/avcodec/swscale), frame→RGB→textuur
config.c  — multi-zone konfig save/load
```

Homograafia põhineb bilineaarsel interpolatsioonil — 4 nurka defineerivad quadrilateraali,
mesh subdivisiooni aste (32) tagab visuaalselt korrektse warping'u ka suurte
perspektiivimoonututuste korral.

Iga tsoon on iseseisev OpenGL VAO/VBO/EBO + textuur + VideoPlayer.
Kõik videod dekodeeritakse paralleelselt oma framereitiga.

## Litsents

MIT — vt [LICENSE](LICENSE)
