/*
 * cattv.c — CAT-TV show-controller (puhas meedia, ILMA mappinguta)
 *
 * CAT-MAP õde: sama PUSH-disain + olekumasin, AGA loeb tv-alasid (mitte pr).
 * Igal TV-masinal: leiab oma TV-ala DÜNAAMILISELT — oma Tailscale IP → masina
 * nimi → tv-ala kus .masin == nimi. Nii on admini dropdown ainus tõe-allikas:
 * määrad TV1→x395, ja x395 CAT-TV mängib selle ala meediat. Ümbermäärmisel
 * piisab uuest push-ist, ei vaja reinstalli.
 *
 * Konf: ~/.config/cat-tv/peaarvuti.cfg (USER, TSIP — aktiveerimiseks + sildiks).
 * Loeb lokaalset /var/www/html/show/show_config.json (juhtkeskus rsync-ib kohale).
 *
 * Implementeerib catmap.h API → main.c / catmap_render.c / overlay töötavad muutmata.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
#include <stdbool.h>
#include "catmap.h"

#define KONF_DIR_REL  "/.config/cat-tv"
#define KONF_FAIL     "peaarvuti.cfg"
#define POLL_INTERVAL_US   1000000   /* 1 s — OOTAB_SIGNAALI ajal */
#define MANGIB_INTERVAL_US  400000   /* 0.4 s — MANGIB ajal (slot-täpsus) */
#define TEE_PIKKUS 320

/* Park: masina-nimi ↔ Tailscale IP (sama register kui admini MASINAD ja sünk). */
static const struct { const char *nimi; const char *ip; } PARK[] = {
    {"della","100.88.143.78"}, {"dellb","100.74.207.51"},
    {"t420","100.67.36.111"},  {"x395","100.64.90.40"},
    {"m7","100.86.222.1"},     {"dellv","100.74.185.19"},
    {"sonic","100.103.0.51"},  {"m5","100.103.33.3"},
    {"msi","100.66.154.114"},
    {"surf","100.111.178.105"},
};
#define PARK_N (int)(sizeof(PARK)/sizeof(PARK[0]))

static pthread_mutex_t g_lk = PTHREAD_MUTEX_INITIALIZER;
static pthread_t       g_thread;
static volatile bool   g_run = false;

static catmap_state_t g_state = CM_OOTAB_PEAARVUTIT;
static char  g_user[64]    = "";
static char  g_tsip[48]    = "";
static char  g_label[128]  = "";
static char  g_oma_tsip[48]= "";
static char  g_oma_nimi[32]= "";          /* lahendatud PARK-tabelist oma IP järgi */
static bool  g_lokaalne_mode = false;

static bool  g_esimene_signaal_tuli = false;

/* Diagnostika (overlay) */
static int   g_pollitud_kontsept = 0;
static int   g_pollitud_enabled  = 0;
static time_t g_pollitud_aeg     = 0;
static int   g_polling_ok        = 0;
static int   g_polling_katseid   = 0;

/* Aktiivne TV-meedia (üks fullscreen video). */
static char  g_tv_media[TEE_PIKKUS] = "";
static int   g_media_versioon = 0;        /* iga muutus +1 (main.c võrdleb) */

/* ─────────────── konfi I/O ─────────────── */

static void konf_path(char *out, size_t out_sz) {
    const char *home = getenv("HOME"); if (!home) home = "/tmp";
    snprintf(out, out_sz, "%s%s/%s", home, KONF_DIR_REL, KONF_FAIL);
}

