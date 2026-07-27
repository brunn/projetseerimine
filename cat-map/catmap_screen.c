/*
 * catmap_screen.c — Klahv 'E' ekraani-valija + ekraan-konf.
 *
 * Sama mootor kui klahv H manuaal-overlay (lipuga toggle).
 * Loeb SDL_GetNumVideoDisplays() + bounds + name, salvestab valitud
 * ekraan-numbri + tüübi (töölaud/projektor) faili ~/.config/cat-map/ekraan.cfg.
 *
 * Vaikimisi käitumine käivitamisel:
 *   - kui konfi puudub: ekraan 0 (see mis on), fullscreen
 *   - kui konfi olemas + see ekraan saadaval: paigalda sinna
 *   - kui konfi olemas + ekraan kadunud (kaabel välja): kasuta ekraan 0
 */
#define GL_GLEXT_PROTOTYPES
#include <SDL2/SDL.h>
#include <SDL2/SDL_opengl.h>
#include <SDL2/SDL_ttf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "catmap.h"

#define FONT_PATH       "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
#define FONT_MONO_PATH  "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"
#define MAX_EKRAANE     8

typedef struct {
    int   nr;
    char  nimi[64];
    int   w, h;
    int   x, y;
    int   tyyp;   /* 0 = projektor, 1 = töölaud */
} ekraan_t;

static ekraan_t g_ek[MAX_EKRAANE];
static int      g_n_ek = 0;
static int      g_naha = 0;     /* lipp — overlay nähtaval? */
static int      g_valitud = 0;  /* praegune kursori-rida */
static int      g_aktiivne = 0; /* mis ekraan on praegu CAT-MAP-i all */

/* GL/font state */
static TTF_Font *fp = NULL, *fr = NULL;
static GLuint sg_prog = 0, sg_vao = 0, sg_vbo = 0;
static GLint  sg_u_tex = -1;
static int    sg_init = 0;

static const char *svs =
    "#version 330 core\n"
    "layout(location=0) in vec2 a_pos;\n"
    "layout(location=1) in vec2 a_uv;\n"
    "out vec2 v_uv;\n"
    "void main() { v_uv = a_uv; gl_Position = vec4(a_pos, 0.0, 1.0); }\n";
static const char *sfs =
    "#version 330 core\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_tex;\n"
    "out vec4 fc;\n"
    "void main() { fc = texture(u_tex, v_uv); }\n";

static GLuint s_komp(GLenum t, const char *s) {
    GLuint sh = glCreateShader(t); glShaderSource(sh, 1, &s, NULL); glCompileShader(sh);
    GLint ok; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) { glDeleteShader(sh); return 0; }
    return sh;
}

static int s_ensure(void) {
    if (sg_init) return 0;
    if (TTF_WasInit() == 0 && TTF_Init() != 0) return -1;
    fp = TTF_OpenFont(FONT_PATH, 22);
    fr = TTF_OpenFont(FONT_MONO_PATH, 16);
    if (!fp || !fr) return -2;
    GLuint v = s_komp(GL_VERTEX_SHADER, svs);
    GLuint f = s_komp(GL_FRAGMENT_SHADER, sfs);
    if (!v || !f) return -3;
    sg_prog = glCreateProgram();
    glAttachShader(sg_prog, v); glAttachShader(sg_prog, f);
    glLinkProgram(sg_prog);
    glDeleteShader(v); glDeleteShader(f);
    sg_u_tex = glGetUniformLocation(sg_prog, "u_tex");
    glGenVertexArrays(1, &sg_vao); glGenBuffers(1, &sg_vbo);
    glBindVertexArray(sg_vao); glBindBuffer(GL_ARRAY_BUFFER, sg_vbo);
    glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)(2*sizeof(float)));
    glBindVertexArray(0);
    sg_init = 1;
    return 0;
}

