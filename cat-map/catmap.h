/*
 * catmap.h — CAT-MAP show-controller (POC etapp 2a)
 *
 * Olekumasin + SSH polling peaarvuti show_config.json-ile.
 * Konf: ~/.config/cat-map/peaarvuti.cfg
 *   USER=kasutaja
 *   TSIP=100.64.90.40
 *   PR=1
 *
 * Olekud:
 *   OOTAB_PEAARVUTIT    — konfi pole, „vajuta A" overlay
 *   OOTAB_SIGNAALI      — polling käib, projmap mute (videod pausis)
 *   COUNTDOWN           — start_offset_s mahalugemine (Faas 2b)
 *   MANGIB              — projmap normaalne (videod play)
 *
 * Vt: https://viki.portiaze.eu/viki/index.php/CAT-MAP_arhitektuur
 */
#ifndef CATMAP_H
#define CATMAP_H

#include <stdbool.h>

typedef enum {
    CM_OOTAB_PEAARVUTIT = 0,
    CM_OOTAB_SIGNAALI,
    CM_COUNTDOWN,
    CM_MANGIB
} catmap_state_t;

/* Käivita polling-thread + lae konfi. Tagastab 0 kui OK. */
int  catmap_init(void);

/* Käsitsi seada peaarvuti (klahv 'A' shell-skripti tagasivastu). */
void catmap_reload_peaarvuti(void);

/* Praegune olek (atomic loe, GUI thread-st). */
catmap_state_t catmap_state(void);

/* Praegune T-i mahalugemise sekundid (kui CM_COUNTDOWN, muidu 0). */
int  catmap_countdown_remaining(void);

/* Praegune peaarvuti silt UI kuvariks (NULL kui pole). */
const char *catmap_peaarvuti_label(void);

/* Diagnostika — viimased pollitud väärtused (catmap_render.c kasutab overlay-l). */
int catmap_diag_kontsept(void);
int catmap_diag_enabled(void);
int catmap_diag_polling_ok(void);
int catmap_diag_katseid(void);
int catmap_diag_span(void);
int catmap_diag_pr_nr(void);
int catmap_diag_lokaalne(void);
int catmap_diag_polling_aeg_s(void);

/* Lipp: kas videod tohivad praegu mängida.
   - CM_OOTAB_PEAARVUTIT → true (CAT-MAP pole aktiveeritud, tavapärane projmap)
   - CM_OOTAB_SIGNAALI / CM_COUNTDOWN → false (videod pausis)
   - CM_MANGIB → true */
bool catmap_should_play(void);

/* Lipp: kas kuvada „Signaali ootel...!" overlay.
   true ainult CM_OOTAB_SIGNAALI ajal ENNE esimest signaali. Pärast esimest
   MANGIB-olekut overlay enam ei kuvata (STOP-järgne ootus on vaikne). */
bool catmap_show_waiting_overlay(void);

/* Lõpeta polling-thread, kustuta konfi-fail (algusest taaskäivitusel). */
void catmap_shutdown(void);

/* Deaktiveeri sünk: state → CM_OOTAB_PEAARVUTIT, tava-projmap renderdab uuesti.
   Kutsub catmap_overlay.c kui kasutaja vajutab klahvi D. */
void catmap_deaktiveeri(void);

/* slot.mapping API — kasutab main.c, et vahetada zone-i video runtime-il.
   catmap_zone_url(z): tagastab WEBM-fail-i täis-tee kui:
       - state == CM_MANGIB
       - span_aktiivne == true
       - enabled == true
       - slot.mapping[z] olemas
   Muidu tagastab NULL → main.c kasutab tava-projmap.cfg media-d.
   catmap_mapping_versioon(): iga muudatus = +1. main.c kontrollib polleri-vajadust. */
const char *catmap_zone_url(int zone_id);
int  catmap_mapping_versioon(void);

/* SDL_ttf + GL text overlay (eraldi fail catmap_render.c). */
int  catmap_render_init(void);
void catmap_render_overlay(int win_w, int win_h);
void catmap_render_shutdown(void);

/* SDL peer-overlay (catmap_overlay.c) — klahv 'A' kutsub.
   Tagastab 1 kui valik tehtud, 0 kui tühistati. */
struct SDL_Window;
int  catmap_overlay_show(struct SDL_Window *win);

/* SDL-sisene manuaali overlay (catmap_manual.c) — lipuga toggle.
   Klahv H toggle, nooled kerivad, render main-loopis. */
void catmap_manual_toggle(void);
int  catmap_manual_naha(void);
void catmap_manual_keri(int delta);
void catmap_manual_render(struct SDL_Window *win);

/* Ekraan-valija (catmap_screen.c) — klahv 'E', lipuga toggle.
   Käivitamisel `catmap_screen_init_aknale(win)` paigaldab akna konfi järgi. */
int  catmap_screen_init_aknale(struct SDL_Window *win);
int  catmap_screen_loe_aktiivne(void);
void catmap_screen_toggle(void);
int  catmap_screen_naha(void);
void catmap_screen_keri(int delta);
void catmap_screen_toggle_tyyp(void);
int  catmap_screen_aktiveeri(struct SDL_Window *win);
void catmap_screen_render(struct SDL_Window *win);

#endif
