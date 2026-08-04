/*
 * catmap_export.c — vt catmap_export.h.
 */
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBIW_ASSERT(x)   /* no asserts */
#include "stb_image_write.h"

#define GL_GLEXT_PROTOTYPES
#include <SDL2/SDL.h>
#include <SDL2/SDL_opengl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>
#include <time.h>
#include "catmap_export.h"

#define CATMAP_DIR_REL "/Videod/CATMAP"

static int catalog_loo(const char *tee) {
    /* mkdir -p */
    if (mkdir(tee, 0775) == 0 || errno == EEXIST) return 0;
    return -1;
}

static int salvesta_png(const char *tee, int w, int h) {
    /* glReadPixels (front-buffer'ist — kutsuti pärast SwapWindow) */
    int stride = w * 3;
    /* OpenGL pixel store alignment */
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    unsigned char *buf = (unsigned char*)malloc((size_t)stride * h);
    if (!buf) return -1;
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, buf);
    /* PIDA TÄHELE: OpenGL koordinaatsüsteem alt-üles. PNG vajab top-down. */
    /* Pööra read ümber. */
    unsigned char *rida = (unsigned char*)malloc(stride);
    if (rida) {
        for (int y = 0; y < h / 2; y++) {
            unsigned char *ylev = buf + (size_t)y * stride;
            unsigned char *alat = buf + (size_t)(h - 1 - y) * stride;
            memcpy(rida, ylev, stride);
            memcpy(ylev, alat, stride);
            memcpy(alat, rida, stride);
        }
        free(rida);
    }
    /* PNG kvaliteet: stb default = 5. Vähendame mahtu 3-ga (kiirem, suurem fail aga me ei muretse). */
    stbi_write_png_compression_level = 3;
    int ok = stbi_write_png(tee, w, h, 3, buf, stride);
    free(buf);
    return ok ? 0 : -2;
}

static int salvesta_json(const char *tee, int pr_nr, int w, int h,
                          const TsoonInfo *tsoonid, int n) {
    FILE *f = fopen(tee, "w");
    if (!f) return -1;
    fprintf(f, "{\n");
    fprintf(f, "  \"pr_nr\": %d,\n", pr_nr);
    fprintf(f, "  \"ekraan_w\": %d,\n", w);
    fprintf(f, "  \"ekraan_h\": %d,\n", h);
    fprintf(f, "  \"aeg\": %ld,\n", (long)time(NULL));
    fprintf(f, "  \"tsoonid\": [\n");
    for (int i = 0; i < n; i++) {
        const TsoonInfo *t = &tsoonid[i];
        fprintf(f, "    {\n");
        fprintf(f, "      \"id\": %d,\n", t->id);
        fprintf(f, "      \"tuup\": \"%s\",\n", t->type == 1 ? "circle" : "quad");
        fprintf(f, "      \"corners\": [\n");
        int corn_n = (t->type == 1) ? 2 : 4;  /* circle: center + raadius-punkt */
        for (int c = 0; c < corn_n; c++) {
            fprintf(f, "        {\"x\": %.4f, \"y\": %.4f}%s\n",
                    t->corners[c].x, t->corners[c].y,
                    c == corn_n - 1 ? "" : ",");
        }
        fprintf(f, "      ],\n");
        fprintf(f, "      \"media\": %s%s%s\n",
                (t->media && t->media[0]) ? "\"" : "",
                (t->media && t->media[0]) ? t->media : "null",
                (t->media && t->media[0]) ? "\"" : "");
        fprintf(f, "    }%s\n", i == n - 1 ? "" : ",");
    }
    fprintf(f, "  ]\n}\n");
    fclose(f);
    return 0;
}

/* Sihtmasinate Tailscale IP + Linux user (mesh-võtmega cat_map_ed25519).
   Kasutaja-pool: ~/.ssh/cat_map_ed25519. Sihtmasinad: kõik teised PARK-ist. */
static const struct { const char *host; const char *ip; const char *user; } SIHTMASINAD[] = {
    {"x395",  "100.64.90.40",  "kasutaja"},
    {"m5",    "100.103.33.3",  "brunn"},
    {"m7",    "100.86.222.1",  "kasutaja"},
    {"t420",  "100.67.36.111", "brunn"},
    {"dellv", "100.74.185.19", "kasutaja"},
    {"sonic", "100.103.0.51",  "user"},
    {"della", "100.88.143.78", "kasutaja"},
    {"dellb", "100.74.207.51", "kasutaja"},
    {"msi",   "100.66.154.114", "user"},
    {"surf",  "100.111.178.105", "brunn"},
    {NULL, NULL, NULL}
};