static int konf_loe(void) {
    char path[512]; konf_path(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[256], u[64]="", ip[48]="";
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        char *eq = strchr(line, '='); if (!eq) continue;
        *eq = 0; char *k = line, *v = eq + 1;
        char *nl = strchr(v, '\n'); if (nl) *nl = 0;
        while (*v == ' ' || *v == '"') v++;
        size_t vl = strlen(v); while (vl && (v[vl-1]==' '||v[vl-1]=='"')) v[--vl] = 0;
        if (strcmp(k, "USER") == 0) strncpy(u, v, sizeof(u)-1);
        else if (strcmp(k, "TSIP") == 0) strncpy(ip, v, sizeof(ip)-1);
        /* PR= ignoreeritakse — CAT-TV leiab ala nime järgi */
    }
    fclose(f);
    if (!u[0] || !ip[0]) return -2;
    pthread_mutex_lock(&g_lk);
    strncpy(g_user, u, sizeof(g_user)-1);
    strncpy(g_tsip, ip, sizeof(g_tsip)-1);
    g_lokaalne_mode = (g_oma_tsip[0] && strcmp(ip, g_oma_tsip) == 0);
    snprintf(g_label, sizeof(g_label), "TV[%s] ← %s%s",
             g_oma_nimi[0] ? g_oma_nimi : "?",
             g_lokaalne_mode ? "LOKAALNE" : ip,
             g_lokaalne_mode ? "" : "");
    if (g_state == CM_OOTAB_PEAARVUTIT) g_state = CM_OOTAB_SIGNAALI;
    pthread_mutex_unlock(&g_lk);
    return 0;
}

/* ─────────────── lokaalse show_config.json lugemine ─────────────── */

/* Küsib oma TV-ala seisu. Tagastab 0 = OK. Täidab g_tv_media (aktiivne slot @ T). */
static int kysi_pea_seis(int *enabled_out, int *kontsept_out)
{
    if (!g_oma_nimi[0]) return -9;   /* ei tea kes ma olen → ei saa ala leida */

    /* jq: leia tv-ala kus .masin == minu nimi, arvuta T peaarvuti-loogikaga,
       vali aktiivne slot, väljasta meediafail. % → %% (printf). */
    const char *jq_mall =
        ".kontsept_aktiivne as $k "
        "| ([ (.tv // {}), (.pc // {}) | to_entries[] | select(.value.masin == \"%s\") ][0].value) as $a "
        "| (($a.enabled) // false) as $e "
        "| (.alusta_ts // null) as $al "
        "| (.kestus_s // 1) as $kes "
        "| ((.ooteaeg_s // 0)) as $oot "
        "| ((.loop // true)) as $loop "
        "| (now*1000) as $p "
        "| ((if $al==null then ($p/1000)%%$kes "
            "elif $p < ($al+$oot*1000) then -1 "
            "else (($p-$al-$oot*1000)/1000) end) "
            "| (if $loop and .>=0 then .%%$kes else . end)) as $T "
        "| (($a.slots // []) | map(select((.tuup//\"video\")!=\"span\" "
            "and $T>=.algus_s and $T<.lopp_s)) | .[0]) as $s "
        "| ($s.fail // \"\") as $media "
        "| \"\\($k) \\($e) \\($media)\"";
    char jq_buf[1200];
    snprintf(jq_buf, sizeof(jq_buf), jq_mall, g_oma_nimi);

    char cmd[1600];
    snprintf(cmd, sizeof(cmd),
        "cat /var/www/html/show/show_config.json 2>/dev/null | jq -j '%s'", jq_buf);

    FILE *p = popen(cmd, "r");
    if (!p) return -1;
    char buf[400] = "";
    if (!fgets(buf, sizeof(buf), p)) { pclose(p); return -2; }
    pclose(p);

    char kontsept[16]="", enab[16]="", media[300]="";
    int n = sscanf(buf, "%15s %15s %299s", kontsept, enab, media);
    if (n < 2) return -3;

    /* meedia-tee lahendus. Slot.fail võib olla:
         "catmap_media/WEBM/x.webm"  → sünkitud teek ~/Videod/CATMAP/WEBM/
         "uploads/<hash>.webm"       → veebi staging /var/www/html/show/uploads/
       Eelista sünkitud teeki (portaabel kogu pargile), siis veebi-teed
       (juhtkeskuse-lokaalne). Kumb tegelikult olemas (access). */
    char uus_media[TEE_PIKKUS] = "";
    if (media[0] && strcmp(media, "null") != 0) {
        const char *home = getenv("HOME"); if (!home) home = "/tmp";
        const char *nimi = strrchr(media, '/'); nimi = nimi ? nimi + 1 : media;
        char c_lib[TEE_PIKKUS], c_web[TEE_PIKKUS];
        snprintf(c_lib, sizeof(c_lib), "%s/Videod/CATMAP/WEBM/%s", home, nimi);
        snprintf(c_web, sizeof(c_web), "/var/www/html/show/%s", media);
        if (access(c_lib, R_OK) == 0)      strncpy(uus_media, c_lib, sizeof(uus_media)-1);
        else if (access(c_web, R_OK) == 0) strncpy(uus_media, c_web, sizeof(uus_media)-1);
        else                               strncpy(uus_media, c_lib, sizeof(uus_media)-1);
        uus_media[sizeof(uus_media)-1] = 0;
    }
    pthread_mutex_lock(&g_lk);
    if (strcmp(g_tv_media, uus_media) != 0) {
        strncpy(g_tv_media, uus_media, sizeof(g_tv_media)-1);
        g_tv_media[sizeof(g_tv_media)-1] = 0;
        g_media_versioon++;
        fprintf(stderr, "[cattv] meedia muutus v=%d: '%s'\n", g_media_versioon, g_tv_media);
    }
    pthread_mutex_unlock(&g_lk);

    *kontsept_out = (strcmp(kontsept, "true") == 0) ? 1 : 0;
    *enabled_out  = (strcmp(enab, "true") == 0) ? 1 : 0;
    return 0;
}

