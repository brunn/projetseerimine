# CAT-MAP — kasutusjuhend

CAT-MAP on Projmap-i fork projektor-arvutitele, mis toetab Portiaz Show
juhtimist Tailscale-võrgu kaudu. Ühe arvuti võimsus = üks projektorit
mapingu jaoks + show-controller mis kuulab peaarvutilt signaali.

## Kus on mis

| Komponent | Asukoht |
|-----------|---------|
| Binary | `/home/<kasutaja>/cat-map/cat-map` |
| Lähtekood | `/home/<kasutaja>/cat-map/*.c, *.h` |
| Konfid | `/home/<kasutaja>/cat-map/projmap.cfg` (mesh) |
| Show-peaarvuti valik | `~/.config/cat-map/peaarvuti.cfg` (klahv 'A' loob) |
| SSH-võti polling-iks | `~/.ssh/cat_map_ed25519` |
| Logi | `stdout` (käivitusterminal) |
| Menüükirje | `~/.local/share/applications/cat-map.desktop` |

## Käivitus

Menüü → Audio & Video → **CAT-MAP**. Käivitub fullscreen v aknal (klahv F
vahetab). Esimesel käivitusel pole peaarvuti valitud — kuvar on **tavaline
Projmap** (mapingu töötlemine, mesh-konf), ei mõjuta show.

## Klahvid

### Projmap-i põhiklahvid

| Klahv | Tegevus |
|-------|---------|
| `Q` / `ESC` | Välju |
| `TAB` | Järgmine tsoon |
| `1`–`9` | Vali tsoon |
| `N` | Uus ristkülik-tsoon |
| `R` | Uus ring-tsoon |
| `M` | Meedia valija (zenity file picker) |
| `X` / `DEL` | Kustuta aktiivne tsoon |
| `S` | Salvesta konf |
| `L` | Laadi konf |
| `C` | Näita/peida käepidemed |
| `SPACE` | Pause/play aktiivne tsoon |
| `F` | Vaheta täisekraan ↔ aken |

### CAT-MAP show-controlleri klahvid

| Klahv | Tegevus |
|-------|---------|
| **`A`** | Ava Tailscale peer-overlay (vali show-peaarvuti) |
| `ESC` | Sulge overlay |
| `↑` `↓` | Vali peer overlay-s |
| `ENTER` | Aktiveeri valitud peer |

Klahv `A` uuesti vajutamine, kui peaarvuti on juba seotud, **tühistab seose**
(kustutab `~/.config/cat-map/peaarvuti.cfg`, läheb tagasi tavalisse projmap-
režiimi).

## Olekumasin

```
┌────────────────────────┐ klahv 'A' + valik   ┌──────────────────────┐
│ OOTAB_PEAARVUTIT       │ ─────────────────→ │ OOTAB_SIGNAALI        │
│ (tavaline projmap)     │                    │ "Signaali ootel...!"  │
└────────────────────────┘                    └──────────┬───────────┘
                                                          │ kontsept ON
                                                          │ + pr.<N>.enabled
                                                          ▼
              ┌──────────────────┐    T = 0   ┌────────────────────┐
              │ COUNTDOWN        │ ─────────→ │ MANGIB              │
              │ start_offset_s   │            │ (videod mängivad)  │
              │ kuvar number     │            └────────┬───────────┘
              └──────────────────┘                     │ kontsept OFF v
                       ▲                               │ pr.<N>.enabled=false
                       │                               ▼
                       │   tagasi signaal      ┌────────────────────┐
                       └────────────────────── │ STOP — vaikselt    │
                                               │ taustal (peale     │
                                               │ esimest signaali   │
                                               │ overlay ei kuvata) │
                                               └────────────────────┘
```

## Tailscale peer-overlay (klahv A)

Pärast `A` klahvi ilmub fullscreen overlay:

