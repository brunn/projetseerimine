/*
 * catmap_overlay.c — Tailscale peer-valija SDL-overlay (asendab zenity).
 *
 * Klahv 'A' kutsub: catmap_overlay_show(window).
 * Funktsioon blokeerib kuni kasutaja vajutab ENTER (valib) v ESC (tühistab).
 * Loeb `tailscale status --json`, parsib online peeride listi, kuvab
 * nooleklahvidega valitava list-i. Pärast ENTER-i kirjutab `~/.config/cat-tv/peaarvuti.cfg`.
 */
#define GL_GLEXT_PROTOTYPES
#include <SDL2/SDL.h>
#include <SDL2/SDL_opengl.h>
#include <SDL2/SDL_ttf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "catmap.h"

#define FONT_PATH       "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
#define FONT_MONO_PATH  "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"
#define MAX_PEERS       32

typedef struct {
    char host[64];
    char tsip[48];
    char user[64];
    int  pr_nr;       /* 0 = pole PR, 1..5 = PR-arvuti */
    int  online;
} peer_t;

static peer_t g_peers[MAX_PEERS];
static int    g_npeers = 0;
static int    g_valitud = 0;

static TTF_Font *g_f_pealk = NULL;
static TTF_Font *g_f_rida  = NULL;
static TTF_Font *g_f_silt  = NULL;

/* GL state — sama mis catmap_render.c, eraldame oma */
static GLuint g_prog = 0;
static GLuint g_vao = 0, g_vbo = 0;
static GLint  g_u_tex = -1;

extern int catmap_render_init(void);   /* forward — ühildub mu render-moduliga */

/* ─────────────── tuvasta PR-number Tailscale IP-st ─────────────── */
static int pr_ip_st(const char *ip) {
    if (!strcmp(ip, "100.64.90.40"))   return 1;   /* x395 */
    if (!strcmp(ip, "100.74.185.19"))  return 2;   /* dellv */
    if (!strcmp(ip, "100.67.36.111"))  return 3;   /* t420 */
    if (!strcmp(ip, "100.103.0.51"))   return 4;   /* sonic */
    if (!strcmp(ip, "100.86.222.1"))   return 5;   /* m7 */
    if (!strcmp(ip, "100.88.143.78"))  return 6;   /* della */
    if (!strcmp(ip, "100.74.207.51"))  return 7;   /* dellb */
    return 0;
}

/* ─────────────── Lae peers tailscale CLI-st ─────────────── */
/* Whitelist masinaid mille meil vaja on, järjekorras (kasutaja eelistus 2026-05-30): */
static const char *VALGE_NIMEKIRI[] = { "sonic", "dellv", "t420", "x395", "m5", "m7", "msi", NULL };

