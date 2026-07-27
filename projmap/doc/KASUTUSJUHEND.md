# Projmap — projection mapping tööriist

Multi-zone projection mapping tööriist lavakujunduseks. Iga tsoon on iseseisev
nelinurk oma meediaga (video, pilt). Tsoonide nurki saab hiirega lohistada,
et projitseeritud pilt seinale/pinnale täpselt joondada.

## Käivitamine

Menüüst: **Rakendused > Heli ja video > Projmap**

Terminalist:
```
cd ~/projmap

# Test pattern, 1 tsoon
./projmap

# Videofailidega (iga fail = eraldi tsoon)
./projmap video1.mp4 video2.mp4 video3.mp4
```

## Ekraaniseadistus

Projektor peab olema ühendatud (HDMI/VGA/DVI). Programm tuvastab teise
ekraani automaatselt ja avab fullscreen akna projektorile.

Projektorit saab seadistada ka käsitsi:
```
xrandr --output HDMI-A-0 --mode 1024x768 --right-of eDP
```

## Klahvikombinatsioonid

| Klahv         | Tegevus                                        |
|---------------|------------------------------------------------|
| N             | Lisa uus tsoon (test pattern)                  |
| Tab           | Vaheta aktiivne tsoon (järgmine)               |
| 1-9           | Vali tsoon numbri järgi                        |
| M             | Vali meediafail aktiivsele tsoonile (dialoog)  |
| X / Delete    | Kustuta aktiivne tsoon                         |
| Hiir lohista  | Lohista lähimat nurka (valib tsooni automaatselt) |
| S             | Salvesta kõik tsoonid (nurgad + meedia)        |
| L             | Laadi salvestatud seadistus                    |
| C             | Peida/näita piirjooned ja nurgapunktid         |
| Space         | Paus/play aktiivse tsooni video                |
| R             | Lähtesta aktiivse tsooni nurgad (täisekraan)   |
| F             | Fullscreen / aknarežiim                        |
| Q / Escape    | Välju                                          |

## Töövoog lavakujunduse seadistamiseks

1. Käivita projmap
2. Vajuta **N** uue tsooni lisamiseks
3. Lohista nurgad hiirega seinale/pinnale sobivaks
4. Vajuta **M** ja vali video mis selles tsoonis mängib
5. Korda punkte 2-4 iga pinna/ala jaoks
6. Vajuta **S** seadistuse salvestamiseks
7. Vajuta **C** piirjoonte peitmiseks (ettekande režiim)

Järgmisel käivitamisel laadib programm salvestatud seadistuse automaatselt.

## Visuaalne tagasiside

- **Roheline piirjoon** — aktiivne tsoon (selle nurki saab lohistada)
- **Hall piirjoon** — mitteaktiivsed tsoonid
- **Valged ruudud** — aktiivse tsooni nurgapunktid (lohistatavad)
- **Punane ruut** — hetkel lohistatav nurgapunkt

## Automaatne salvestamine

Projmap salvestab seansi automaatselt iga 3 sekundi järel kausta:
```
~/Dokumendid/portiaz_projektsioonid/
```
Failinimeks on käivitamise kellaaeg, nt `2026-02-25_19-01-39.cfg`.

Lisaks salvestatakse alati ka töökonfig `~/projmap/projmap.cfg`, mis
laetakse järgmisel käivitamisel automaatselt.

Käsitsi laadimine (L klahv) ei kirjuta laetud faili üle — automaatne
salvestamine jätkub seansi faili. Ainult S klahv salvestab koheselt.

## Konfiguratsioonifaili formaat

```
zone
-0.900000 0.900000 -0.300000 0.900000 -0.300000 0.000000 -0.900000 0.000000
/home/kasutaja/Videod/ambient.mp4
zone
0.100000 0.900000 0.950000 0.900000 0.950000 -0.900000 0.100000 -0.900000

```

Iga tsoon: `zone` märksõna, nurgakoordinaadid (8 numbrit), meedia tee
(tühi rida = test pattern).

## Toetatud meediaformaadid

**Video:** MP4, MKV, AVI, WebM, MOV, GIF — kõik mida ffmpeg toetab.
**Pildid:** JPG, PNG, BMP, WebP, TIFF — ffmpeg dekodeerib pildid ühe frame'ina, kuvatakse staatiliselt.

## Nõuded

- SDL2, OpenGL 3.3, ffmpeg teegid (libavformat, libavcodec, libswscale)
- Kaks ekraani (laptop + projektor) soovitatav
- Kompileerimine: `cd ~/projmap && make`
