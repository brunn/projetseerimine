/*
 * main.c — CAT-TV: puhas meedia (fullscreen), ILMA mappinguta.
 *
 * Üks fullscreen quad. Meedia tuleb CAT-TV sünk-mootorist (cattv.c): aktiivse
 * TV-ala slot ajahetkel T. Klahvid: A=vali juhtkeskus, E=vali ekraan, F=aken,
 * SPACE=paus, Q/Esc=välju. Render-overlay + ekraani-valija taaskasutatud CAT-MAP-ist.
 */
#define GL_GLEXT_PROTOTYPES
#include <SDL2/SDL.h>
#include <SDL2/SDL_opengl.h>
#include <SDL2/SDL_syswm.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <signal.h>
#include <unistd.h>
#include "video.h"
#include "catmap.h"

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int s) { (void)s; g_stop = 1; }

static const char *vert_src =
    "#version 330 core\n"
    "layout(location=0) in vec2 aPos;\n"
    "layout(location=1) in vec2 aTex;\n"
    "out vec2 vTex;\n"
    "void main(){ gl_Position=vec4(aPos,0,1); vTex=aTex; }\n";
static const char *frag_src =
    "#version 330 core\n"
    "in vec2 vTex; out vec4 fc;\n"
    "uniform sampler2D tex;\n"
    "void main(){ fc = texture(tex, vTex); }\n";

static GLuint mk_shader(GLenum t, const char *s) {
    GLuint sh = glCreateShader(t);
    glShaderSource(sh, 1, &s, NULL); glCompileShader(sh);
    int ok; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) { char b[512]; glGetShaderInfoLog(sh,512,NULL,b); fprintf(stderr,"shader: %s\n",b); }
    return sh;
}
static GLuint mk_program(const char *vs, const char *fs) {
    GLuint v = mk_shader(GL_VERTEX_SHADER, vs), f = mk_shader(GL_FRAGMENT_SHADER, fs);
    GLuint p = glCreateProgram();
    glAttachShader(p,v); glAttachShader(p,f); glLinkProgram(p);
    int ok; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { char b[512]; glGetProgramInfoLog(p,512,NULL,b); fprintf(stderr,"link: %s\n",b); }
    glDeleteShader(v); glDeleteShader(f);
    return p;
}

/* ── Ekraani auto-tuvastus (xrandr füüsilised koordinaadid) ──────────────────
   SDL_GetDisplayBounds annab mõnel HiDPI-setupil VALED (2×) koordinaadid → loeme
   otse xrandr-ist (sama ruum mis aknahaldur). Läpaka-ekraan (eDP/LVDS/DSI) vahele.
   TV = suurim väline, projektor = väikseim. Aken pannakse ääristeta täpsele
   ristkülikule (ei sõltu SDL fullscreen-snäpist, väldib moodi-vahetuse krahhi). */
/* CAT-ADMIN rolli-konf: ~/.config/cat-admin/ekraanid.cfg määrab täpselt kumb
   output on TV / projektor / töölaud. Kui määratud → see on AUTORITEETNE
   (auto-tuvastus ei eksi võrdsete ekraanide korral). Tühi → heuristika. */
