/*
 * catmap_manual.c — Manuaali overlay LIPUGA (toggle).
 *
 * Ei ole eraldi event-loop. Peamine main.c loop kontrollib `catmap_manual_naha()`
 * ja kui jah, kutsub `catmap_manual_render(win)` enne SDL_GL_SwapWindow.
 * H toggle lipu. Nooled / PgUp/Dn / Home/End / hiire-ratas kerivad
 * (käsitletud main.c-s — vt `catmap_manual_keri(int)`).
 */
#define GL_GLEXT_PROTOTYPES
#include <SDL2/SDL.h>
#include <SDL2/SDL_opengl.h>
#include <SDL2/SDL_ttf.h>
#include <stdio.h>
#include <string.h>
#include "catmap.h"

#define FONT_PATH       "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
#define FONT_MONO_PATH  "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"

/* ── Olek (lipp) ── */
static int g_naha = 0;
static int g_scroll = 0;

/* ── Manuaali sisu ── */
static const char *RIDA[] = {
    "= ▲ PORTIAZ CAT-MAP — kasutusjuhend",
    "",
    "  CAT-MAP on Projmap-i fork projektor-arvutitele, mis pollib peaarvutilt",
    "  show-signaali ja sünkroonib mappinguid kontsept_aktiivne lipu järgi.",
    "",
    "= KLAHVID",
    "",
    "  Projmap:",
    "    Q              välju projmap-ist",
    "    TAB / 1..9     vali tsoon",
    "    N / R          uus ristkülik / ring",
    "    M              meedia valija",
    "    X / DEL        kustuta tsoon",
    "    S / L          salvesta / laadi konf",
    "    C              näita/peida käepidemed",
    "    SPACE          pause/play tsoon",
    "    F              täisekraan ↔ aken",
    "",
    "  CAT-MAP show-controller:",
    "    A              Tailscale peer-valija (vali show-peaarvuti)",
    "    H              see manuaali aken — VAJUTA H UUESTI sulgemiseks",
    "    ↑↓ / PgUp/PgDn keri manuaali",
    "    Home / End     algusesse / lõppu",
    "    hiire-ratas    kerimine",
    "",
    "= OLEKUMASIN",
    "",
    "    OOTAB_PEAARVUTIT  → tavaline projmap, klahv A pole vajutatud",
    "         │",
    "         │ klahv A + peer valitud",
    "         ▼",
    "    OOTAB_SIGNAALI    „Signaali ootel...!\" overlay",
    "         │",
    "         │ pr.<N>.enabled = true",
    "         ▼",
    "    COUNTDOWN         start_offset_s mahalugemine",
    "         │",
    "         │ T = 0",
    "         ▼",
    "    MANGIB            videod mängivad",
    "         │",
    "         │ pr.<N>.enabled = false v kontsept = false",
    "         ▼",
    "    STOP (vaikselt taustal)",
    "",
    "= POLLING (SSH iga 3 s)",
    "",
    "    ssh -i ~/.ssh/cat_map_ed25519 USER@TSIP \\",
    "        \"cat /var/www/html/show/show_config.json\" | \\",
    "        jq -j '...kontsept_aktiivne pr.N.enabled start_offset_s'",
    "",
    "  LOKAALNE režiim: peaarvuti = ise → otse fail (ilma SSH-ita).",
    "",
    "= KONFI",
    "",
    "  ~/.config/cat-map/peaarvuti.cfg",
    "      USER=kasutaja",
    "      TSIP=100.64.90.40",
    "      PR=1",
    "",
    "  Loodakse klahv A overlay-st. Kustutatakse A → ESC tühistus.",
    "",
    "= PR-MASINAD",
    "",
    "    PR1 = x395   100.64.90.40",
    "    PR2 = dellv  100.74.185.19",
    "    PR3 = t420   100.67.36.111",
    "    PR4 = sonic  100.103.0.51",
    "",
    "  Show admin paneel:  http://<peaarvuti-IP>/show/show_admin.html",
    "",
    "= TÕRKEOTSING",
    "",
    "  Polling ebaõnnestub:",
    "    - kontrolli ~/.ssh/cat_map_ed25519 olemasolu",
    "    - kontrolli public-key peaarvuti authorized_keys-is",
    "    - kontrolli jq paigaldus (apt install jq)",
    "",
    "  Test käsitsi:",
    "    ssh -i ~/.ssh/cat_map_ed25519 USER@TSIP \\",
    "        'cat /var/www/html/show/show_config.json'",
    "",
    "= VIKID",
    "",
    "  https://viki.portiaze.eu/viki/index.php/Portiaz_Show_arhitektuur",
    "  https://viki.portiaze.eu/viki/index.php/CAT-MAP_arhitektuur",
    "",
    "= UUE PR-ARVUTI PAIGALDUS",
    "",
    "    bash ~/cat-map/install-pr.sh <ssh_host>",
    "",
    "─── Vajuta H sulgemiseks ───",
    NULL
};

/* ── GL/font state ── */
static TTF_Font *g_f_p = NULL;
static TTF_Font *g_f_r = NULL;
static GLuint mg_prog = 0, mg_vao = 0, mg_vbo = 0;
static GLint  mg_u_tex = -1;
static int    mg_init = 0;

static const char *mvs =
    "#version 330 core\n"
    "layout(location=0) in vec2 a_pos;\n"
    "layout(location=1) in vec2 a_uv;\n"
    "out vec2 v_uv;\n"
    "void main() { v_uv = a_uv; gl_Position = vec4(a_pos, 0.0, 1.0); }\n";
static const char *mfs =
    "#version 330 core\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_tex;\n"
    "out vec4 fc;\n"
    "void main() { fc = texture(u_tex, v_uv); }\n";