/* ─────────────── olekumasin ─────────────── */

static void seis_uuendus(int enabled, int kontsept) {
    pthread_mutex_lock(&g_lk);
    catmap_state_t old = g_state;
    int active = (kontsept && enabled);
    g_pollitud_kontsept = kontsept;
    g_pollitud_enabled  = enabled;
    g_pollitud_aeg      = time(NULL);
    g_polling_ok        = 1;

    if (g_state == CM_OOTAB_PEAARVUTIT) { /* pole konfi */ }
    else if (active) {
        g_state = CM_MANGIB;
        g_esimene_signaal_tuli = true;
    } else {
        g_state = CM_OOTAB_SIGNAALI;
    }
    if (old != g_state)
        fprintf(stderr, "[cattv] olek: %d → %d (enabled=%d, kontsept=%d)\n",
                old, g_state, enabled, kontsept);
    pthread_mutex_unlock(&g_lk);
}

static void *polling_loop(void *arg) {
    (void)arg;
    while (g_run) {
        pthread_mutex_lock(&g_lk);
        bool valmis = (g_state != CM_OOTAB_PEAARVUTIT);
        pthread_mutex_unlock(&g_lk);
        if (!valmis) { konf_loe(); sleep(1); continue; }

        int enabled = 0, kontsept = 0;
        g_polling_katseid++;
        if (kysi_pea_seis(&enabled, &kontsept) == 0) {
            seis_uuendus(enabled, kontsept);
        } else {
            pthread_mutex_lock(&g_lk);
            g_polling_ok = 0; g_pollitud_aeg = time(NULL);
            pthread_mutex_unlock(&g_lk);
        }
        catmap_state_t st = catmap_state();
        usleep(st == CM_MANGIB ? MANGIB_INTERVAL_US : POLL_INTERVAL_US);
    }
    return NULL;
}

/* ─────────────── avalik API (catmap.h) ─────────────── */

int catmap_init(void) {
    char dir[512];
    snprintf(dir, sizeof(dir), "%s%s", getenv("HOME") ?: "/tmp", KONF_DIR_REL);
    mkdir(dir, 0700);

    FILE *f = popen("tailscale ip -4 2>/dev/null | head -1", "r");
    if (f) {
        if (fgets(g_oma_tsip, sizeof(g_oma_tsip), f))
            g_oma_tsip[strcspn(g_oma_tsip, "\n")] = 0;
        pclose(f);
    }
    /* lahenda oma nimi PARK-tabelist */
    for (int i = 0; i < PARK_N; i++)
        if (strcmp(PARK[i].ip, g_oma_tsip) == 0) {
            strncpy(g_oma_nimi, PARK[i].nimi, sizeof(g_oma_nimi)-1);
            break;
        }
    /* teine instants ("cat-tv 2"): ala-vaste on "<nimi>:2" (v3_vanaks kirjutab nii,
       kui sama masin on kahel TV/PC-rajal). Ekraani valib main.c TV2_OUT järgi. */
    const char *inst = getenv("CATTV_INST");
    if (g_oma_nimi[0] && inst && strcmp(inst, "2") == 0) {
        size_t l = strlen(g_oma_nimi);
        snprintf(g_oma_nimi + l, sizeof(g_oma_nimi) - l, ":2");
    }
    fprintf(stderr, "[cattv] oma IP=%s nimi=%s\n", g_oma_tsip, g_oma_nimi[0]?g_oma_nimi:"(tundmatu)");

    konf_loe();
    g_run = true;
    if (pthread_create(&g_thread, NULL, polling_loop, NULL) != 0) { g_run = false; return -1; }
    return 0;
}

