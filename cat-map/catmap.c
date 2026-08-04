/*
 * catmap.c — CAT-MAP show-controller (POC etapp 2a)
 * Vt: catmap.h
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <time.h>
#include <ctype.h>
#include <sys/stat.h>
#include <stdbool.h>
#include "catmap.h"

#define KONF_DIR_REL  "/.config/cat-map"
#define KONF_FAIL     "peaarvuti.cfg"
#define POLL_INTERVAL_US 1000000   /* 1 s (oli 3 s) — OOTAB_SIGNAALI ajal */
#define MANGIB_INTERVAL_US 400000  /* 0.4 s — MANGIB/COUNTDOWN ajal (span-täpsus) */

static pthread_mutex_t g_lk = PTHREAD_MUTEX_INITIALIZER;
static pthread_t       g_thread;
static volatile bool   g_run = false;

static catmap_state_t g_state = CM_OOTAB_PEAARVUTIT;
static char           g_user[64]   = "";
static char           g_tsip[48]   = "";
static int            g_pr_nr      = 0;
static char           g_label[128] = "";
static char           g_oma_tsip[48] = "";
static char           g_oma_nimi[32] = "";       /* mapping-ala leitakse host==nimi järgi */
static bool           g_lokaalne_mode = false;  /* peaarvuti = ise → otse fail, pole SSH */

/* Park: masina-nimi ↔ Tailscale IP (sama register kui admini MASINAD, cattv, sync.php).
   Mapping-ala valitakse DÜNAAMILISELT: oma IP → nimi → pr-ala kus .host==nimi.
   Admini dropdown = ainus tõe-allikas (mitte fikseeritud install-PR). */
static const struct { const char *nimi; const char *ip; } PARK[] = {
    {"della","100.88.143.78"}, {"dellb","100.74.207.51"},
    {"t420","100.67.36.111"},  {"x395","100.64.90.40"},
    {"m7","100.86.222.1"},     {"dellv","100.74.185.19"},
    {"sonic","100.103.0.51"},  {"m5","100.103.33.3"},
    {"msi","100.66.154.114"},
    {"surf","100.111.178.105"},
};
#define PARK_N (int)(sizeof(PARK)/sizeof(PARK[0]))

static int            g_countdown_aeg = 0;    /* sekundeid jäänud */
static time_t         g_countdown_alga = 0;   /* aeg millal CM_COUNTDOWN algas */
static int            g_start_offset_s = 0;   /* viimati loetud */
static bool           g_esimene_signaal_tuli = false;  /* pärast esimest MANGIB-i ei kuvame overlay-d */
static bool           g_span_aktiivne = true; /* kas current T on span sees? true kui pole span-e */

/* Viimased pollitud väärtused (overlay diagnostika kuvamiseks) */
static int            g_pollitud_kontsept = 0;
static int            g_pollitud_enabled  = 0;
static time_t         g_pollitud_aeg      = 0;   /* kui kaua tagasi polling tehti */
static int            g_polling_ok        = 0;   /* 1 = viimane polling OK, 0 = viga */
static int            g_polling_katseid   = 0;   /* kogu pollingu loendaja */

/* slot.mapping aktiivsest spani-st: tsoon_id (0..31) → WEBM full-path. */
#define CATMAP_MAX_TSOONE 32
#define CATMAP_TEE_PIKKUS 320
static char           g_mapping[CATMAP_MAX_TSOONE][CATMAP_TEE_PIKKUS] = {{0}};
static int            g_mapping_versioon = 0;   /* iga muudatus = +1 (main.c saab võrrelda) */

/* NTP eeldatud — arvutid kellad on sünk-itud, kasutame lihtsalt jq `now`.
   Sama mis veebi serverid: kohalik unix-aeg, alusta_ts on absoluutne moment. */

/* ─────────────── konfi I/O ─────────────── */