static void loe_rolli_output(const char *roll, char *out, size_t n) {
    out[0] = 0;
    const char *key = (strcmp(roll,"tv")==0)        ? "TV_OUT="   :
                      (strcmp(roll,"tv2")==0)       ? "TV2_OUT="  :
                      (strcmp(roll,"projektor")==0) ? "PROJ_OUT=" : "DESKTOP_OUT=";
    const char *home = getenv("HOME"); if (!home) return;
    char path[512];
    snprintf(path, sizeof(path), "%s/.config/cat-admin/ekraanid.cfg", home);
    FILE *f = fopen(path, "r"); if (!f) return;
    char line[256]; size_t kl = strlen(key);
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, key, kl) == 0) {
            char *v = line + kl; v[strcspn(v, "\r\n")] = 0;
            strncpy(out, v, n-1); out[n-1] = 0; break;
        }
    }
    fclose(f);
}
static int leia_ekraan_rect(const char *roll, int *ox, int *oy, int *ow, int *oh) {
    char want[128]; loe_rolli_output(roll, want, sizeof(want));   /* cat-admin valik */
    if (strcmp(roll,"tv2")==0 && !want[0]) {
        /* teine TV AINULT selge määranguga — heuristika ei oska kaht TV-d eristada */
        fprintf(stderr, "[ekraan] roll=tv2 nõuab TV2_OUT= määrangut ekraanid.cfg-s\n");
        return -1;
    }
    FILE *p = popen("xrandr 2>/dev/null", "r");
    if (!p) return -1;
    char line[512]; int leitud = 0, roll_match = 0;
    long bestv = (strcmp(roll,"tv")==0) ? -1 : 0x7fffffffffffffffL;
    while (fgets(line, sizeof(line), p)) {
        char nm[128]; int w,h,x,y;
        if (sscanf(line, "%127s connected primary %dx%d+%d+%d", nm,&w,&h,&x,&y) == 5 ||
            sscanf(line, "%127s connected %dx%d+%d+%d", nm,&w,&h,&x,&y) == 5) {
            if (want[0] && strcmp(nm, want) == 0) {       /* täpne rolli-määrang võidab */
                *ox=x; *oy=y; *ow=w; *oh=h; leitud=1; roll_match=1; continue;
            }
            if (strncmp(nm,"eDP",3)==0 || strncmp(nm,"LVDS",4)==0 || strncmp(nm,"DSI",3)==0) continue;
            if (roll_match) continue;                     /* juba leitud cat-admin valik */
            long a = (long)w * h;
            int vota = (strcmp(roll,"tv")==0) ? (a > bestv) : (a < bestv);
            if (vota) { bestv=a; *ox=x; *oy=y; *ow=w; *oh=h; leitud=1; }
        }
    }
    pclose(p);
    return leitud ? 0 : -1;
}
static void mine_ekraanile(SDL_Window *win, const char *roll) {
    int x,y,w,h;
    if (leia_ekraan_rect(roll, &x,&y,&w,&h) != 0) {
        fprintf(stderr, "[ekraan] roll=%s — välist ekraani ei leitud, jään kuhu olen\n", roll);
        return;
    }
    SDL_SetWindowFullscreen(win, 0);
    SDL_SetWindowBordered(win, SDL_FALSE);
    SDL_SetWindowPosition(win, x, y);
    SDL_SetWindowSize(win, w, h);
    SDL_ShowWindow(win);
    SDL_RaiseWindow(win);
    for (int i = 0; i < 4; i++) { SDL_PumpEvents(); SDL_Delay(60); }
    /* _NET_WM_STATE_FULLSCREEN → kata KOGU ekraan üle paneeli (ei muuda video-moodi). */
    SDL_SysWMinfo wm; SDL_VERSION(&wm.version);
    if (SDL_GetWindowWMInfo(win, &wm) && wm.subsystem == SDL_SYSWM_X11) {
        char cmd[160];
        snprintf(cmd, sizeof(cmd), "wmctrl -i -r 0x%lx -b add,fullscreen 2>/dev/null",
                 (unsigned long)wm.info.x11.window);
        system(cmd);
        /* GNOME paneeli gravity nihutab fullscreen-akna ülespoole (Y -74 →
           alumine riba katmata). xdotool reaal-koordinaadiga sunnib täpselt. */
        for (int i = 0; i < 3; i++) { SDL_PumpEvents(); SDL_Delay(40); }
        snprintf(cmd, sizeof(cmd), "xdotool windowmove 0x%lx %d %d 2>/dev/null",
                 (unsigned long)wm.info.x11.window, x, y);
        system(cmd);
    }
    fprintf(stderr, "[ekraan] roll=%s → %dx%d+%d+%d (täisekraan)\n", roll, w,h,x,y);
}