static void s_text(TTF_Font *fnt, const char *t, int px, int py,
                   int ww, int wh, SDL_Color col) {
    if (!fnt || !t || !*t) return;
    SDL_Surface *s = TTF_RenderUTF8_Blended(fnt, t, col);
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
    float x0 = (px/(float)ww)*2-1, x1 = ((px+r->w)/(float)ww)*2-1;
    float y0 = 1-(py/(float)wh)*2, y1 = 1-((py+r->h)/(float)wh)*2;
    float v[] = {x0,y0,0,0, x1,y0,1,0, x1,y1,1,1, x0,y0,0,0, x1,y1,1,1, x0,y1,0,1};
    glUseProgram(sg_prog);
    glUniform1i(sg_u_tex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindVertexArray(sg_vao);
    glBindBuffer(GL_ARRAY_BUFFER, sg_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_DYNAMIC_DRAW);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glDeleteTextures(1, &tex);
    SDL_FreeSurface(r);
}

static void s_kast(int px, int py, int w, int h, int ww, int wh,
                   float r, float g, float b, float a) {
    GLuint tex; glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    unsigned char d[4] = {(unsigned char)(r*255),(unsigned char)(g*255),
                          (unsigned char)(b*255),(unsigned char)(a*255)};
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, d);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    float x0 = (px/(float)ww)*2-1, x1 = ((px+w)/(float)ww)*2-1;
    float y0 = 1-(py/(float)wh)*2, y1 = 1-((py+h)/(float)wh)*2;
    float v[] = {x0,y0,0,0, x1,y0,1,0, x1,y1,1,1, x0,y0,0,0, x1,y1,1,1, x0,y1,0,1};
    glUseProgram(sg_prog);
    glUniform1i(sg_u_tex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindVertexArray(sg_vao);
    glBindBuffer(GL_ARRAY_BUFFER, sg_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_DYNAMIC_DRAW);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glDeleteTextures(1, &tex);
}

/* ── Konfi I/O ── */

static void konf_path(char *out, size_t sz) {
    const char *home = getenv("HOME"); if (!home) home = "/tmp";
    snprintf(out, sz, "%s/.config/cat-map/ekraan.cfg", home);
}

/* Loe konfi. Tagastab vaikimisi ekraan-nr (0) kui konfi pole. */
int catmap_screen_loe_aktiivne(void) {
    char path[512]; konf_path(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int nr = 0; char line[128];
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "EKRAAN=%d", &nr) == 1) break;
    }
    fclose(f);
    return nr;
}

static void salvesta_konf(void) {
    char dir[512], path[512];
    snprintf(dir, sizeof(dir), "%s/.config/cat-map", getenv("HOME") ?: "/tmp");
    mkdir(dir, 0700);
    konf_path(path, sizeof(path));
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "# CAT-MAP ekraan\n");
    fprintf(f, "EKRAAN=%d\n", g_aktiivne);
    for (int i = 0; i < g_n_ek; i++) {
        fprintf(f, "# ekraan %d: %s %dx%d, tüüp=%s\n",
                i, g_ek[i].nimi, g_ek[i].w, g_ek[i].h,
                g_ek[i].tyyp == 1 ? "töölaud" : "projektor");
        fprintf(f, "TYYP_%d=%s\n", i, g_ek[i].tyyp == 1 ? "töölaud" : "projektor");
    }
    fclose(f);
}

/* Loe töölaua-tüübid konfist tagasi (et tüüp jääks valikute vahel meelde) */
static void lae_tyybid_konfist(void) {
    char path[512]; konf_path(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        int nr; char tyyp_str[16];
        if (sscanf(line, "TYYP_%d=%15s", &nr, tyyp_str) == 2) {
            if (nr >= 0 && nr < g_n_ek) {
                g_ek[nr].tyyp = (strstr(tyyp_str, "öölaud") != NULL) ? 1 : 0;
            }
        }
    }
    fclose(f);
}

/* ── Ekraanide loendi tuvastus ── */

static void laenuda_ekraanid(void) {
    g_n_ek = SDL_GetNumVideoDisplays();
    if (g_n_ek > MAX_EKRAANE) g_n_ek = MAX_EKRAANE;
    for (int i = 0; i < g_n_ek; i++) {
        SDL_Rect b = {0,0,0,0};
        SDL_GetDisplayBounds(i, &b);
        const char *nm = SDL_GetDisplayName(i);
        g_ek[i].nr = i;
        strncpy(g_ek[i].nimi, nm ? nm : "?", sizeof(g_ek[i].nimi)-1);
        g_ek[i].w = b.w; g_ek[i].h = b.h;
        g_ek[i].x = b.x; g_ek[i].y = b.y;
        g_ek[i].tyyp = 0;   /* vaikimisi projektor */
    }
    lae_tyybid_konfist();
}

/* ── Avalik API ── */

int catmap_screen_init_aknale(SDL_Window *win) {
    /* Käivitamisel: paigalda aken valitud ekraan-le. */
    laenuda_ekraanid();
    if (g_n_ek < 1) return -1;
    int nr = catmap_screen_loe_aktiivne();
    if (nr < 0 || nr >= g_n_ek) nr = 0;
    g_aktiivne = nr;
    g_valitud = nr;

    /* Pane fullscreen valitud ekraan-le */
    SDL_SetWindowFullscreen(win, 0);
    SDL_SetWindowPosition(win,
        SDL_WINDOWPOS_CENTERED_DISPLAY(nr),
        SDL_WINDOWPOS_CENTERED_DISPLAY(nr));
    SDL_SetWindowFullscreen(win, SDL_WINDOW_FULLSCREEN_DESKTOP);
    return 0;
}

