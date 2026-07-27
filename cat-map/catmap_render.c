/*
 * catmap_render.c — SDL_ttf + OpenGL text overlay CAT-MAP signaali-ootus + countdown UI.
 *
 * Render-rada:
 *   TTF_RenderUTF8_Blended → SDL_Surface → glTexImage2D → fullscreen quad shader-iga.
 *
 * Stiil: must taust, valge tekst ekraani keskel, tsüaani äär (Portiazaudent stiili).
 */
#define GL_GLEXT_PROTOTYPES
#include <SDL2/SDL.h>
#include <SDL2/SDL_opengl.h>
#include <SDL2/SDL_ttf.h>
#include <stdio.h>
#include <string.h>
#include "catmap.h"

#define FONT_PATH "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"

static TTF_Font *g_font_kesk  = NULL;   /* „Signaali ootel...!" */
static TTF_Font *g_font_suur  = NULL;   /* countdown number */
static TTF_Font *g_font_silt  = NULL;   /* peaarvuti silt all */

static GLuint g_prog = 0;
static GLuint g_vao = 0, g_vbo = 0;
static GLint  g_u_tex = -1;

/* ─────────────── GL shader text-tekstuuri quad-le ─────────────── */

static const char *vs_src =
    "#version 330 core\n"
    "layout(location=0) in vec2 a_pos;\n"
    "layout(location=1) in vec2 a_uv;\n"
    "out vec2 v_uv;\n"
    "void main() { v_uv = a_uv; gl_Position = vec4(a_pos, 0.0, 1.0); }\n";

static const char *fs_src =
    "#version 330 core\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_tex;\n"
    "out vec4 fc;\n"
    "void main() { fc = texture(u_tex, v_uv); }\n";

static GLuint kompimi_shader(GLenum t, const char *src) {
    GLuint s = glCreateShader(t);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), NULL, log);
        fprintf(stderr, "[catmap_render] shader compile viga: %s\n", log);
        glDeleteShader(s); return 0;
    }
    return s;
}

int catmap_render_init(void) {
    if (TTF_Init() != 0) { fprintf(stderr, "TTF_Init: %s\n", TTF_GetError()); return -1; }
    g_font_kesk = TTF_OpenFont(FONT_PATH, 72);
    g_font_suur = TTF_OpenFont(FONT_PATH, 360);
    g_font_silt = TTF_OpenFont(FONT_PATH, 24);
    if (!g_font_kesk || !g_font_suur || !g_font_silt) {
        fprintf(stderr, "TTF_OpenFont: %s\n", TTF_GetError());
        return -2;
    }

    GLuint vs = kompimi_shader(GL_VERTEX_SHADER, vs_src);
    GLuint fs = kompimi_shader(GL_FRAGMENT_SHADER, fs_src);
    if (!vs || !fs) return -3;
    g_prog = glCreateProgram();
    glAttachShader(g_prog, vs); glAttachShader(g_prog, fs);
    glLinkProgram(g_prog);
    glDeleteShader(vs); glDeleteShader(fs);
    g_u_tex = glGetUniformLocation(g_prog, "u_tex");

    glGenVertexArrays(1, &g_vao);
    glGenBuffers(1, &g_vbo);
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)(2*sizeof(float)));
    glBindVertexArray(0);

    return 0;
}

/* ─────────────── Tekst → tekstuur → quad ─────────────── */

static void joonista_tekst(TTF_Font *font, const char *teks,
                           int win_w, int win_h, float keski_y_ndc,
                           SDL_Color col)
{
    if (!font || !teks) return;
    SDL_Surface *s = TTF_RenderUTF8_Blended(font, teks, col);
    if (!s) return;

    /* Konverteeri RGBA-le et glTexImage2D oleks ühetaoline */
    SDL_Surface *rgba = SDL_ConvertSurfaceFormat(s, SDL_PIXELFORMAT_ABGR8888, 0);
    SDL_FreeSurface(s);
    if (!rgba) return;

    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, rgba->w, rgba->h, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, rgba->pixels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    /* arvuta NDC-d ekraani keskele */
    float w_ndc = (float)rgba->w / (float)win_w * 2.0f;
    float h_ndc = (float)rgba->h / (float)win_h * 2.0f;
    float x0 = -w_ndc / 2.0f, x1 = w_ndc / 2.0f;
    float y0 = keski_y_ndc - h_ndc / 2.0f, y1 = keski_y_ndc + h_ndc / 2.0f;

    /* UV-d ülevalt-alla (SDL surface on top-left origin, GL alt-üles) */
    float verts[] = {
        x0, y0, 0.0f, 1.0f,
        x1, y0, 1.0f, 1.0f,
        x1, y1, 1.0f, 0.0f,
        x0, y0, 0.0f, 1.0f,
        x1, y1, 1.0f, 0.0f,
        x0, y1, 0.0f, 0.0f,
    };

    glUseProgram(g_prog);
    glUniform1i(g_u_tex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_DYNAMIC_DRAW);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);

    glDeleteTextures(1, &tex);
    SDL_FreeSurface(rgba);
}

/* ─────────────── Avalik renderfunktsioon ─────────────── */