int main(int argc, char **argv)
{
    /* "cat-tv 2" = teine TV samast masinast: ekraan TV2_OUT, ala masin=="<nimi>:2" */
    int inst = (argc > 1 && strcmp(argv[1], "2") == 0) ? 2 : 1;
    if (inst == 2) setenv("CATTV_INST", "2", 1);
    signal(SIGINT, on_signal); signal(SIGTERM, on_signal);

    if (SDL_Init(SDL_INIT_VIDEO) < 0) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    SDL_Window *win = SDL_CreateWindow(inst == 2 ? "cat-tv2" : "cat-tv",
                                       0, 0, 1280, 720, SDL_WINDOW_OPENGL);
    if (!win) { fprintf(stderr, "win: %s\n", SDL_GetError()); return 1; }
    mine_ekraanile(win, inst == 2 ? "tv2" : "tv"); /* CAT-TV → TV-ekraan (xrandr, ääristeta) */

    SDL_GLContext gl = SDL_GL_CreateContext(win);
    int vsync_ok = (SDL_GL_SetSwapInterval(1) == 0);

    GLuint prog = mk_program(vert_src, frag_src);

    /* Üks fullscreen quad. Video RGB on top-down → v=0 ekraani ülaservas (püstine). */
    float verts[] = {
        /* pos      uv  */
        -1.f,  1.f, 0.f, 0.f,
         1.f,  1.f, 1.f, 0.f,
         1.f, -1.f, 1.f, 1.f,
        -1.f, -1.f, 0.f, 1.f,
    };
    unsigned int idx[] = { 0,1,2, 0,2,3 };
    GLuint vao, vbo, ebo;
    glGenVertexArrays(1, &vao); glGenBuffers(1, &vbo); glGenBuffers(1, &ebo);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(idx), idx, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)(2*sizeof(float)));
    glEnableVertexAttribArray(1);

    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    /* must algtekstuur (1x1) — idle olek */
    unsigned char must[3] = {0,0,0};
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 1, 1, 0, GL_RGB, GL_UNSIGNED_BYTE, must);

    /* logi → /tmp/cattv.log, teine instants /tmp/cattv2.log (SSH-ist kontrollitav) */
    { FILE *lf = freopen(inst == 2 ? "/tmp/cattv2.log" : "/tmp/cattv.log", "a", stderr);
      if (lf) setvbuf(lf, NULL, _IOLBF, 0);
      fprintf(stderr, "\n===== CAT-TV%s käivitus %ld =====\n", inst == 2 ? "2" : "", (long)time(NULL)); }

    if (catmap_init() != 0) fprintf(stderr, "[cattv] init ebaõnnestus\n");
    if (catmap_render_init() != 0) fprintf(stderr, "[cattv] render init ebaõnnestus\n");
    mine_ekraanile(win, inst == 2 ? "tv2" : "tv"); /* auto-tuvastus ülim: TV-ekraan */

    int ww, wh; SDL_GetWindowSize(win, &ww, &wh);

    VideoPlayer *vp = NULL;
    char cur_media[320] = "";
    int tw = 0, th = 0;
    int paused = 0;
    bool videod_pausis = false;
    Uint32 viimati_kontroll = 0;
    int eelmine_v = -1;

    while (!g_stop) {
        Uint32 frame_start = SDL_GetTicks();
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_QUIT: g_stop = 1; break;
            case SDL_WINDOWEVENT:
                if (ev.window.event == SDL_WINDOWEVENT_RESIZED ||
                    ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED)
                    SDL_GetWindowSize(win, &ww, &wh);
                break;
            case SDL_KEYDOWN:
                switch (ev.key.keysym.sym) {
                case SDLK_q: case SDLK_ESCAPE: g_stop = 1; break;
                case SDLK_a:
                    catmap_overlay_show(win);
                    catmap_reload_peaarvuti();
                    break;
                case SDLK_e: catmap_screen_toggle(); break;
                case SDLK_t: if (catmap_screen_naha()) catmap_screen_toggle_tyyp(); break;
                case SDLK_RETURN: case SDLK_KP_ENTER:
                    if (catmap_screen_naha()) {
                        int uus = catmap_screen_aktiveeri(win);
                        if (uus >= 0) SDL_GetWindowSize(win, &ww, &wh);
                    }
                    break;
                case SDLK_UP:   if (catmap_screen_naha()) catmap_screen_keri(-1); break;
                case SDLK_DOWN: if (catmap_screen_naha()) catmap_screen_keri(+1); break;
                case SDLK_SPACE:
                    if (vp) { paused = !paused; video_set_paused(vp, paused); }
                    break;
                case SDLK_f: {
                    Uint32 fl = SDL_GetWindowFlags(win);
                    if (fl & SDL_WINDOW_FULLSCREEN_DESKTOP) {
                        SDL_SetWindowFullscreen(win, 0);
                        SDL_SetWindowSize(win, 800, 600);
                        SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
                    } else SDL_SetWindowFullscreen(win, SDL_WINDOW_FULLSCREEN_DESKTOP);
                    SDL_GetWindowSize(win, &ww, &wh);
                    } break;
                }
                break;
            }
        }

        Uint32 now = SDL_GetTicks();

        /* meedia-vahetus: iga 500ms VÕI versiooni muutus */
        int v_uus = catmap_mapping_versioon();
        if (v_uus != eelmine_v || now - viimati_kontroll > 500) {
            viimati_kontroll = now; eelmine_v = v_uus;
            const char *soov = catmap_zone_url(0);   /* NULL kui ei mängi */
            if (soov && soov[0] && strcmp(cur_media, soov) != 0) {
                if (vp) { video_close(vp); vp = NULL; }
                vp = video_open(soov);
                if (vp) {
                    strncpy(cur_media, soov, sizeof(cur_media)-1);
                    cur_media[sizeof(cur_media)-1] = 0;
                    tw = video_width(vp); th = video_height(vp);
                    glBindTexture(GL_TEXTURE_2D, tex);
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, tw, th, 0,
                                 GL_RGB, GL_UNSIGNED_BYTE, video_rgb_data(vp));
                    fprintf(stderr, "[cattv] avatud %s (%dx%d)\n", soov, tw, th);
                    paused = 0; videod_pausis = false;
                } else fprintf(stderr, "[cattv] ei saa avada %s\n", soov);
            }
        }

        /* paus kui ei tohi mängida (idle/ootel) */
        bool tohib = catmap_should_play();
        if (vp) {
            if (tohib && videod_pausis) { paused = 0; video_set_paused(vp, false); videod_pausis = false; }
            else if (!tohib && !videod_pausis) { paused = 1; video_set_paused(vp, true); videod_pausis = true; }
        }

        /* uusim kaader tekstuuri */
        if (vp) {
            uint8_t *data;
            if (video_take_frame(vp, &data)) {
                glBindTexture(GL_TEXTURE_2D, tex);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, tw, th, GL_RGB, GL_UNSIGNED_BYTE, data);
            }
        }

        /* render */
        glViewport(0, 0, ww, wh);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        /* näita videot ainult kui mängib; muidu must ekraan */
        if (vp && tohib) {
            glUseProgram(prog);
            glBindTexture(GL_TEXTURE_2D, tex);
            glBindVertexArray(vao);
            glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, 0);
        }

        catmap_render_overlay(ww, wh);
        catmap_screen_render(win);
        SDL_GL_SwapWindow(win);

        if (!vsync_ok) {
            Uint32 el = SDL_GetTicks() - frame_start;
            if (el < 16) SDL_Delay(16 - el);
        }
    }

    catmap_render_shutdown();
    catmap_shutdown();
    if (vp) video_close(vp);
    glDeleteTextures(1, &tex);
    glDeleteBuffers(1, &ebo); glDeleteBuffers(1, &vbo);
    glDeleteVertexArrays(1, &vao);
    glDeleteProgram(prog);
    SDL_GL_DeleteContext(gl);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