static void konf_path(char *out, size_t out_sz) {
    const char *home = getenv("HOME");
    if (!home) home = "/tmp";
    snprintf(out, out_sz, "%s%s/%s", home, KONF_DIR_REL, KONF_FAIL);
}

static int konf_loe(void) {
    char path[512]; konf_path(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[256];
    char u[64]="", ip[48]=""; int pr = 0;
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0; char *k = line, *v = eq + 1;
        char *nl = strchr(v, '\n'); if (nl) *nl = 0;
        while (*v == ' ' || *v == '"') v++;
        size_t vl = strlen(v); while (vl && (v[vl-1] == ' ' || v[vl-1] == '"')) v[--vl] = 0;
        if (strcmp(k, "USER") == 0) strncpy(u, v, sizeof(u)-1);
        else if (strcmp(k, "TSIP") == 0) strncpy(ip, v, sizeof(ip)-1);
        else if (strcmp(k, "PR") == 0) pr = atoi(v);
    }
    fclose(f);
    if (!u[0] || !ip[0]) return -2;   /* PR pole enam nõutud — ala leitakse host==nimi järgi */
    pthread_mutex_lock(&g_lk);
    strncpy(g_user, u, sizeof(g_user)-1);
    strncpy(g_tsip, ip, sizeof(g_tsip)-1);
    g_pr_nr = pr;   /* ainult diag/log; ala valik käib g_oma_nimi järgi */
    g_lokaalne_mode = (g_oma_tsip[0] && strcmp(ip, g_oma_tsip) == 0);
    snprintf(g_label, sizeof(g_label), "MAP[%s] ← %s",
             g_oma_nimi[0] ? g_oma_nimi : "?",
             g_lokaalne_mode ? "LOKAALNE" : ip);
    if (g_lokaalne_mode)
        fprintf(stderr, "[catmap] LOKAALNE mode — peaarvuti = ise, otse failist\n");
    if (g_state == CM_OOTAB_PEAARVUTIT) g_state = CM_OOTAB_SIGNAALI;
    pthread_mutex_unlock(&g_lk);
    return 0;
}

/* ─────────────── SSH polling — küsib show_config.json ─────────────── */

/* Tagastab praegune `pr.<N>` olek peaarvuti konfist.
   jq arvutab T peaarvuti kella järgi + kontrollib kas T on span sees.
   Tagasiühildus: kui PR-il pole span-slot-e, span_aktiivne = true (mapping mängib alati).
   Tagastab 0 = OK. */
