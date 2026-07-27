# Projetseerimine — Portiaz Show

Projection mapping ja TV-esitus Portiaz pargi masinatel. C + SDL2 + OpenGL + ffmpeg.
Autor: **Björn Kass**.

## Struktuur

| Kaust | Sisu |
|---|---|
| `projmap/` | Algne projmap (v3.3.1) — üksik mapping-editor. Ajalooline juur, oma [README](projmap/README.md). |
| `cat-map/` | CAT-MAP: projektori mapping-editor + show-olekumasin. |
| `cat-tv/` | CAT-TV: puhas TV-esitus (slotid, ilma mappinguta). |
| `cat-admin/` | Pargi haldus: `cat-admin` TUI, `cat-park-sync.sh` (source-sünk + build). |
| `konf/` | Masinate ekraani-rollid (`ekraanid.cfg`) + seisu-hetktõmmis. |

`cat-map` ja `cat-tv` jagavad faile (`catmap_render.c`, `catmap_screen.c`,
`catmap_overlay.c`, `catmap.h`) — need on praegu kummaski kaustas eraldi koopiana,
täpselt nagu masinatel.

## ⛔ Käivitus on käsitsi — sundkäivitust EI OLE

**Reegel (Björn, 2026-07-27):** *"Normaalne on see, et käivitan ise masinates ja tean,
et väljundid on olemas ja laivis."*

Show-appe käivitab **kasutaja ise**, õiges järjekorras: **kõigepealt CAT-MAP, siis CAT-TV**.

```sh
cd ~/cat-map && DISPLAY=:0 setsid nohup ./cat-map >/tmp/cat-map.log 2>&1 </dev/null &
cd ~/cat-tv  && DISPLAY=:0 setsid nohup ./cat-tv  >/tmp/cat-tv.log  2>&1 </dev/null &
```

Kontroll logist: `[ekraan] roll=tv|projektor → WxH+X+Y`.

**ÄRA ehita ega taasta watchdogi.** Miks — vt [`cat-admin/arhiiv-keelatud/HOIATUS.md`](cat-admin/arhiiv-keelatud/HOIATUS.md).

## Ekraani-rollid: EDID mm on tõe-allikas

`cat-tv` ja `cat-map` loevad `~/.config/cat-admin/ekraanid.cfg`. See on **autoriteetne** —
võidab sisemise resolutsiooni-heuristika. Vale cfg = app vales ekraanis, sõltumata res-idest.

Rolli määramiseks loe `xrandr | grep -w connected` **füüsilist mm-mõõtu**, mitte pordi nime:

- suur mm (nt `698mm x 392mm`) → **TV**
- `0mm x 0mm` (katki EDID) → **projektor**
- ~300mm × ~170mm → läpaka ekraan (`DESKTOP_OUT`)

```
DESKTOP_OUT=eDP-1
TV_OUT=DVI-I-1-1
PROJ_OUT=DVI-I-2-2
MODE=toolaud      # toolaud = laiendatud (NÕUTUD show'ks) | maping = peegeldus (kalibreerimiseks)
```

**MODE=maping (peegeldus) põhjustab krahhe:** Intel Iris Xe masinatel Mesa-segfault
(ravi: `LIBGL_ALWAYS_SOFTWARE=1`), Compiz-masinatel jääb gnome-paneel pildi peale.
Show ajal MODE=toolaud, ekraanid ei tohi kattuda.

## Pargi seis 2026-07-27

| Masin | DESKTOP | TV | PROJEKTOR | Märkus |
|---|---|---|---|---|
| della | eDP-1 | DVI-I-1-1 | DVI-I-2-2 | TV+MAP, dellb-identne |
| dellb | eDP-1 | DVI-I-1-1 | DVI-I-2-2 | TV+MAP, etalon |
| dellv | eDP-1 | — | HDMI-1 | ainult MAP (Iris Xe) |
| t420 | LVDS-1 | HDMI-1 | — | ainult TV, Compiz |
| m7 | HDMI-2 | HDMI-1 | — | JUHT + TV |
| msi | eDP-1 | HDMI-2 | — | ainult TV |
| sonic | eDP-1 | HDMI-1 | — | TV (väline hetkel lahti) |
| x395 | eDP | HDMI-A-0 | — | arendusmasin |

**della = dellb koopia, pordid EI ole vahetatud.** Vana märkus vastupidisest oli vale ja
saatis appid ristamisi (CAT-MAP telekasse, CAT-TV projektorile). Mõlemal Dell-il:
`DVI-I-1-1` (698mm) = TV, `DVI-I-2-2` (0mm, katki EDID) = projektor.

Töötav layout mõlemal:

```sh
xrandr --output eDP-1     --primary --mode 1920x1080 --pos 0x0 \
       --output DVI-I-1-1           --mode 1920x1080 --pos 1920x0 \
       --output DVI-I-2-2           --mode 1024x768  --pos 3840x0
```

## Ehitamine

```sh
cd cat-map && make      # → ./cat-map
cd cat-tv  && make      # → ./cat-tv
```

Sõltuvused: `libsdl2-dev libsdl2-ttf-dev libavformat-dev libavcodec-dev libswscale-dev
libavutil-dev libgl-dev`, tööriistad `xdotool wmctrl xrandr`.

## Märkused koodile

- `main.c` erineb `cat-tv` ja `cat-map` vahel (eri roll-vaikeväärtus ja eksport).
- `cat-map/main.c` selles repos on x395 versioon (2026-06-19 19:06) — sisaldab kahte
  parandust, mida pargi masinatel veel pole: klaviatuurifookuse haaramine (`wmctrl -i -a`,
  et `q`/`ESC` jõuaks aknani) ja auto-eksport ka tavarežiimis. Parki pole levitatud,
  sest praegune seis töötab.
- `projmap.cfg` (tsoonid, NDC 0–1) on **masina-spetsiifiline kalibratsioon** — gitignore'is.
  Projektori resolutsiooni muutmine muudab aspekti ja venitab mappingu → vajab
  rekalibreerimist.

## Litsents

MIT — vt [LICENSE](LICENSE)