static int lae_peers(char *mu_ip, size_t mu_ip_sz, char *mu_host, size_t mu_host_sz) {
    g_npeers = 0;
    /* Oma TS-IP */
    FILE *f = popen("tailscale ip -4 2>/dev/null | head -1", "r");
    if (f) { if (fgets(mu_ip, mu_ip_sz, f)) { mu_ip[strcspn(mu_ip, "\n")] = 0; } pclose(f); }
    FILE *h = popen("hostname 2>/dev/null", "r");
    if (h) { if (fgets(mu_host, mu_host_sz, h)) { mu_host[strcspn(mu_host, "\n")] = 0; } pclose(h); }

    /* SELF + PEER kombineeritud — Self oli puudu, x395 ei näinud iseennast */
    const char *cmd =
        "tailscale status --json 2>/dev/null | jq -r '"
        "([.Self] + (.Peer | to_entries | map(.value))) | "
        ".[] | "
        "\"\\(.DNSName | split(\".\")[0])\\t\\(.TailscaleIPs[0] // \"?\")\\t\\(.User // \"?\")\\t\\(.Online)\"'";
    FILE *p = popen(cmd, "r");
    if (!p) return -1;

    /* Kogu tooresse listi kõik peers */
    peer_t toore[MAX_PEERS]; int n_toore = 0;
    char buf[256];
    while (fgets(buf, sizeof(buf), p) && n_toore < MAX_PEERS) {
        peer_t *e = &toore[n_toore];
        memset(e, 0, sizeof(*e));
        char online[8] = "";
        if (sscanf(buf, "%63[^\t]\t%47[^\t]\t%63[^\t]\t%7s",
                   e->host, e->tsip, e->user, online) >= 3) {
            e->online = (strncmp(online, "true", 4) == 0);
            e->pr_nr = pr_ip_st(e->tsip);
            /* Tailscale ".User" on KONTO-omaniku-nimi (e-mail), MITTE Linux SSH-kasutaja.
               Hostname-põhine mapping (vt Portiaz Show 6-masina paigaldus): */
            if      (!strcasecmp(e->host, "x395"))  strncpy(e->user, "kasutaja", sizeof(e->user)-1);
            else if (!strcasecmp(e->host, "dellv")) strncpy(e->user, "kasutaja", sizeof(e->user)-1);
            else if (!strcasecmp(e->host, "m5"))    strncpy(e->user, "brunn",    sizeof(e->user)-1);
            else if (!strcasecmp(e->host, "m7"))    strncpy(e->user, "kasutaja", sizeof(e->user)-1);
            else if (!strcasecmp(e->host, "t420"))  strncpy(e->user, "brunn",    sizeof(e->user)-1);
            else if (!strcasecmp(e->host, "sonic")) strncpy(e->user, "user",     sizeof(e->user)-1);
            else if (!strcasecmp(e->host, "della")) strncpy(e->user, "kasutaja", sizeof(e->user)-1);
            else if (!strcasecmp(e->host, "dellb")) strncpy(e->user, "kasutaja", sizeof(e->user)-1);
            else if (!strcasecmp(e->host, "msi"))   strncpy(e->user, "user",     sizeof(e->user)-1);
            else { char *at = strchr(e->user, '@'); if (at) *at = 0; }
            e->user[sizeof(e->user)-1] = 0;
            n_toore++;
        }
    }
    pclose(p);

    /* Reordering: whitelist järjekorras — kui pole leitud, placeholder rida */
    for (int i = 0; VALGE_NIMEKIRI[i] != NULL && g_npeers < MAX_PEERS; i++) {
        const char *soovitud = VALGE_NIMEKIRI[i];
        int leitud = -1;
        for (int j = 0; j < n_toore; j++) {
            if (strcasecmp(toore[j].host, soovitud) == 0) { leitud = j; break; }
        }
        peer_t *uus = &g_peers[g_npeers++];
        if (leitud >= 0) {
            *uus = toore[leitud];
        } else {
            memset(uus, 0, sizeof(*uus));
            strncpy(uus->host, soovitud, sizeof(uus->host)-1);
            strncpy(uus->tsip, "—", sizeof(uus->tsip)-1);
            strncpy(uus->user, "(pole võrgus)", sizeof(uus->user)-1);
            uus->online = 0;
            uus->pr_nr  = 0;
        }
        /* PR-numbri lisamine kui pole IP-st arvutatud */
        if (uus->pr_nr == 0) {
            if (!strcasecmp(soovitud, "x395"))  uus->pr_nr = 1;
            else if (!strcasecmp(soovitud, "dellv")) uus->pr_nr = 2;
            else if (!strcasecmp(soovitud, "t420"))  uus->pr_nr = 3;
            else if (!strcasecmp(soovitud, "sonic")) uus->pr_nr = 4;
            else if (!strcasecmp(soovitud, "m7"))    uus->pr_nr = 5;
        }
    }
    return g_npeers;
}

/* ─────────────── GL shader (sama mis catmap_render.c) ─────────────── */
static const char *vs =
    "#version 330 core\n"
    "layout(location=0) in vec2 a_pos;\n"
    "layout(location=1) in vec2 a_uv;\n"
    "out vec2 v_uv;\n"
    "void main() { v_uv = a_uv; gl_Position = vec4(a_pos, 0.0, 1.0); }\n";
static const char *fs =
    "#version 330 core\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_tex;\n"
    "out vec4 fc;\n"
    "void main() { fc = texture(u_tex, v_uv); }\n";

static GLuint komp(GLenum t, const char *s) {
    GLuint sh = glCreateShader(t); glShaderSource(sh, 1, &s, NULL); glCompileShader(sh);
    GLint ok; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[1024]; glGetShaderInfoLog(sh, sizeof(log), NULL, log);
               fprintf(stderr, "[overlay] shader: %s\n", log); glDeleteShader(sh); return 0; }
    return sh;
}

static int gl_init_done = 0;
static int gl_init(void) {
    if (gl_init_done) return 0;
    GLuint v = komp(GL_VERTEX_SHADER, vs);
    GLuint f = komp(GL_FRAGMENT_SHADER, fs);
    if (!v || !f) return -1;
    g_prog = glCreateProgram();
    glAttachShader(g_prog, v); glAttachShader(g_prog, f);
    glLinkProgram(g_prog);
    glDeleteShader(v); glDeleteShader(f);
    g_u_tex = glGetUniformLocation(g_prog, "u_tex");
    glGenVertexArrays(1, &g_vao);
    glGenBuffers(1, &g_vbo);
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)(2*sizeof(float)));
    glBindVertexArray(0);
    gl_init_done = 1;
    return 0;
}