static int kysi_pea_seis(int *enabled_out, int *start_offset_out, int *kontsept_out, int *span_aktiivne_out)
{
    char cmd[1280];
    /* PUSH-disain (2026-06-01): PR loeb ALATI lokaalset show_config.json-i.
       Peaarvuti admin paneel push-ib konfi muudatusi rsync-iga (sync.php?action=saada_pr).
       Pole enam SSH-pollingut. T arvutus = oma kell (NTP eeldatud).
       Mistahes-juhtmasinaga töötab — see kellelt push-iti, on aktuaalne. */
    /* Ala leitakse host==minu_nimi järgi (dünaamiline — admini dropdown autoriteetne).
       $prnr = ala-number (pr-rea võti) — eksport kasutab seda (mitte cfg PR=). */
    const char *jq_kood =
        ".kontsept_aktiivne as $k "
        "| ([ (.pr // {}) | to_entries[] | select(.value.host == \"%s\") ][0]) as $ae "
        "| ($ae.value) as $a "
        "| (($ae.key) // \"0\") as $prnr "
        "| (($a.enabled) // false) as $e "
        "| (($a.start_offset_s) // 0) as $so "
        "| (.alusta_ts // null) as $alusta "
        "| .kestus_s as $kes "
        "| ((.ooteaeg_s // 0)) as $oot "
        "| ((.loop // true)) as $loop "
        "| (now * 1000) as $praegu_ms "
        "| ((if $alusta == null then ($praegu_ms / 1000) %% $kes "
            "elif $praegu_ms < ($alusta + $oot * 1000) then -1 "
            "else (($praegu_ms - $alusta - $oot * 1000) / 1000) end) "
            "| (if $loop and . >= 0 then . %% $kes else . end)) as $T "
        "| (($a.slots // []) | length) as $n "
        "| ((if $n == 0 then null "
            "else (($a.slots) | map(select(.tuup == \"span\" and $T >= .algus_s and $T < .lopp_s)) | .[0]?) "
            "end)) as $aspan "
        "| ($aspan != null) as $span "
        "| (($aspan.mapping // {}) | to_entries | map(\"\\(.key)=\\(.value)\") | join(\"|\")) as $mapstr "
        "| \"\\($k) \\($e) \\($so) \\($span) \\($prnr)\\n\\($mapstr)\"";
    char jq_buf[1280];
    snprintf(jq_buf, sizeof(jq_buf), jq_kood, g_oma_nimi);

    snprintf(cmd, sizeof(cmd),
        "cat /var/www/html/show/show_config.json 2>/dev/null | jq -j '%s'",
        jq_buf);

    FILE *p = popen(cmd, "r");
    if (!p) return -1;
    char buf[256] = "";
    char mapbuf[2048] = "";
    if (!fgets(buf, sizeof(buf), p)) { pclose(p); return -2; }
    /* teine rida = mapping "tsoon_id=URL|tsoon_id=URL|..." (võib olla tühi) */
    if (!fgets(mapbuf, sizeof(mapbuf), p)) mapbuf[0] = 0;
    pclose(p);

    /* Parsime mapping-rida ja täidame g_mapping */
    char uus_mapping[CATMAP_MAX_TSOONE][CATMAP_TEE_PIKKUS];
    for (int i = 0; i < CATMAP_MAX_TSOONE; i++) uus_mapping[i][0] = 0;
    /* mapbuf formaat: "0=uploads/x.webm|1=uploads/y.webm" v "catmap_media/WEBM/x.webm" */
    char *m = mapbuf;
    while (*m && *m != '\n') {
        int zoneid = -1;
        char fail[256] = "";
        /* loe tsoon_id (täisarv) */
        char *eq = strchr(m, '=');
        if (!eq) break;
        *eq = 0; zoneid = atoi(m); *eq = '='; m = eq + 1;
        char *sep = strchr(m, '|');
        size_t len = sep ? (size_t)(sep - m) : strlen(m);
        if (len >= sizeof(fail)) len = sizeof(fail) - 1;
        memcpy(fail, m, len); fail[len] = 0;
        /* puhasta \n lõpust */
        while (len > 0 && (fail[len-1] == '\n' || fail[len-1] == '\r' || fail[len-1] == ' ')) fail[--len] = 0;
        if (zoneid >= 0 && zoneid < CATMAP_MAX_TSOONE && fail[0]) {
            /* Boss-i ütlus: kõik failid ON ~/Videod/CATMAP/WEBM/-st. Kui URL juba absoluutne v sisaldab "/", võtame nime. */
            const char *home = getenv("HOME"); if (!home) home = "/tmp";
            const char *nimi = strrchr(fail, '/');
            nimi = nimi ? nimi + 1 : fail;
            snprintf(uus_mapping[zoneid], CATMAP_TEE_PIKKUS,
                     "%s/Videod/CATMAP/WEBM/%s", home, nimi);
        }
        if (!sep) break;
        m = sep + 1;
    }
    /* võrdle vana vs uus → kui muutus, lisa versiooni */
    int muutus = 0;
    for (int i = 0; i < CATMAP_MAX_TSOONE; i++) {
        if (strcmp(g_mapping[i], uus_mapping[i]) != 0) { muutus = 1; break; }
    }
    if (muutus) {
        pthread_mutex_lock(&g_lk);
        for (int i = 0; i < CATMAP_MAX_TSOONE; i++)
            strncpy(g_mapping[i], uus_mapping[i], CATMAP_TEE_PIKKUS - 1);
        g_mapping_versioon++;
        pthread_mutex_unlock(&g_lk);
        fprintf(stderr, "[catmap] mapping muutus v=%d, näide tsoon0='%s'\n",
                g_mapping_versioon, g_mapping[0]);
    }

    char kontsept[16] = "", enab[16] = "", span[16] = ""; int so = 0, prnr = 0;
    if (sscanf(buf, "%15s %15s %d %15s %d", kontsept, enab, &so, span, &prnr) < 4) return -3;
    *kontsept_out      = (strcmp(kontsept, "true") == 0) ? 1 : 0;
    *enabled_out       = (strcmp(enab, "true") == 0) ? 1 : 0;
    *start_offset_out  = so;
    *span_aktiivne_out = (strcmp(span, "true") == 0) ? 1 : 0;
    /* g_pr_nr = DÜNAAMILINE ala-number (host-match) → eksport projmap-PR<N> õigesti.
       Kui muutub (admini ümbermäärmine), käivita uus eksport. */
    if (prnr >= 1 && prnr != g_pr_nr) {
        pthread_mutex_lock(&g_lk);
        g_pr_nr = prnr;
        pthread_mutex_unlock(&g_lk);
        fprintf(stderr, "[catmap] ala-number (dünaamiline) = pr%d\n", prnr);
    }
    return 0;
}