void catmap_reload_peaarvuti(void) { konf_loe(); }

catmap_state_t catmap_state(void) {
    pthread_mutex_lock(&g_lk); catmap_state_t s = g_state; pthread_mutex_unlock(&g_lk); return s;
}
int catmap_countdown_remaining(void) { return 0; }   /* TV ei tee countdown'i */
const char *catmap_peaarvuti_label(void) { return g_label[0] ? g_label : NULL; }

int catmap_diag_kontsept(void)   { return g_pollitud_kontsept; }
int catmap_diag_enabled(void)    { return g_pollitud_enabled; }
int catmap_diag_polling_ok(void) { return g_polling_ok; }
int catmap_diag_katseid(void)    { return g_polling_katseid; }
int catmap_diag_span(void)       { return 1; }        /* TV: pole span-loogikat */
int catmap_diag_pr_nr(void)      { return 0; }        /* TV: ei kasuta PR-numbrit */
int catmap_diag_lokaalne(void)   { return g_lokaalne_mode ? 1 : 0; }
int catmap_diag_polling_aeg_s(void) {
    if (g_pollitud_aeg == 0) return -1;
    return (int)(time(NULL) - g_pollitud_aeg);
}

bool catmap_should_play(void) {
    catmap_state_t s = catmap_state();
    if (s == CM_OOTAB_PEAARVUTIT) return false;   /* TV idle (must) kuni aktiveeritud */
    pthread_mutex_lock(&g_lk);
    bool play = (s == CM_MANGIB) && g_pollitud_kontsept && g_pollitud_enabled && g_tv_media[0];
    pthread_mutex_unlock(&g_lk);
    return play;
}

bool catmap_show_waiting_overlay(void) {
    catmap_state_t s = catmap_state();
    return (s == CM_OOTAB_SIGNAALI) && !g_esimene_signaal_tuli;
}

/* main.c kasutab üht zone-i (0) → tagastab aktiivse TV-meedia kui mängib. */
const char *catmap_zone_url(int zone_id) {
    if (zone_id != 0) return NULL;
    pthread_mutex_lock(&g_lk);
    catmap_state_t s = g_state;
    int aktiivne = (s == CM_MANGIB) && g_pollitud_kontsept && g_pollitud_enabled;
    const char *r = (aktiivne && g_tv_media[0]) ? g_tv_media : NULL;
    pthread_mutex_unlock(&g_lk);
    return r;
}

int catmap_mapping_versioon(void) {
    pthread_mutex_lock(&g_lk); int v = g_media_versioon; pthread_mutex_unlock(&g_lk); return v;
}

void catmap_shutdown(void) {
    g_run = false;
    pthread_join(g_thread, NULL);
}

void catmap_deaktiveeri(void) {
    pthread_mutex_lock(&g_lk);
    g_state = CM_OOTAB_PEAARVUTIT;
    g_esimene_signaal_tuli = false;
    g_user[0] = g_tsip[0] = g_label[0] = 0;
    g_lokaalne_mode = false;
    g_pollitud_kontsept = g_pollitud_enabled = 0;
    g_pollitud_aeg = 0; g_polling_ok = 0; g_polling_katseid = 0;
    g_tv_media[0] = 0; g_media_versioon++;
    pthread_mutex_unlock(&g_lk);
    fprintf(stderr, "[cattv] DEAKTIVEERITUD\n");
}