void catmap_render_overlay(int win_w, int win_h) {
    catmap_state_t s = catmap_state();
    bool ootus = catmap_show_waiting_overlay();
    bool count = (s == CM_COUNTDOWN);
    /* MANGIB aga span väljas → must „rüü" üle tsoonide ja käepidemete. */
    bool must_ryu = (s == CM_MANGIB) && !catmap_should_play();
    if (!ootus && !count && !must_ryu) return;

    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);

    /* Vaikne must rüü span-akende vahel — ei mingit teksti, ainult mustus. */
    if (must_ryu) return;

    SDL_Color valge    = { 255, 255, 255, 255 };
    SDL_Color tsyaan   = {   0, 240, 255, 255 };
    SDL_Color hall     = { 160, 160, 160, 255 };
    SDL_Color roheline = { 120, 240, 120, 255 };
    SDL_Color punane   = { 255,  80,  80, 255 };

    if (count) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%d", catmap_countdown_remaining());
        joonista_tekst(g_font_suur, buf, win_w, win_h, 0.0f, valge);
        return;
    }

    /* OOTUS — diagnostika-paneel (asendab vana „Signaali ootel...!" kuva). */

    joonista_tekst(g_font_kesk, "PORTIAZ SHOW  —  sünk-režiim",
                   win_w, win_h, 0.65f, tsyaan);

    const char *silt = catmap_peaarvuti_label();
    char rida[256];
    if (silt) {
        snprintf(rida, sizeof(rida), "Kuulan:  %s", silt);
        joonista_tekst(g_font_silt, rida, win_w, win_h, 0.48f, valge);
    }

    int polling_ok   = catmap_diag_polling_ok();
    int polling_kats = catmap_diag_katseid();
    int polling_aeg  = catmap_diag_polling_aeg_s();
    int lokaalne     = catmap_diag_lokaalne();
    int k            = catmap_diag_kontsept();
    int e            = catmap_diag_enabled();
    int pr           = catmap_diag_pr_nr();
    int span         = catmap_diag_span();

    if (polling_kats == 0) {
        snprintf(rida, sizeof(rida), "Polling:  alustab...   (%s)",
                 lokaalne ? "LOKAALNE — otse failist" : "SSH üle Tailscale");
        joonista_tekst(g_font_silt, rida, win_w, win_h, 0.35f, hall);
    } else {
        snprintf(rida, sizeof(rida),
                 "Polling:  %s   viimati %ds tagasi   (%d katset, %s)",
                 polling_ok ? "OK" : "VIGA",
                 polling_aeg < 0 ? 0 : polling_aeg,
                 polling_kats,
                 lokaalne ? "LOKAALNE" : "SSH");
        joonista_tekst(g_font_silt, rida, win_w, win_h, 0.35f,
                       polling_ok ? roheline : punane);
    }

    snprintf(rida, sizeof(rida), "kontsept_aktiivne:   %s",
             k ? "TRUE" : "FALSE");
    joonista_tekst(g_font_silt, rida, win_w, win_h, 0.18f,
                   k ? roheline : punane);

    snprintf(rida, sizeof(rida), "pr.%d.enabled:        %s",
             pr, e ? "TRUE" : "FALSE");
    joonista_tekst(g_font_silt, rida, win_w, win_h, 0.08f,
                   e ? roheline : punane);

    snprintf(rida, sizeof(rida), "span_aktiivne:       %s",
             span ? "TRUE" : "FALSE");
    joonista_tekst(g_font_silt, rida, win_w, win_h, -0.02f,
                   span ? roheline : hall);

    /* Mis blokeerib — üks selge tegevus-juhend kuvarile. */
    if (polling_kats == 0) {
        joonista_tekst(g_font_silt, "→ ootan esimest pollingu-tulemust...",
                       win_w, win_h, -0.20f, hall);
    } else if (!polling_ok) {
        joonista_tekst(g_font_silt,
                       "→ POLLING EI TÖÖTA. Kontrolli SSH-võti + peaarvuti show_config.json",
                       win_w, win_h, -0.20f, punane);
    } else if (!k) {
        joonista_tekst(g_font_silt,
                       "→ LÜLITA SISSE: admin paneelis  ☑ KONTSEPT AKTIIVNE",
                       win_w, win_h, -0.20f, punane);
    } else if (!e) {
        snprintf(rida, sizeof(rida),
                 "→ LÜLITA SISSE: admin paneelis PR%d rea checkbox", pr);
        joonista_tekst(g_font_silt, rida, win_w, win_h, -0.20f, punane);
    } else {
        joonista_tekst(g_font_silt,
                       "→ Ootan START signaali (alusta_ts)",
                       win_w, win_h, -0.20f, hall);
    }

    joonista_tekst(g_font_silt,
                   "A peaarvuti  ·  D deaktiveeri sünk  ·  H manuaal  ·  Q välju",
                   win_w, win_h, -0.85f, hall);
}

void catmap_render_shutdown(void) {
    if (g_font_kesk) TTF_CloseFont(g_font_kesk);
    if (g_font_suur) TTF_CloseFont(g_font_suur);
    if (g_font_silt) TTF_CloseFont(g_font_silt);
    if (g_prog) glDeleteProgram(g_prog);
    if (g_vao) glDeleteVertexArrays(1, &g_vao);
    if (g_vbo) glDeleteBuffers(1, &g_vbo);
    TTF_Quit();
}