/* ─────────────── Olekumasina edasiminek ─────────────── */

static void seis_uuendus(int enabled, int kontsept, int start_offset_s, int span_aktiivne) {
    pthread_mutex_lock(&g_lk);
    catmap_state_t old = g_state;
    int active = (kontsept && enabled);
    g_span_aktiivne = span_aktiivne ? true : false;
    g_pollitud_kontsept = kontsept;
    g_pollitud_enabled  = enabled;
    g_pollitud_aeg      = time(NULL);
    g_polling_ok        = 1;

    if (g_state == CM_OOTAB_PEAARVUTIT) { /* pole konfi */ }
    else if (g_state == CM_OOTAB_SIGNAALI) {
        if (active) {
            /* alga countdown */
            g_state = CM_COUNTDOWN;
            g_countdown_alga = time(NULL);
            g_start_offset_s = start_offset_s > 0 ? start_offset_s : 0;
            g_countdown_aeg = g_start_offset_s;
        }
    } else if (g_state == CM_COUNTDOWN) {
        if (!active) {
            /* admin lülitas vahel välja — tagasi ootama */
            g_state = CM_OOTAB_SIGNAALI;
            g_countdown_aeg = 0;
        } else {
            time_t nyyd = time(NULL);
            int moodunud = (int)(nyyd - g_countdown_alga);
            g_countdown_aeg = g_start_offset_s - moodunud;
            if (g_countdown_aeg <= 0) {
                g_state = CM_MANGIB;
                g_countdown_aeg = 0;
                g_esimene_signaal_tuli = true;   /* overlay enam ei kuvata STOP-järgsel ootamisel */
            }
        }
    } else if (g_state == CM_MANGIB) {
        if (!active) {
            g_state = CM_OOTAB_SIGNAALI;
        }
    }
    if (old != g_state) {
        fprintf(stderr, "[catmap] olek: %d → %d (enabled=%d, kontsept=%d, offset=%ds)\n",
                old, g_state, enabled, kontsept, start_offset_s);
    }
    pthread_mutex_unlock(&g_lk);
}

/* ─────────────── Polling thread ─────────────── */