static void leia_oma_ip(char *out, size_t out_sz) {
    out[0] = 0;
    FILE *p = popen("tailscale ip -4 2>/dev/null | head -1", "r");
    if (!p) return;
    if (fgets(out, (int)out_sz, p)) {
        size_t n = strlen(out);
        while (n > 0 && (out[n-1] == '\n' || out[n-1] == ' ')) out[--n] = 0;
    }
    pclose(p);
}

/* Kas masin on show'sse sisse lülitatud? Loeb show_config.json enabled-lipu (jq).
   Skip AINULT kui eksplitsiitselt enabled==false. Viga/jq puudu → fail-open (push). */
static int on_keelatud_ip(const char *ip) {
    char cmd[640];
    snprintf(cmd, sizeof(cmd),
        "cat /var/www/html/show/show_config.json 2>/dev/null | "
        "jq -r --arg ip '%s' '.pr|to_entries[]|select(.value.ts_ip==$ip and .value.enabled==false)|\"X\"' "
        "2>/dev/null | head -1", ip);
    FILE *p = popen(cmd, "r");
    if (!p) return 0;
    char buf[16] = "";
    if (fgets(buf, sizeof(buf), p)) { /* loetud */ }
    pclose(p);
    return (buf[0] == 'X') ? 1 : 0;
}

static void push_taustal(const char *png_tee, const char *json_tee) {
    char oma_ip[48] = "";
    leia_oma_ip(oma_ip, sizeof(oma_ip));
    /* Käivita ühe shell-skripti taustal (& at end) — KÕIK sihtmasinad paralleelselt */
    char cmd[4096];
    int pos = snprintf(cmd, sizeof(cmd), "(");
    int n = 0;
    for (int i = 0; SIHTMASINAD[i].host; i++) {
        if (oma_ip[0] && strcmp(oma_ip, SIHTMASINAD[i].ip) == 0) continue;
        if (on_keelatud_ip(SIHTMASINAD[i].ip)) continue;   /* show'sse pole sisse lülitatud (enabled=false) */
        pos += snprintf(cmd + pos, sizeof(cmd) - pos,
            "rsync -a --no-perms --no-owner --no-group --omit-dir-times "
            "-e 'ssh -o BatchMode=yes -o StrictHostKeyChecking=accept-new -o ConnectTimeout=4 -i ~/.ssh/cat_map_ed25519' "
            "%s %s %s@%s:~/Videod/CATMAP/ 2>&1 &\n",
            png_tee, json_tee, SIHTMASINAD[i].user, SIHTMASINAD[i].ip);
        n++;
    }
    snprintf(cmd + pos, sizeof(cmd) - pos, "wait) > /tmp/catmap_push.log 2>&1 &");
    /* käivita ja unustam (taustal) */
    int rc = system(cmd);
    (void)rc;
    fprintf(stderr, "[catmap_export] push käivitati %d masinasse (taustal)\n", n);
}

int catmap_export_projmap(int pr_nr, int w, int h,
                          const TsoonInfo *tsoonid, int n) {
    const char *home = getenv("HOME");
    if (!home) home = "/tmp";

    char catalog[512], png_tee[512], json_tee[512];
    snprintf(catalog, sizeof(catalog), "%s%s", home, CATMAP_DIR_REL);
    catalog_loo(catalog);
    snprintf(png_tee,  sizeof(png_tee),  "%s/projmap-PR%d.png",  catalog, pr_nr);
    snprintf(json_tee, sizeof(json_tee), "%s/projmap-PR%d.json", catalog, pr_nr);

    int r_png = salvesta_png(png_tee, w, h);
    int r_json = salvesta_json(json_tee, pr_nr, w, h, tsoonid, n);

    if (r_png == 0 && r_json == 0) {
        fprintf(stderr, "[catmap_export] PR%d projmap salvestatud: %s + %s\n",
                pr_nr, png_tee, json_tee);
        /* PUSH KÕIKIDELE teistele masinatele taustal (admin paneelid leiavad selle) */
        push_taustal(png_tee, json_tee);
        return 0;
    }
    fprintf(stderr, "[catmap_export] viga: png=%d json=%d\n", r_png, r_json);
    return -1;
}
