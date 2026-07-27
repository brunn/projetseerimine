/*
 * catmap_export.h — projmap-i kanvasi snap (PNG) + tsoonide JSON-eksport.
 *
 * Eesmärk: admin paneeli mapping-modal saab näha ette PR-arvuti tegelikku
 * projektsioon-paigutust (raamid + tsoonide kontuurid + praegune kuvar).
 *
 * Failid salvestatakse:
 *   ~/Videod/CATMAP/projmap-PR<N>.png   — kanvasi snap glReadPixels-iga
 *   ~/Videod/CATMAP/projmap-PR<N>.json  — tsoonide andmed (corners, type, media)
 *
 * Sünk-mehhanism (Apache catmap_media.php?action=synk_pargile) viib failid
 * peaarvutile koos WEBM/-iga.
 *
 * Käivitatakse:
 *   - Algkäivituse järel (catmap_init), kui projmap.cfg on laetud
 *   - `S` klahvi vajutamisel (kasutaja salvestab projmap)
 */
#ifndef CATMAP_EXPORT_H
#define CATMAP_EXPORT_H

#include "mesh.h"

/* Tsooni avalik kirjeldus eksport-funktsiooni jaoks (lihtne, ei sõltu main.c-i Zone-st). */
typedef struct {
    int     id;            /* index 0..N-1 */
    int     type;          /* 0=quad, 1=circle */
    Vec2    corners[4];    /* nelinurga puhul 4 corners; ringi puhul corners[0]=center, corners[1]=raadius-punkt */
    const char *media;     /* projmap.cfg-st määratud video/pildi tee (võib olla NULL) */
} TsoonInfo;

/*
 * Salvestab projmap-PR<N>.png + .json.
 * pr_nr: 1..5 (catmap.h: catmap_diag_pr_nr())
 * win_w/win_h: praegune SDL-akna mõõdusel pikslites
 * tsoonid/n: tsoonide loend
 *
 * Tagastab 0 = OK, -1 = ebaõnnestus.
 *
 * PNG: glReadPixels(0,0,win_w,win_h, GL_RGB) → kanvasi praegune sisu.
 *      MITTE kutsuda RENDER-tsükli sees; ainult pärast SDL_GL_SwapWindow.
 */
int catmap_export_projmap(int pr_nr, int win_w, int win_h,
                          const TsoonInfo *tsoonid, int n);

#endif