static void *polling_loop(void *arg) {
    (void)arg;
    while (g_run) {
        pthread_mutex_lock(&g_lk);
        bool valmis = (g_state != CM_OOTAB_PEAARVUTIT);
        pthread_mutex_unlock(&g_lk);

        if (!valmis) {
            /* proovi konfi kui kasutaja võis selle vahepeal kirjutada */
            konf_loe();
            sleep(1);
            continue;
        }

        int enabled = 0, kontsept = 0, offset = 0, span_aktiivne = 1;
        g_polling_katseid++;
        if (kysi_pea_seis(&enabled, &offset, &kontsept, &span_aktiivne) == 0) {
            seis_uuendus(enabled, kontsept, offset, span_aktiivne);
        } else {
            pthread_mutex_lock(&g_lk);
            g_polling_ok = 0;
            g_pollitud_aeg = time(NULL);
            pthread_mutex_unlock(&g_lk);
            fprintf(stderr, "[catmap] polling ebaõnnestus (katse %d)\n", g_polling_katseid);
        }
        /* MANGIB / span-aja täpsus — 0.4s pollimine (span-aknad ±0.4s).
           Muidu OOTAB_SIGNAALI ajal 1s (vähem koormust SSH-le). */
        catmap_state_t st = catmap_state();
        usleep((st == CM_COUNTDOWN || st == CM_MANGIB) ? MANGIB_INTERVAL_US : POLL_INTERVAL_US);
    }
    return NULL;
}

/* ─────────────── Avalik API ─────────────── */

int catmap_init(void) {
    /* loo .config kataloog kui pole */
    char dir[512];
    snprintf(dir, sizeof(dir), "%s%s", getenv("HOME") ?: "/tmp", KONF_DIR_REL);
    mkdir(dir, 0700);

    /* Loe oma Tailscale IP (lokaalse-režiimi tuvastus + nime lahendus) */
    FILE *f = popen("tailscale ip -4 2>/dev/null | head -1", "r");
    if (f) {
        if (fgets(g_oma_tsip, sizeof(g_oma_tsip), f)) {
            g_oma_tsip[strcspn(g_oma_tsip, "\n")] = 0;
        }
        pclose(f);
    }
    /* lahenda oma nimi PARK-tabelist (mapping-ala valik käib host==nimi järgi) */
    for (int i = 0; i < PARK_N; i++)
        if (strcmp(PARK[i].ip, g_oma_tsip) == 0) {
            strncpy(g_oma_nimi, PARK[i].nimi, sizeof(g_oma_nimi)-1);
            break;
        }
    fprintf(stderr, "[catmap] oma IP=%s nimi=%s\n", g_oma_tsip, g_oma_nimi[0]?g_oma_nimi:"(tundmatu)");

    konf_loe();   /* pole vea kui pole konfi — jää CM_OOTAB_PEAARVUTIT */

    g_run = true;
    if (pthread_create(&g_thread, NULL, polling_loop, NULL) != 0) {
        g_run = false;
        return -1;
    }
    return 0;
}

void catmap_reload_peaarvuti(void) { konf_loe(); }

catmap_state_t catmap_state(void) {
    pthread_mutex_lock(&g_lk);
    catmap_state_t s = g_state;
    pthread_mutex_unlock(&g_lk);
    return s;
}

int catmap_countdown_remaining(void) {
    pthread_mutex_lock(&g_lk);
    int r = g_countdown_aeg;
    pthread_mutex_unlock(&g_lk);
    return r;
}

const char *catmap_peaarvuti_label(void) {
    return g_label[0] ? g_label : NULL;
}

/* Diagnostika getterid overlay-le */
int catmap_diag_kontsept(void)   { return g_pollitud_kontsept; }
int catmap_diag_enabled(void)    { return g_pollitud_enabled; }
int catmap_diag_polling_ok(void) { return g_polling_ok; }
int catmap_diag_katseid(void)    { return g_polling_katseid; }
int catmap_diag_span(void)       { return g_span_aktiivne ? 1 : 0; }
int catmap_diag_pr_nr(void)      { return g_pr_nr; }
int catmap_diag_lokaalne(void)   { return g_lokaalne_mode ? 1 : 0; }
int catmap_diag_polling_aeg_s(void) {
    if (g_pollitud_aeg == 0) return -1;
    return (int)(time(NULL) - g_pollitud_aeg);
}

