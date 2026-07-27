# ⛔ ARHIIV — need skriptid on KEELATUD

`cat-ekraan-vahi.sh` (v7) ja `cat-ekraan-vaht8.sh` (v8) on **maha võetud kogu pargist
2026-07-27**. Hoitakse ainult ajaloo ja diagnoosi pärast. **Ära taasta neid.**

## Miks maha

Björn: *"Normaalne on see, et käivitan ise masinates ja tean, et väljundid on olemas ja laivis."*

Watchdog surus xrandr layouti peale ja käivitas appid uuesti **enne kui väljund oli valmis**
(race). Tulemus: cat-tv/cat-map maandusid vale ekraani peale, ja kordus iga tsükkel —
kasutaja ei saanud oma seadistust paigale, sest skript kirjutas selle üle.

Muud tõestatud kahjud:

- **v7 role-blind:** käivitas ainult cat-map, ka TV-masinatel. Kahe välise ekraaniga
  masinatel (della/dellb) surus mõlemad samasse positsiooni → vilkumine + duplikaat-protsessid.
- **Peegeldus-režiimi sund:** watchdog forcis MODE=maping ka TV-masinatele → Mesa-segfault
  (Iris Xe) ja gnome-paneel pildi peal (Compiz).
- **v8 hotplug-loogika** oli lapitud (`ext_snapshot`), aga põhiprobleem — appide relaunch
  enne ekraani valmimist — jäi alles.

## Sundkäivituse 3 vektorit (kõik eemaldatud)

Kui sund kunagi tagasi tuleb, otsi neid kolme — ainult protsessi tapmisest EI piisa:

1. `~/.config/autostart/cat-vaht8.desktop` (ja vana `cat-ekraan-vahi.desktop`)
2. **cron iga minut:**
   `* * * * * pgrep -f "[c]at-ekraan-vaht8.sh" || setsid nohup bash $HOME/cat-ekraan-vaht8.sh …`
   — see relaunchis vahi ka pärast `pkill`-i
3. opt-in lipp `~/.config/cat-admin/show-on` (v8 nõudis seda)

Lisaks `~/.config/autostart/portiaz-projektor.desktop` — forcis login'il projektorile
`720x480`, mis on Mesa-krahhi resolutsioon. Samuti `.disabled`.

## Diagnoosi-lõksud

- `pkill -f cat-ekraan-vahi` **ei taba v8-t** (nimi "vaht8", mitte "vahi") ja vastupidi.
  Kasuta mustrit koos kaldkriipsuga: `pkill -9 -f "/cat-ekraan-vaht8.sh"`.
- `pgrep -f cat-ekraan-vahi` inline-ssh-käsus **matchib enda käsurida** → vale-positiivne.
  Kasuta `bash -s` heredoc'i või `pgrep -af` ja vaata cmdline'i.
- **ÄRA `rm` flock-faili** (`~/.cache/cat-vaht8.lock`) — kustutamine lubab mitut loopi
  (deleted inode). Protsessi tapmine vabastab lukustuse loomulikult.