static int fonts_init(void) {
    if (g_f_pealk) return 0;
    if (TTF_Init() != 0 && TTF_WasInit() == 0) return -1;
    g_f_pealk = TTF_OpenFont(FONT_PATH, 28);
    g_f_rida  = TTF_OpenFont(FONT_MONO_PATH, 18);
    g_f_silt  = TTF_OpenFont(FONT_PATH, 14);
    if (!g_f_pealk || !g_f_rida || !g_f_silt) {
        fprintf(stderr, "[overlay] TTF_OpenFont viga: %s\n", TTF_GetError());
        return -2;
    }
    return 0;
}

/* Joonista tekst pixel-koordinaadis (px, py vasak-üla; NDC arvutusega) */
static void joonista_tekst(TTF_Font *font, const char *teks, int px, int py,
                           int win_w, int win_h, SDL_Color col)
{
    if (!font || !teks || !*teks) return;
    SDL_Surface *s = TTF_RenderUTF8_Blended(font, teks, col);
    if (!s) return;
    SDL_Surface *r = SDL_ConvertSurfaceFormat(s, SDL_PIXELFORMAT_ABGR8888, 0);
    SDL_FreeSurface(s);
    if (!r) return;

    GLuint tex; glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, r->w, r->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, r->pixels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    /* px,py top-left → NDC (origin keskpunkt, y üles) */
    float x0 = (px / (float)win_w) * 2.0f - 1.0f;
    float x1 = ((px + r->w) / (float)win_w) * 2.0f - 1.0f;
    float y0 = 1.0f - (py / (float)win_h) * 2.0f;
    float y1 = 1.0f - ((py + r->h) / (float)win_h) * 2.0f;

    float v[] = {
        x0, y0, 0,0,   x1, y0, 1,0,   x1, y1, 1,1,
        x0, y0, 0,0,   x1, y1, 1,1,   x0, y1, 0,1,
    };
    glUseProgram(g_prog);
    glUniform1i(g_u_tex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_DYNAMIC_DRAW);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glDeleteTextures(1, &tex);
    SDL_FreeSurface(r);
}

/* Joonista täidetud ristkülik */
static void joonista_kast(int px, int py, int kw, int kh, int win_w, int win_h,
                          float r, float g, float b, float a)
{
    /* Loome 1×1 ühevärvilise tekstuuri ja rakendame quad-i peal */
    GLuint tex; glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    unsigned char px_data[4] = { (unsigned char)(r*255), (unsigned char)(g*255),
                                  (unsigned char)(b*255), (unsigned char)(a*255) };
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px_data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    float x0 = (px / (float)win_w) * 2.0f - 1.0f;
    float x1 = ((px + kw) / (float)win_w) * 2.0f - 1.0f;
    float y0 = 1.0f - (py / (float)win_h) * 2.0f;
    float y1 = 1.0f - ((py + kh) / (float)win_h) * 2.0f;
    float v[] = {
        x0, y0, 0,0,   x1, y0, 1,0,   x1, y1, 1,1,
        x0, y0, 0,0,   x1, y1, 1,1,   x0, y1, 0,1,
    };
    glUseProgram(g_prog);
    glUniform1i(g_u_tex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_DYNAMIC_DRAW);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glDeleteTextures(1, &tex);
}

/* Salvesta peaarvuti.cfg */
static int salvesta_peaarvuti(const peer_t *p, int mu_pr_nr) {
    char dir[512], path[512];
    snprintf(dir, sizeof(dir), "%s/.config/cat-tv", getenv("HOME") ?: "/tmp");
    mkdir(dir, 0700);
    snprintf(path, sizeof(path), "%s/peaarvuti.cfg", dir);
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    fprintf(f, "# CAT-TV show-peaarvuti\n");
    fprintf(f, "# Loodud: SDL peer-overlay\n");
    fprintf(f, "USER=%s\n", p->user);
    fprintf(f, "TSIP=%s\n", p->tsip);
    fprintf(f, "PR=%d\n", mu_pr_nr > 0 ? mu_pr_nr : 1);
    fclose(f);
    return 0;
}

/* Kustuta peaarvuti.cfg (tühistus) */
static void kustuta_peaarvuti(void) {
    char path[512];
    snprintf(path, sizeof(path), "%s/.config/cat-tv/peaarvuti.cfg",
             getenv("HOME") ?: "/tmp");
    unlink(path);
}

/* ─────────────── Avalik: catmap_overlay_show ─────────────── */