static GLuint komp(GLenum t, const char *s) {
    GLuint sh = glCreateShader(t); glShaderSource(sh, 1, &s, NULL); glCompileShader(sh);
    GLint ok; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) { glDeleteShader(sh); return 0; }
    return sh;
}

static int ensure_init(void) {
    if (mg_init) return 0;
    if (TTF_WasInit() == 0 && TTF_Init() != 0) return -1;
    g_f_p = TTF_OpenFont(FONT_PATH, 22);
    g_f_r = TTF_OpenFont(FONT_MONO_PATH, 15);
    if (!g_f_p || !g_f_r) return -2;

    GLuint v = komp(GL_VERTEX_SHADER, mvs);
    GLuint f = komp(GL_FRAGMENT_SHADER, mfs);
    if (!v || !f) return -3;
    mg_prog = glCreateProgram();
    glAttachShader(mg_prog, v); glAttachShader(mg_prog, f);
    glLinkProgram(mg_prog);
    glDeleteShader(v); glDeleteShader(f);
    mg_u_tex = glGetUniformLocation(mg_prog, "u_tex");
    glGenVertexArrays(1, &mg_vao); glGenBuffers(1, &mg_vbo);
    glBindVertexArray(mg_vao); glBindBuffer(GL_ARRAY_BUFFER, mg_vbo);
    glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)(2*sizeof(float)));
    glBindVertexArray(0);
    mg_init = 1;
    return 0;
}

/* Joonista tekst (pikslites top-left) */
static void m_text(TTF_Font *fnt, const char *teks, int px, int py,
                   int ww, int wh, SDL_Color col)
{
    if (!fnt || !teks || !*teks) return;
    SDL_Surface *s = TTF_RenderUTF8_Blended(fnt, teks, col);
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
    glUseProgram(mg_prog);
    glUniform1i(mg_u_tex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindVertexArray(mg_vao);
    glBindBuffer(GL_ARRAY_BUFFER, mg_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_DYNAMIC_DRAW);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glDeleteTextures(1, &tex);
    SDL_FreeSurface(r);
}

/* Joonista ühevärviline ristkülik (alus-paneel manuaali taga) */
static void m_kast(int px, int py, int w, int h, int ww, int wh,
                   float r, float g, float b, float a)
{
    GLuint tex; glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    unsigned char px_data[4] = {(unsigned char)(r*255),(unsigned char)(g*255),
                                 (unsigned char)(b*255),(unsigned char)(a*255)};
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px_data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    float x0 = (px/(float)ww)*2-1, x1 = ((px+w)/(float)ww)*2-1;
    float y0 = 1-(py/(float)wh)*2, y1 = 1-((py+h)/(float)wh)*2;
    float v[] = {x0,y0,0,0, x1,y0,1,0, x1,y1,1,1, x0,y0,0,0, x1,y1,1,1, x0,y1,0,1};
    glUseProgram(mg_prog);
    glUniform1i(mg_u_tex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindVertexArray(mg_vao);
    glBindBuffer(GL_ARRAY_BUFFER, mg_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_DYNAMIC_DRAW);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glDeleteTextures(1, &tex);
}

static int loendi_pikkus(void) {
    int n = 0; while (RIDA[n] != NULL) n++; return n;
}

/* ── Avalik API ── */

void catmap_manual_toggle(void) {
    g_naha = !g_naha;
    if (g_naha) g_scroll = 0;  /* avamisel alga algusest */
}

int catmap_manual_naha(void) { return g_naha; }

void catmap_manual_keri(int delta) {
    if (!g_naha) return;
    g_scroll += delta;
    int n = loendi_pikkus();
    if (g_scroll > n - 1) g_scroll = n - 1;
    if (g_scroll < 0) g_scroll = 0;
}

void catmap_manual_render(SDL_Window *win) {
    if (!g_naha) return;
    if (ensure_init() != 0) return;

    int ww, wh; SDL_GetWindowSize(win, &ww, &wh);

    /* Poolläbipaistev must paneel kogu ekraani peal */
    m_kast(0, 0, ww, wh, ww, wh, 0, 0, 0, 0.92f);

    const int RIDA_KORG = 22, TOP_PAD = 70, LEFT_PAD = 40;
    int nahtavaid = (wh - TOP_PAD - 50) / RIDA_KORG;
    if (nahtavaid < 1) nahtavaid = 1;
    int ridu = loendi_pikkus();
    int max_scroll = ridu - nahtavaid;
    if (max_scroll < 0) max_scroll = 0;
    if (g_scroll > max_scroll) g_scroll = max_scroll;

    SDL_Color tsyaan  = {0,240,255,255};
    SDL_Color valge   = {230,230,230,255};
    SDL_Color hall    = {136,136,144,255};
    SDL_Color kollane = {255,200,80,255};

    m_text(g_f_p, "▲ PORTIAZ CAT-MAP — manuaal", LEFT_PAD, 20, ww, wh, tsyaan);
    char rs[80];
    snprintf(rs, sizeof(rs), "rida %d/%d  ↑↓ PgUp/Dn Home/End • H sulge",
             g_scroll + 1, ridu);
    m_text(g_f_r, rs, LEFT_PAD, 48, ww, wh, hall);

    for (int i = 0; i < nahtavaid && (g_scroll + i) < ridu; i++) {
        const char *t = RIDA[g_scroll + i];
        SDL_Color col = valge;
        if (t[0] == '=') {
            t = (t[1] == ' ') ? t + 2 : t + 1;
            col = tsyaan;
        } else if (strstr(t, "ssh ") || strstr(t, "bash ") || strstr(t, "apt ")) {
            col = kollane;
        }
        m_text(g_f_r, t, LEFT_PAD, TOP_PAD + i * RIDA_KORG, ww, wh, col);
    }
}