```
┌────────────────────────────────────────────────────────────┐
│                                                            │
│   ▲ PORTIAZ CAT-MAP — vali show-peaarvuti                  │
│                                                            │
│   Sinu masin: x395 (PR1, 100.64.90.40)                     │
│                                                            │
│     dellv         100.74.185.19    bjorn.kass@   [valitud] │
│   ► x395          100.64.90.40     bjorn.kass@             │
│     m5            100.103.33.3     bjorn.kass@             │
│     sonic         100.103.0.51     bjorn.kass@   [offline] │
│     viki          100.66.175.104   tagged-devices          │
│                                                            │
│   ↑↓ liigu      ENTER aktiveeri      ESC tühista            │
│                                                            │
└────────────────────────────────────────────────────────────┘
```

Pärast ENTER-i salvestatakse `~/.config/cat-map/peaarvuti.cfg`:

```ini
USER=kasutaja
TSIP=100.64.90.40
PR=1
```

`PR` arvutatakse oma Tailscale IP-st (PR1=x395, PR2=dellv, PR3=t420, PR4=sonic).

## Sünk-protokoll (mis tausta toimub)

Iga 3 sekundi jooksul polling-thread:

```bash
ssh -i ~/.ssh/cat_map_ed25519 USER@TSIP \
    "cat /var/www/html/show/show_config.json" | \
    jq -j ".kontsept_aktiivne, .pr.\"<N>\".enabled, .pr.\"<N>\".start_offset_s"
```

Vastus: `true false 5` → kontsept aktiivne, see PR pole sees, 5s countdown.

## Tõrkeotsing

### „Vajuta A et siduda show-ga" ei kao kuigi olen vajutanud
Konfi pole salvestunud. Kontrolli:
```bash
cat ~/.config/cat-map/peaarvuti.cfg
```
Kui puudub v vigane, vajuta `A` uuesti.

### Polling ei tööta (logi näitab „SSH polling ebaõnnestus")
SSH-võti pole peaarvuti `authorized_keys`-is. Lisa:
```bash
ssh-copy-id -i ~/.ssh/cat_map_ed25519.pub USER@TSIP
```
v käsitsi:
```bash
cat ~/.ssh/cat_map_ed25519.pub
# kopeeri rida peaarvuti ~/.ssh/authorized_keys-i
```

### Countdown näitab vale arvu
`start_offset_s` on lokaalse show admin paneelist:
```
http://<peaarvuti>/show/show_admin.html → PR<N> countdown input
```

### „Signaali ootel...!" jääb peale esimese MÄNGIB-olekut
See on **tahtlik** — pärast esimest signaali tagasi-pööramisel STOP-le
overlay-d enam ei kuvata (vaikne mode). Kogu CAT-MAP-i taaskäivitus
toob overlay tagasi.

### Mapping pause ei vasta show-kontseptile
Vali `cfg.kontsept_aktiivne = true` show admin paneelist + `pr.<N>.enabled
= true`. Polling reageerib 3s sees.

## Paigaldus uuele PR-arvutile

```bash
bash ~/cat-map/install-pr.sh <ssh_host>
# nt:  bash ~/cat-map/install-pr.sh dellv
```

Skript:
1. Tuvastab PR-numbri Tailscale IP-st
2. Paigaldab sõltuvused (`libsdl2-dev`, `libsdl2-ttf-dev`, `jq`, `zenity`)
3. rsync source + kompimine
4. Genereerib SSH-võtme
5. Paigaldab public key peaarvuti `authorized_keys`-i
6. Testib SSH-polling-ahelat
7. Loo menüü-kirje

## Süsteemiarhitektuur

Vt vikist põhjalik dokument:
**https://viki.portiaze.eu/viki/index.php/CAT-MAP_arhitektuur**

Ja Show v2 admin paneel:
**https://viki.portiaze.eu/viki/index.php/Portiaz_Show_arhitektuur**

## Litsents

Portiaz, sisemine tööriist. Lähtekood `~/cat-map/`.