int catmap_overlay_show(SDL_Window *win) {
    if (fonts_init() != 0) return -1;
    if (gl_init() != 0) return -2;

    char mu_ip[48] = "", mu_host[64] = "";
    if (lae_peers(mu_ip, sizeof(mu_ip), mu_host, sizeof(mu_host)) < 1) {
        fprintf(stderr, "[overlay] tailscale peers nimekiri tühi\n");
        return -3;
    }
    int mu_pr = pr_ip_st(mu_ip);
    g_valitud = 0;

    SDL_Color valge = {255,255,255,255};
    SDL_Color tsyaan = {0,240,255,255};
    SDL_Color hall = {136,136,144,255};
    SDL_Color punane = {255,80,80,255};

    int run = 1;
    int valitud_idx = -1;
    int valikut_tehti = 0;

    while (run) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) { run = 0; valikut_tehti = 0; break; }
            if (ev.type == SDL_KEYDOWN) {
                switch (ev.key.keysym.sym) {
                case SDLK_ESCAPE:
                case SDLK_a:
                    /* ESC v A = sulge overlay, AGA konfi JÄÄB (sünk püsib). */
                    run = 0; valikut_tehti = 0;
                    break;
                case SDLK_d:
                    /* D = deaktiveeri sünk-režiim (kustuta konfi + state → OOTAB_PEAARVUTIT).
                       CAT-TV läheb tagasi tava-mapping-režiimi. */
                    kustuta_peaarvuti();
                    catmap_deaktiveeri();
                    run = 0; valikut_tehti = 0;
                    fprintf(stderr, "[overlay] DEAKTIVEERITUD — konfi kustutatud, tava-projmap käivitub\n");
                    break;
                case SDLK_UP:
                    if (g_npeers > 0) g_valitud = (g_valitud - 1 + g_npeers) % g_npeers;
                    break;
                case SDLK_DOWN:
                    if (g_npeers > 0) g_valitud = (g_valitud + 1) % g_npeers;
                    break;
                case SDLK_RETURN:
                case SDLK_KP_ENTER:
                    if (g_peers[g_valitud].online &&
                        g_peers[g_valitud].tsip[0] &&
                        g_peers[g_valitud].tsip[0] != '-' /* mitte placeholder */) {
                        if (salvesta_peaarvuti(&g_peers[g_valitud], mu_pr) == 0) {
                            valitud_idx = g_valitud;
                            valikut_tehti = 1;
                        }
                        run = 0;
                    }
                    break;
                }
            }
        }

        /* Joonista */
        int ww, wh; SDL_GetWindowSize(win, &ww, &wh);
        glViewport(0, 0, ww, wh);
        glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT);

        /* Pealkiri */
        joonista_tekst(g_f_pealk, "▲ PORTIAZ CAT-TV — vali show-peaarvuti",
                       40, 30, ww, wh, tsyaan);

        char mu_silt[160];
        snprintf(mu_silt, sizeof(mu_silt), "Sinu masin: %s (PR%d, %s)",
                 mu_host[0]?mu_host:"?", mu_pr, mu_ip[0]?mu_ip:"?");
        joonista_tekst(g_f_silt, mu_silt, 40, 70, ww, wh, hall);

        /* List */
        int y0 = 120, samm = 28;
        for (int i = 0; i < g_npeers; i++) {
            int y = y0 + i * samm;
            peer_t *e = &g_peers[i];
            if (i == g_valitud) {
                joonista_kast(30, y - 4, ww - 60, samm, ww, wh, 0.0f, 0.94f, 1.0f, 0.18f);
                joonista_tekst(g_f_rida, "►", 40, y, ww, wh, tsyaan);
            }
            char rida[256];
            const char *st = e->online ? "" : "  [offline]";
            const char *pr = (e->pr_nr > 0) ? "" : "";
            char pr_silt[16] = "";
            if (e->pr_nr > 0) snprintf(pr_silt, sizeof(pr_silt), " [PR%d]", e->pr_nr);
            snprintf(rida, sizeof(rida), "%-18s  %-18s  %-20s%s%s",
                     e->host, e->tsip, e->user, pr_silt, st);
            joonista_tekst(g_f_rida, rida, 70, y,
                           ww, wh, e->online ? valge : hall);
        }

        /* Jalg */
        joonista_tekst(g_f_silt,
            "↑↓ liigu      ENTER aktiveeri      D deaktiveeri sünk      ESC/A sulge",
            40, wh - 50, ww, wh, hall);
        char nupp[160];
        const char *praegune = catmap_peaarvuti_label();
        snprintf(nupp, sizeof(nupp),
            "Peers: %d  •  praegu: %s",
            g_npeers, praegune ? praegune : "(deaktiveeritud)");
        joonista_tekst(g_f_silt, nupp, 40, wh - 28, ww, wh, hall);

        SDL_GL_SwapWindow(win);
        SDL_Delay(16);  /* ~60 fps */
    }

    if (valikut_tehti && valitud_idx >= 0) {
        fprintf(stderr, "[overlay] valitud: %s (%s) PR%d\n",
                g_peers[valitud_idx].host, g_peers[valitud_idx].tsip, mu_pr);
        return 1;
    }
    return 0;
}