bool catmap_should_play(void) {
    catmap_state_t s = catmap_state();
    /* Tavapärane projmap mängib kui:
       - CAT-MAP pole aktiveeritud (CM_OOTAB_PEAARVUTIT), VÕI
       - PR.enabled=FALSE admin-paneelis (kontsept on, aga see PR ei osale show-s).
         Boss: linnuke väljas = ei sega tava-mapping-it.
       CM_MANGIB → ainult span-akna sees. */
    if (s == CM_OOTAB_PEAARVUTIT) return true;
    pthread_mutex_lock(&g_lk);
    int linnuke_off = g_pollitud_kontsept && !g_pollitud_enabled;
    bool sp = g_span_aktiivne;
    pthread_mutex_unlock(&g_lk);
    if (linnuke_off) return true;   /* tava-projmap, mitte must rüü */
    if (s == CM_MANGIB) return sp;
    return false;
}

bool catmap_show_waiting_overlay(void) {
    catmap_state_t s = catmap_state();
    /* Kui linnuke väljas (kontsept on aga see PR ei osale) → tava-projmap, mitte overlay */
    if (g_pollitud_kontsept && !g_pollitud_enabled) return false;
    return (s == CM_OOTAB_SIGNAALI) && !g_esimene_signaal_tuli;
}

void catmap_shutdown(void) {
    g_run = false;
    pthread_join(g_thread, NULL);
    /* Konfi-fail JÄÄB ALLES — taaskäivitus loeb selle automaatselt, polling
       algab kohe (sünkroon säilib läbi mapping-i maha/üles-tõmbamise).
       Deaktiveerimiseks vajuta klahv 'A' overlay-s 'D' (deaktiveeri). */
}

/* Deaktiveeri sünk-režiim: pane state tagasi CM_OOTAB_PEAARVUTIT-le, et
   tavapärane projmap-render läheks käima. Konfi-faili kustutamise teeb
   overlay (catmap_overlay.c). */
const char *catmap_zone_url(int zone_id) {
    if (zone_id < 0 || zone_id >= CATMAP_MAX_TSOONE) return NULL;
    /* Tava-projmap kui kontsept off, enabled off, span pole aktiivne, v state pole MANGIB */
    pthread_mutex_lock(&g_lk);
    catmap_state_t s = g_state;
    int aktiivne = (s == CM_MANGIB) && g_span_aktiivne &&
                   g_pollitud_kontsept && g_pollitud_enabled;
    const char *r = (aktiivne && g_mapping[zone_id][0]) ? g_mapping[zone_id] : NULL;
    pthread_mutex_unlock(&g_lk);
    return r;
}

int catmap_mapping_versioon(void) {
    pthread_mutex_lock(&g_lk);
    int v = g_mapping_versioon;
    pthread_mutex_unlock(&g_lk);
    return v;
}

void catmap_deaktiveeri(void) {
    pthread_mutex_lock(&g_lk);
    g_state = CM_OOTAB_PEAARVUTIT;
    g_span_aktiivne = true;
    g_esimene_signaal_tuli = false;
    g_user[0] = 0;
    g_tsip[0] = 0;
    g_label[0] = 0;
    g_pr_nr = 0;
    g_lokaalne_mode = false;
    g_pollitud_kontsept = 0;
    g_pollitud_enabled = 0;
    g_pollitud_aeg = 0;
    g_polling_ok = 0;
    g_polling_katseid = 0;
    pthread_mutex_unlock(&g_lk);
    fprintf(stderr, "[catmap] DEAKTIVEERITUD — tagasi CM_OOTAB_PEAARVUTIT-le\n");
}