void catmap_screen_toggle(void) {
    g_naha = !g_naha;
    if (g_naha) {
        laenuda_ekraanid();  /* uuendab nimekirja iga avamisel */
        g_valitud = g_aktiivne;
    }
}

int catmap_screen_naha(void) { return g_naha; }

void catmap_screen_keri(int delta) {
    if (!g_naha || g_n_ek < 1) return;
    g_valitud = (g_valitud + delta + g_n_ek) % g_n_ek;
}

void catmap_screen_toggle_tyyp(void) {
    if (!g_naha || g_n_ek < 1) return;
    g_ek[g_valitud].tyyp = !g_ek[g_valitud].tyyp;
}

/* Aktiveeri valitud ekraan (ENTER). Tagastab valitud ekraan-numbri v -1. */
int catmap_screen_aktiveeri(SDL_Window *win) {
    if (!g_naha || g_n_ek < 1) return -1;
    if (g_ek[g_valitud].tyyp == 1) {
        /* töölaua-ekraan — ei luba CAT-MAP-i sinna */
        return -1;
    }
    g_aktiivne = g_valitud;
    salvesta_konf();
    /* Liiguta aken */
    SDL_SetWindowFullscreen(win, 0);
    SDL_SetWindowPosition(win,
        SDL_WINDOWPOS_CENTERED_DISPLAY(g_aktiivne),
        SDL_WINDOWPOS_CENTERED_DISPLAY(g_aktiivne));
    SDL_SetWindowFullscreen(win, SDL_WINDOW_FULLSCREEN_DESKTOP);
    g_naha = 0;
    return g_aktiivne;
}

void catmap_screen_render(SDL_Window *win) {
    if (!g_naha) return;
    if (s_ensure() != 0) return;
    int ww, wh; SDL_GetWindowSize(win, &ww, &wh);

    /* Poolläbipaistev paneel */
    s_kast(0, 0, ww, wh, ww, wh, 0, 0, 0, 0.92f);

    SDL_Color tsyaan = {0,240,255,255};
    SDL_Color valge  = {230,230,230,255};
    SDL_Color hall   = {136,136,144,255};
    SDL_Color roheline = {120,255,120,255};
    SDL_Color punane = {255,140,140,255};

    s_text(fp, "▲ PORTIAZ CAT-MAP — vali projektsiooni-ekraan",
           40, 24, ww, wh, tsyaan);

    char info[120];
    snprintf(info, sizeof(info),
        "Praegu aktiivne: ekraan %d  (%s)",
        g_aktiivne,
        (g_aktiivne >= 0 && g_aktiivne < g_n_ek) ? g_ek[g_aktiivne].nimi : "?");
    s_text(fr, info, 40, 60, ww, wh, hall);

    int y0 = 110, samm = 32;
    for (int i = 0; i < g_n_ek; i++) {
        ekraan_t *e = &g_ek[i];
        int y = y0 + i * samm;
        if (i == g_valitud) {
            s_kast(30, y - 4, ww - 60, samm, ww, wh, 0.0f, 0.94f, 1.0f, 0.18f);
            s_text(fr, "►", 40, y, ww, wh, tsyaan);
        }
        char rida[160];
        const char *tyyp_silt = (e->tyyp == 1) ? "[töölaud]" : "[projektor]";
        const char *aktiivne_silt = (i == g_aktiivne) ? "  ← praegu" : "";
        snprintf(rida, sizeof(rida), "%d  %-16s  %dx%d  %s%s",
                 e->nr, e->nimi, e->w, e->h, tyyp_silt, aktiivne_silt);
        SDL_Color c = (e->tyyp == 1) ? punane : valge;
        if (i == g_aktiivne) c = roheline;
        s_text(fr, rida, 70, y, ww, wh, c);
    }

    /* Jalg — klahvide selgitus */
    int jalg_y = wh - 60;
    s_text(fr, "↑↓ liigu      T  vaheta tüüpi      ENTER aktiveeri      E/ESC sulge",
           40, jalg_y, ww, wh, hall);
    s_text(fr, "Konfi: ~/.config/cat-map/ekraan.cfg",
           40, jalg_y + 22, ww, wh, hall);
}
