#define GL_GLEXT_PROTOTYPES
#include <SDL2/SDL.h>
#include <SDL2/SDL_opengl.h>
#include <SDL2/SDL_syswm.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "mesh.h"
#include "video.h"
#include "config.h"
#include "catmap.h"
#include "catmap_export.h"

#define SUBDIV    32
#define HANDLE_SZ 0.03f
#define DEFAULT_CFG "projmap.cfg"
#define AUTOSAVE_MS 3000

static volatile sig_atomic_t g_stop = 0;
static volatile sig_atomic_t g_reload = 0;
static void on_signal(int s) {
    if (s == SIGUSR1) g_reload = 1;
    else g_stop = 1;
}

/* ---- shaders ---- */
static const char *vert_src =
    "#version 330 core\n"
    "layout(location=0) in vec2 aPos;\n"
    "layout(location=1) in vec2 aTex;\n"
    "out vec2 vTex;\n"
    "void main(){ gl_Position=vec4(aPos,0,1); vTex=aTex; }\n";

static const char *frag_src =
    "#version 330 core\n"
    "in vec2 vTex;\n"
    "out vec4 fc;\n"
    "uniform sampler2D tex;\n"
    "uniform int mode;\n"
    "uniform vec4 color;\n"
    "void main(){\n"
    "  if(mode==0) fc=texture(tex,vTex);\n"
    "  else fc=color;\n"
    "}\n";

/* ---- zone ---- */
typedef struct {
    Vec2    corners[4];
    char    media[512];
    GLuint  vao, vbo, ebo, tex;
    float  *verts;
    VideoPlayer *vp;
    int     tw, th;
    uint8_t *tpat;
    int     paused;
    int     type;   /* 0=quad, 1=circle */
    int     ni;     /* index count for this zone */
} Zone;

static Zone zones[MAX_ZONES];
static int nzones = 0, active = 0, show_handles = 1;
static int g_export_vaja = 0;   /* lipp: pärast SwapWindow eksport projmap-PR<N>.png/json */

/* Tava-projmap media-väljad — säilivad show-aja jooksul. Show-mode vahetab
   zones[i].media slot.mapping-iga, aga zone_tava_media[] hoiab originaali. */
static char zone_tava_media[MAX_ZONES][512] = {{0}};
static int  g_eelmine_mapping_v = -1;     /* võrdluseks, mis versiooni viimati rakendasime */
static Uint32 g_viimati_kontroll = 0;     /* throttle: kontrolli iga 500ms */
static int dirty = 0;
static char session_path[512];
static char cfg_path[512] = DEFAULT_CFG;
static Uint32 last_autosave = 0;

static const uint8_t zone_bg[][3] = {
    {10,10,50},{10,50,10},{50,10,10},{50,50,10},
    {10,50,50},{50,10,50},{30,30,30},{50,30,10},
};

/* ---- helpers ---- */
static GLuint mk_shader(GLenum t, const char *s)
{
    GLuint sh = glCreateShader(t);
    glShaderSource(sh, 1, &s, NULL);
    glCompileShader(sh);
    int ok; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) { char b[512]; glGetShaderInfoLog(sh,512,NULL,b); fprintf(stderr,"shader: %s\n",b); }
    return sh;
}

static GLuint mk_program(const char *vs, const char *fs)
{
    GLuint v = mk_shader(GL_VERTEX_SHADER, vs);
    GLuint f = mk_shader(GL_FRAGMENT_SHADER, fs);
    GLuint p = glCreateProgram();
    glAttachShader(p, v); glAttachShader(p, f); glLinkProgram(p);
    int ok; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { char b[512]; glGetProgramInfoLog(p,512,NULL,b); fprintf(stderr,"link: %s\n",b); }
    glDeleteShader(v); glDeleteShader(f);
    return p;
}

/* ── Ekraani auto-tuvastus (xrandr füüsilised koordinaadid; SDL_GetDisplayBounds
   annab HiDPI-setupil 2× vale). Läpaka-ekraan vahele, väline suurim=TV,
   väikseim=projektor. Aken ääristeta täpsele ristkülikule (väldib SDL-snäppi
   ja moodi-vahetuse Mesa-krahhi). CAT-MAP → projektor, CAT-TV → TV. ── */
/* CAT-ADMIN rolli-konf: ~/.config/cat-admin/ekraanid.cfg määrab täpselt kumb
   output on TV / projektor / töölaud. Kui määratud → AUTORITEETNE (auto-tuvastus
   ei eksi võrdsete ekraanide korral). Tühi → heuristika. */
static void loe_rolli_output(const char *roll, char *out, size_t n) {
    out[0] = 0;
    const char *key = (strcmp(roll,"tv")==0)        ? "TV_OUT="   :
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
            if (roll_match) continue;
            long a = (long)w * h;
            int vota = (strcmp(roll,"tv")==0) ? (a > bestv) : (a < bestv);
            if (vota) { bestv=a; *ox=x; *oy=y; *ow=w; *oh=h; leitud=1; }
        }
    }
    pclose(p);
    return leitud ? 0 : -1;
}
/* Peaekraani (sülearvuti) ristkülik — fallback kui rolli-ekraani (projektor) pole.
   primary võidab, muidu esimene connected. Kaasab eDP (erinevalt leia_ekraan_rect-ist). */
static int leia_primaar_rect(int *ox,int *oy,int *ow,int *oh) {
    FILE *p = popen("xrandr 2>/dev/null", "r");
    if (!p) return -1;
    char line[512]; int leitud=0, esimene=0, fx=0,fy=0,fw=0,fh=0;
    while (fgets(line, sizeof(line), p)) {
        char nm[128]; int w,h,x,y;
        if (sscanf(line, "%127s connected primary %dx%d+%d+%d", nm,&w,&h,&x,&y) == 5) {
            *ox=x; *oy=y; *ow=w; *oh=h; leitud=1; break;        /* primary võidab */
        }
        if (!esimene && sscanf(line, "%127s connected %dx%d+%d+%d", nm,&w,&h,&x,&y) == 5) {
            fx=x; fy=y; fw=w; fh=h; esimene=1;                  /* esimene connected varuks */
        }
    }
    pclose(p);
    if (!leitud && esimene) { *ox=fx; *oy=fy; *ow=fw; *oh=fh; leitud=1; }
    return leitud ? 0 : -1;
}
static void mine_ekraanile(SDL_Window *win, const char *roll) {
    int x,y,w,h;
    if (leia_ekraan_rect(roll, &x,&y,&w,&h) != 0) {
        /* Rolli-ekraani (projektor) ei leitud — fallback PEAEKRAANILE (sülearvuti).
           Mapping-režiimis peab CAT-MAP olema fullscreen ka ilma projektorita.
           Läbib sama wmctrl-fullscreen tee → HALLATAV aken (mitte 1024x768 ega
           hallatamatu FULLSCREEN_DESKTOP). */
        if (leia_primaar_rect(&x,&y,&w,&h) != 0) {
            fprintf(stderr, "[ekraan] roll=%s — ühtegi ekraani ei leitud\n", roll);
            return;
        }
        fprintf(stderr, "[ekraan] roll=%s — rolli-ekraani pole, fullscreen peaekraanil\n", roll);
    }
    SDL_SetWindowFullscreen(win, 0);
    SDL_SetWindowBordered(win, SDL_FALSE);
    SDL_SetWindowPosition(win, x, y);
    SDL_SetWindowSize(win, w, h);
    SDL_ShowWindow(win);
    SDL_RaiseWindow(win);
    /* Anna WM-le aega aken registreerida (muidu wmctrl jookseb enne map-i = race). */
    for (int i = 0; i < 4; i++) { SDL_PumpEvents(); SDL_Delay(60); }
    /* _NET_WM_STATE_FULLSCREEN → kata KOGU ekraan üle paneeli/tööriba (väldib alt-tühikut).
       EI muuda video-moodi (erinevalt SDL_WINDOW_FULLSCREEN) → pole Mesa-krahhi. */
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
        /* Haara klaviatuuri-fookus. Muidu kui aken on laiendatud projektor-ekraanil
           ja fookus jääb sülearvuti aknale, q/ESC ei jõua cat-map'ini → ei saa väljuda. */
        snprintf(cmd, sizeof(cmd), "wmctrl -i -a 0x%lx 2>/dev/null",
                 (unsigned long)wm.info.x11.window);
        system(cmd);
    }
    fprintf(stderr, "[ekraan] roll=%s → %dx%d+%d+%d (täisekraan)\n", roll, w,h,x,y);
}

static void gen_test_pattern(uint8_t *d, int w, int h, int zi)
{
    const uint8_t *bg = zone_bg[zi % 8];
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int i = (y*w+x)*3;
            int grid   = (x%64<2) || (y%64<2);
            int border = (x<2) || (x>=w-2) || (y<2) || (y>=h-2);
            int ch = (y>h/2-2 && y<h/2+2);
            int cv = (x>w/2-2 && x<w/2+2);
            if (border)      { d[i]=255; d[i+1]=255; d[i+2]=255; }
            else if (ch||cv) { d[i]=255; d[i+1]=50;  d[i+2]=50;  }
            else if (grid)   { d[i]=100; d[i+1]=100; d[i+2]=100; }
            else             { d[i]=bg[0]; d[i+1]=bg[1]; d[i+2]=bg[2]; }
        }
}

static void mouse_ndc(int mx, int my, int ww, int wh, float *nx, float *ny)
{
    *nx = (float)mx/ww * 2.0f - 1.0f;
    *ny = 1.0f - (float)my/wh * 2.0f;
}

static int find_nearest_handle(float nx, float ny, int *out_zone)
{
    float best = HANDLE_SZ * HANDLE_SZ * 9;
    int bz = -1, bh = -1;
    for (int z = 0; z < nzones; z++) {
        int nhandles = (zones[z].type == 1) ? 2 : 4;
        for (int i = 0; i < nhandles; i++) {
            float dx = nx - zones[z].corners[i].x;
            float dy = ny - zones[z].corners[i].y;
            float d2 = dx*dx + dy*dy;
            if (d2 < best) { best = d2; bz = z; bh = i; }
        }
    }
    *out_zone = bz;
    return bh;
}

/* ---- circle helpers ---- */
static float circle_radius(const Zone *z)
{
    float dx = z->corners[1].x - z->corners[0].x;
    float dy = z->corners[1].y - z->corners[0].y;
    return sqrtf(dx*dx + dy*dy);
}

/* ---- zone lifecycle ---- */
static void zone_init_gl(Zone *z)
{
    int nv, ni;
    float *verts;
    unsigned int *idx;

    if (z->type == 1) {
        nv = mesh_circle_vertex_count();
        ni = mesh_circle_index_count();
    } else {
        nv = mesh_vertex_count(SUBDIV);
        ni = mesh_index_count(SUBDIV);
    }
    verts = malloc(nv * 4 * sizeof(float));
    idx = malloc(ni * sizeof(unsigned int));
    if (!verts || !idx) {
        free(verts); free(idx);
        fprintf(stderr, "malloc fail zone_init_gl\n");
        return;
    }
    if (z->type == 1)
        mesh_generate_circle(z->corners[0], circle_radius(z), verts, idx);
    else
        mesh_generate(z->corners, SUBDIV, verts, idx);

    z->verts = verts;
    z->ni = ni;

    glGenVertexArrays(1, &z->vao);
    glGenBuffers(1, &z->vbo);
    glGenBuffers(1, &z->ebo);
    glBindVertexArray(z->vao);
    glBindBuffer(GL_ARRAY_BUFFER, z->vbo);
    glBufferData(GL_ARRAY_BUFFER, nv*4*sizeof(float), z->verts, GL_DYNAMIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, z->ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, ni*sizeof(unsigned int), idx, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)(2*sizeof(float)));
    glEnableVertexAttribArray(1);
    free(idx);

    glGenTextures(1, &z->tex);
    glBindTexture(GL_TEXTURE_2D, z->tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
}

static void zone_load_media(Zone *z, const char *path, int zi)
{
    if (z->vp) { video_close(z->vp); z->vp = NULL; }
    free(z->tpat); z->tpat = NULL;

    if (path && path[0]) {
        strncpy(z->media, path, sizeof(z->media)-1);
        z->vp = video_open(path);
        if (z->vp) {
            z->tw = video_width(z->vp);
            z->th = video_height(z->vp);
            glBindTexture(GL_TEXTURE_2D, z->tex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, z->tw, z->th, 0,
                         GL_RGB, GL_UNSIGNED_BYTE, video_rgb_data(z->vp));
            printf("Zone %d: %s (%dx%d @ %.1ffps)\n", zi+1, path, z->tw, z->th, video_fps(z->vp));
            return;
        }
        fprintf(stderr, "Zone %d: ei saa avada %s\n", zi+1, path);
    }
    z->media[0] = 0;
    z->tw = 512; z->th = 512;
    z->tpat = malloc(z->tw * z->th * 3);
    gen_test_pattern(z->tpat, z->tw, z->th, zi);
    glBindTexture(GL_TEXTURE_2D, z->tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, z->tw, z->th, 0,
                 GL_RGB, GL_UNSIGNED_BYTE, z->tpat);
}

static int zone_add(const Vec2 c[4], const char *media, int zi, int type)
{
    if (nzones >= MAX_ZONES) return active;
    Zone *z = &zones[nzones];
    memset(z, 0, sizeof(*z));
    memcpy(z->corners, c, sizeof(z->corners));
    z->type = type;
    zone_init_gl(z);
    zone_load_media(z, media, zi);
    return nzones++;
}

static void zone_destroy(Zone *z)
{
    if (z->vp) video_close(z->vp);
    free(z->tpat); free(z->verts);
    glDeleteTextures(1, &z->tex);
    glDeleteBuffers(1, &z->ebo);
    glDeleteBuffers(1, &z->vbo);
    glDeleteVertexArrays(1, &z->vao);
}

static void zone_remove(int idx)
{
    if (idx < 0 || idx >= nzones) return;
    zone_destroy(&zones[idx]);
    for (int i = idx; i < nzones-1; i++)
        zones[i] = zones[i+1];
    nzones--;
    memset(&zones[nzones], 0, sizeof(Zone));
    if (active >= nzones && nzones > 0) active = nzones - 1;
}

static void zone_update_mesh(Zone *z)
{
    if (z->type == 1) {
        int nv = mesh_circle_vertex_count();
        mesh_generate_circle(z->corners[0], circle_radius(z), z->verts, NULL);
        glBindVertexArray(z->vao);
        glBindBuffer(GL_ARRAY_BUFFER, z->vbo);
        glBufferSubData(GL_ARRAY_BUFFER, 0, nv*4*sizeof(float), z->verts);
    } else {
        int nv = mesh_vertex_count(SUBDIV);
        mesh_generate(z->corners, SUBDIV, z->verts, NULL);
        glBindVertexArray(z->vao);
        glBindBuffer(GL_ARRAY_BUFFER, z->vbo);
        glBufferSubData(GL_ARRAY_BUFFER, 0, nv*4*sizeof(float), z->verts);
    }
}

/* ---- reload tsoonid failist (L-klahv ja SIGUSR1) ---- */
static void do_reload(int *dragging_out, int *active_out)
{
    ZoneConf lc[MAX_ZONES]; int ln = 0;
    if (config_load(cfg_path, lc, &ln) == 0 && ln > 0) {
        if (dragging_out) *dragging_out = -1;
        for (int i = nzones-1; i >= 0; i--) zone_remove(i);
        for (int i = 0; i < ln; i++)
            zone_add(lc[i].corners, lc[i].media, i, lc[i].type);
        if (active_out) *active_out = 0;
        dirty = 1;
        printf("Laaditud %d tsooni failist %s\n", ln, cfg_path);
    }
}

/* ---- auto-save ---- */
static void do_autosave(void)
{
    if (nzones == 0) return;
    ZoneConf sc[MAX_ZONES];
    for (int i = 0; i < nzones; i++) {
        memcpy(sc[i].corners, zones[i].corners, sizeof(sc[i].corners));
        strncpy(sc[i].media, zones[i].media, 511);
        sc[i].type = zones[i].type;
    }
    config_save(session_path, sc, nzones);
    config_save(cfg_path, sc, nzones);
    dirty = 0;
    /* Säilita tava-media iga salvestamisel — show-mode võib zones[i].media üle kirjutada */
    for (int i = 0; i < nzones; i++) {
        strncpy(zone_tava_media[i], zones[i].media, sizeof(zone_tava_media[i]) - 1);
    }
    /* Boss-i nõue: raami iga muudatus = AUTO-eksport ALATI (ka tava-režiimis),
       et catsim/admin peegeldaks jooksvat kalibratsiooni — mis päriselt jookseb. */
    g_export_vaja = 1;
}

/* Eksport admin paneeli mapping-modali jaoks (~/Videod/CATMAP/projmap-PR<N>.png|json).
   Tuleb kutsuda PÄRAST SDL_GL_SwapWindow — glReadPixels nõuab front-bufferit. */
static void eksporda_projmap(int win_w, int win_h)
{
    int pr = catmap_diag_pr_nr();
    if (pr < 1 || pr > 7) return;   /* pole show-režiimis (PR1..7, della+dellb) */
    TsoonInfo info[MAX_ZONES];
    for (int i = 0; i < nzones; i++) {
        info[i].id = i;
        info[i].type = zones[i].type;
        memcpy(info[i].corners, zones[i].corners, sizeof(info[i].corners));
        info[i].media = zones[i].media[0] ? zones[i].media : NULL;
    }
    catmap_export_projmap(pr, win_w, win_h, info, nzones);
}

/* ---- main ---- */
int main(int argc, char **argv)
{
    /* parse --config <path>; mitte-lipud jäävad meediafailide argumentideks */
    int media_argc = 1;
    char *media_argv[64];
    media_argv[0] = argv[0];
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--config") == 0 && i+1 < argc) {
            strncpy(cfg_path, argv[++i], sizeof(cfg_path)-1);
            cfg_path[sizeof(cfg_path)-1] = 0;
        } else if (media_argc < 64) {
            media_argv[media_argc++] = argv[i];
        }
    }
    argc = media_argc;
    argv = media_argv;

    signal(SIGINT,  on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGUSR1, on_signal);

    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    printf("projmap v3 — CAT-MAP → projektor (auto-tuvastus)\n");
    printf("Tab/1-9=zone  N=uus ristkülik  R=uus ring  M=meedia\n");
    printf("X=kustuta  S=salvesta  L=laadi  C=handles  F=fullscreen\n");
    printf("SPACE=paus  Q=exit\n");

    SDL_Window *win = SDL_CreateWindow("projmap", 0, 0, 1024, 768, SDL_WINDOW_OPENGL);
    if (!win) { fprintf(stderr, "win: %s\n", SDL_GetError()); return 1; }
    mine_ekraanile(win, "projektor");             /* CAT-MAP → projektor (auto-tuvastus) */
    SDL_RaiseWindow(win);

    SDL_GLContext gl = SDL_GL_CreateContext(win);
    int vsync_ok = (SDL_GL_SetSwapInterval(1) == 0);

    GLuint prog = mk_program(vert_src, frag_src);
    GLint u_mode  = glGetUniformLocation(prog, "mode");
    GLint u_color = glGetUniformLocation(prog, "color");

    GLuint hvao, hvbo;
    glGenVertexArrays(1, &hvao);
    glGenBuffers(1, &hvbo);

    /* load config or create from args */
    ZoneConf conf[MAX_ZONES];
    int nconf = 0;
    int loaded = (config_load(cfg_path, conf, &nconf) == 0 && nconf > 0);

    if (loaded) {
        for (int i = 0; i < nconf; i++) {
            zone_add(conf[i].corners, conf[i].media, i, conf[i].type);
            /* Säilita tava-media (show-mode võib hiljem zones[i].media üle kirjutada) */
            strncpy(zone_tava_media[i], conf[i].media, sizeof(zone_tava_media[i]) - 1);
        }
        printf("Laaditud %d tsooni failist %s\n", nconf, cfg_path);
    } else if (argc > 1) {
        int n = argc - 1;
        for (int i = 0; i < n && i < MAX_ZONES; i++) {
            float x0 = -0.95f + i*(1.9f/n);
            float x1 = -0.95f + (i+1)*(1.9f/n);
            Vec2 c[4] = {{x0,0.95f},{x1,0.95f},{x1,-0.95f},{x0,-0.95f}};
            zone_add(c, argv[i+1], i, 0);
        }
    } else {
        Vec2 c[4] = {{-0.95f,0.95f},{0.95f,0.95f},{0.95f,-0.95f},{-0.95f,-0.95f}};
        zone_add(c, NULL, 0, 0);
    }

    /* session auto-save setup */
    {
        const char *home = getenv("HOME");
        if (!home) home = "/tmp";
        char dir[512];
        snprintf(dir, sizeof(dir), "%s/Dokumendid/portiaz_projektsioonid", home);
        mkdir(dir, 0755);

        time_t t = time(NULL);
        struct tm *tm = localtime(&t);
        snprintf(session_path, sizeof(session_path),
                 "%s/%04d-%02d-%02d_%02d-%02d-%02d.cfg", dir,
                 tm->tm_year+1900, tm->tm_mon+1, tm->tm_mday,
                 tm->tm_hour, tm->tm_min, tm->tm_sec);
        printf("Seanss: %s\n", session_path);

        /* initial save */
        do_autosave();
    }

    int ww, wh;
    SDL_GetWindowSize(win, &ww, &wh);
    int dragging = -1, running = 1;
    int ctrl_drag = 0;        /* Ctrl+hiir liigutab kogu elementi */
    float drag_ox, drag_oy;   /* eelmine hiire positsioon ctrl-drag jaoks */

    /* Duplikeeri stderr logi-faili et SSH-ist saab kontrollida (/tmp/catmap.log) */
    {
        FILE *lf = freopen("/tmp/catmap.log", "a", stderr);
        if (lf) setvbuf(lf, NULL, _IOLBF, 0);   /* line-buffered */
        fprintf(stderr, "\n===== CAT-MAP käivitus %ld =====\n", (long)time(NULL));
    }

    /* CAT-MAP show-controller init (polling thread + olekumasin) */
    if (catmap_init() != 0) {
        fprintf(stderr, "[catmap] init ebaõnnestus — projmap jätkab tavapärasena\n");
    }
    /* Algkäivitumisel kui konfi olemas (peaarvuti.cfg) → eksport projmap kohe */
    if (catmap_state() != CM_OOTAB_PEAARVUTIT) g_export_vaja = 1;
    if (catmap_render_init() != 0) {
        fprintf(stderr, "[catmap] render init ebaõnnestus — overlay ei tööta\n");
    }
    /* Aknal — paigalda valitud ekraan-le (konfi järgi v vaikimisi 0) */
    mine_ekraanile(win, "projektor");             /* auto-tuvastus ülim: projektor */
    SDL_GetWindowSize(win, &ww, &wh);
    bool catmap_videod_pausis = false;  /* meta-olek videote ON/OFF jälgimiseks */

    while (running && !g_stop) {
        Uint32 frame_start = SDL_GetTicks();
        if (g_reload) { do_reload(&dragging, &active); g_reload = 0; }
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_QUIT: running = 0; break;
            case SDL_WINDOWEVENT:
                if (ev.window.event == SDL_WINDOWEVENT_RESIZED ||
                    ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED)
                    SDL_GetWindowSize(win, &ww, &wh);
                break;
            case SDL_KEYDOWN:
                switch (ev.key.keysym.sym) {
                case SDLK_q: case SDLK_ESCAPE: running = 0; break;
                case SDLK_TAB:
                    if (nzones > 0) {
                        active = (active+1) % nzones;
                        printf("Tsoon %d/%d %s%s\n", active+1, nzones,
                               zones[active].type == 1 ? "(ring) " : "",
                               zones[active].media[0] ? zones[active].media : "(test)");
                    }
                    break;
                case SDLK_n: {
                    float off = nzones * 0.08f;
                    Vec2 c[4] = {
                        {-0.3f+off, 0.3f-off}, { 0.3f+off, 0.3f-off},
                        { 0.3f+off,-0.3f-off}, {-0.3f+off,-0.3f-off}
                    };
                    active = zone_add(c, NULL, nzones, 0);
                    dirty = 1;
                    printf("Uus ristkülik %d/%d\n", active+1, nzones);
                    } break;
                case SDLK_r: {
                    float off = nzones * 0.08f;
                    Vec2 c[4] = {
                        {0.0f+off, 0.0f-off},   /* center */
                        {0.3f+off, 0.0f-off},   /* edge point (radius) */
                        {0, 0}, {0, 0}
                    };
                    active = zone_add(c, NULL, nzones, 1);
                    dirty = 1;
                    printf("Uus ring %d/%d\n", active+1, nzones);
                    } break;
                case SDLK_m:
                    if (nzones > 0) {
                        FILE *p = popen("zenity --file-selection --title='Vali meedia' "
                                        "--file-filter='Meedia|*.mp4 *.mkv *.avi *.webm *.mov *.gif *.jpg *.jpeg *.png *.bmp *.tiff *.webp' "
                                        "2>/dev/null", "r");
                        if (p) {
                            char path[512] = {0};
                            if (fgets(path, sizeof(path), p))  {
                                path[strcspn(path, "\n")] = 0;
                                if (path[0]) {
                                    zone_load_media(&zones[active], path, active);
                                    dirty = 1;
                                }
                            }
                            pclose(p);
                        }
                    }
                    break;
                case SDLK_x: case SDLK_DELETE:
                    if (nzones > 0) {
                        dragging = -1;
                        printf("Kustutatud tsoon %d\n", active+1);
                        zone_remove(active);
                        dirty = 1;
                        if (nzones > 0)
                            printf("Aktiivne: tsoon %d/%d\n", active+1, nzones);
                    }
                    break;
                case SDLK_s: {
                    do_autosave();
                    printf("Salvestatud %d tsooni\n", nzones);
                    } break;
                case SDLK_l: do_reload(&dragging, &active); break;
                case SDLK_a: {
                    /* CAT-MAP: ava SDL-sisene Tailscale peer-overlay. */
                    int ret = catmap_overlay_show(win);
                    catmap_reload_peaarvuti();
                    printf("[catmap] overlay tagastas %d, olek=%d\n", ret, catmap_state());
                    /* A-klahv = show aktiveerub → eksport projmap + push kõikidele admin paneelidele */
                    if (catmap_state() != CM_OOTAB_PEAARVUTIT) g_export_vaja = 1;
                    } break;
                case SDLK_d: {
                    /* D põhivaates = deaktiveeri sünk → tagasi tavamapingusse.
                       (Enne töötas D AINULT overlay sees → kasutajale "ei toimi".) */
                    const char *hd = getenv("HOME");
                    if (hd) { char pf[512]; snprintf(pf, sizeof(pf),
                             "%s/.config/cat-map/peaarvuti.cfg", hd); unlink(pf); }
                    catmap_deaktiveeri();
                    printf("[catmap] D — sünk deaktiveeritud, tavamaping käivitub\n");
                    } break;
                case SDLK_h:
                    /* Manuaal: lipuga toggle */
                    catmap_manual_toggle();
                    break;
                case SDLK_e:
                    /* Ekraani-valija: lipuga toggle */
                    catmap_screen_toggle();
                    break;
                case SDLK_t:
                    /* Ekraani-valija sees: vaheta tüüpi (töölaud ↔ projektor) */
                    if (catmap_screen_naha()) catmap_screen_toggle_tyyp();
                    break;
                case SDLK_RETURN:
                case SDLK_KP_ENTER:
                    if (catmap_screen_naha()) {
                        int uus = catmap_screen_aktiveeri(win);
                        if (uus >= 0) {
                            SDL_GetWindowSize(win, &ww, &wh);
                            printf("[screen] aktiveeritud ekraan %d (%dx%d)\n", uus, ww, wh);
                        }
                    }
                    break;
                case SDLK_UP:
                    if (catmap_screen_naha()) catmap_screen_keri(-1);
                    else if (catmap_manual_naha()) catmap_manual_keri(-1);
                    break;
                case SDLK_DOWN:
                    if (catmap_screen_naha()) catmap_screen_keri(+1);
                    else if (catmap_manual_naha()) catmap_manual_keri(+1);
                    break;
                case SDLK_PAGEUP:
                    if (catmap_manual_naha()) catmap_manual_keri(-10);
                    break;
                case SDLK_PAGEDOWN:
                    if (catmap_manual_naha()) catmap_manual_keri(+10);
                    break;
                case SDLK_HOME:
                    if (catmap_manual_naha()) catmap_manual_keri(-9999);
                    break;
                case SDLK_END:
                    if (catmap_manual_naha()) catmap_manual_keri(+9999);
                    break;
                case SDLK_c: show_handles = !show_handles; break;
                case SDLK_SPACE:
                    if (nzones > 0 && zones[active].vp) {
                        zones[active].paused = !zones[active].paused;
                        video_set_paused(zones[active].vp, zones[active].paused);
                        printf("Tsoon %d: %s\n", active+1,
                               zones[active].paused ? "paus" : "play");
                    }
                    break;
                case SDLK_f: {
                    Uint32 fl = SDL_GetWindowFlags(win);
                    if (fl & SDL_WINDOW_FULLSCREEN_DESKTOP) {
                        SDL_SetWindowFullscreen(win, 0);
                        SDL_SetWindowSize(win, 800, 600);
                        SDL_SetWindowPosition(win,
                            SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
                    } else {
                        SDL_SetWindowFullscreen(win, SDL_WINDOW_FULLSCREEN_DESKTOP);
                    }
                    SDL_GetWindowSize(win, &ww, &wh);
                    } break;
                default:
                    if (ev.key.keysym.sym >= SDLK_1 && ev.key.keysym.sym <= SDLK_9) {
                        int zi = ev.key.keysym.sym - SDLK_1;
                        if (zi < nzones) {
                            active = zi;
                            printf("Tsoon %d/%d %s%s\n", active+1, nzones,
                                   zones[active].type == 1 ? "(ring) " : "",
                                   zones[active].media[0] ? zones[active].media : "(test)");
                        }
                    }
                    break;
                }
                break;
            case SDL_MOUSEBUTTONDOWN:
                if (ev.button.button == SDL_BUTTON_LEFT && show_handles) {
                    float nx, ny;
                    mouse_ndc(ev.button.x, ev.button.y, ww, wh, &nx, &ny);
                    if (SDL_GetModState() & KMOD_CTRL && active < nzones) {
                        /* Ctrl+klikk = liiguta kogu aktiivset elementi */
                        ctrl_drag = 1;
                        drag_ox = nx;
                        drag_oy = ny;
                    } else {
                        ctrl_drag = 0;
                        int hit_zone = -1;
                        dragging = find_nearest_handle(nx, ny, &hit_zone);
                        if (hit_zone >= 0) active = hit_zone;
                    }
                }
                break;
            case SDL_MOUSEBUTTONUP:
                dragging = -1;
                ctrl_drag = 0;
                break;
            case SDL_MOUSEWHEEL:
                if (catmap_manual_naha()) {
                    catmap_manual_keri(-ev.wheel.y * 3);
                }
                break;
            case SDL_MOUSEMOTION:
                if (ctrl_drag && active < nzones) {
                    /* Ctrl+drag: liiguta kõik nurgad korraga */
                    float nx, ny;
                    mouse_ndc(ev.motion.x, ev.motion.y, ww, wh, &nx, &ny);
                    float dx = nx - drag_ox;
                    float dy = ny - drag_oy;
                    Zone *z = &zones[active];
                    int nhandles = (z->type == 1) ? 2 : 4;
                    for (int i = 0; i < nhandles; i++) {
                        z->corners[i].x += dx;
                        z->corners[i].y += dy;
                    }
                    zone_update_mesh(z);
                    dirty = 1;
                    drag_ox = nx;
                    drag_oy = ny;
                } else if (dragging >= 0 && active < nzones) {
                    float nx, ny;
                    mouse_ndc(ev.motion.x, ev.motion.y, ww, wh, &nx, &ny);
                    Zone *z = &zones[active];
                    if (z->type == 1 && dragging == 0) {
                        /* circle: drag center, move edge point too */
                        float dx = nx - z->corners[0].x;
                        float dy = ny - z->corners[0].y;
                        z->corners[0].x = nx;
                        z->corners[0].y = ny;
                        z->corners[1].x += dx;
                        z->corners[1].y += dy;
                    } else {
                        z->corners[dragging].x = nx;
                        z->corners[dragging].y = ny;
                    }
                    zone_update_mesh(z);
                    dirty = 1;
                }
                break;
            }
        }

        Uint32 now = SDL_GetTicks();

        /* auto-save */
        if (dirty && now - last_autosave > AUTOSAVE_MS) {
            do_autosave();
            last_autosave = now;
        }

        /* CAT-MAP show-mapping → tsoonide videod runtime-il.
           Iga 500ms VÕI mapping-versiooni muutuse järel: võrdle zones[i].media uue soovituga.
           - Show-mode + mapping[i] olemas → kasuta WEBM-i URL-i
           - Muidu (tava-mode v mapping puudub) → kasuta zone_tava_media[i] (projmap.cfg)
           Reload AINULT kui erinev (muidu video katkestaks pause-resume). */
        int v_uus = catmap_mapping_versioon();
        if (v_uus != g_eelmine_mapping_v || now - g_viimati_kontroll > 500) {
            g_viimati_kontroll = now;
            g_eelmine_mapping_v = v_uus;
            /* Dünaamiline ala-number (host-match) muutus → re-eksport ÕIGE PR-numbriga
               (admin loeb projmap-PR<N>; varem cfg PR= eksportis vale numbriga). */
            { static int viimane_pr = -1; int p = catmap_diag_pr_nr();
              if (p >= 1 && p != viimane_pr && catmap_state() != CM_OOTAB_PEAARVUTIT) {
                  viimane_pr = p; g_export_vaja = 1; } }
            catmap_state_t cs = catmap_state();
            for (int i = 0; i < nzones; i++) {
                const char *show_url = catmap_zone_url(i);
                const char *soov;
                if (show_url) {
                    /* show-režiimis + span aktiivne → mängi show-mapping video */
                    soov = show_url;
                } else if (cs == CM_OOTAB_PEAARVUTIT) {
                    /* TAVA-režiim (A pole vajutatud) → projmap.cfg media */
                    soov = zone_tava_media[i];
                } else {
                    /* Show-režiim aga span pole hetkel aktiivne — JÄTA praegune!
                       Should_play() returnib false → must rüü, video pausis.
                       Iga 5-15s close+open oleks liiga aeglane (FFmpeg). */
                    soov = NULL;
                }
                if (soov && soov[0] && strcmp(zones[i].media, soov) != 0) {
                    fprintf(stderr, "[main] zone%d media vahetus: '%s' -> '%s' (state=%d)\n",
                            i, zones[i].media, soov, (int)cs);
                    zone_load_media(&zones[i], soov, i);
                }
            }
        }

        /* CAT-MAP: kontrolli kas videod tohivad mängida — kui ei, paus kõik. */
        bool tohib = catmap_should_play();
        if (tohib && catmap_videod_pausis) {
            for (int i = 0; i < nzones; i++)
                if (zones[i].vp) { zones[i].paused = false; video_set_paused(zones[i].vp, false); }
            catmap_videod_pausis = false;
        } else if (!tohib && !catmap_videod_pausis) {
            for (int i = 0; i < nzones; i++)
                if (zones[i].vp) { zones[i].paused = true; video_set_paused(zones[i].vp, true); }
            catmap_videod_pausis = true;
        }

        /* lae uusim kaader (kui producer-lõim on valmis saanud) */
        for (int i = 0; i < nzones; i++) {
            Zone *z = &zones[i];
            if (!z->vp) continue;
            uint8_t *data;
            if (video_take_frame(z->vp, &data)) {
                glBindTexture(GL_TEXTURE_2D, z->tex);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, z->tw, z->th,
                                GL_RGB, GL_UNSIGNED_BYTE, data);
            }
        }

        /* render */
        glViewport(0, 0, ww, wh);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glUseProgram(prog);

        for (int i = 0; i < nzones; i++) {
            glUniform1i(u_mode, 0);
            glBindTexture(GL_TEXTURE_2D, zones[i].tex);
            glBindVertexArray(zones[i].vao);
            glDrawElements(GL_TRIANGLES, zones[i].ni, GL_UNSIGNED_INT, 0);
        }

        /* overlays */
        if (show_handles && nzones > 0) {
            glUniform1i(u_mode, 1);

            for (int z = 0; z < nzones; z++) {
                glUniform4f(u_color,
                    z==active ? 0.0f : 0.4f,
                    z==active ? 1.0f : 0.4f,
                    z==active ? 0.3f : 0.4f, 1.0f);

                glBindVertexArray(hvao);
                glBindBuffer(GL_ARRAY_BUFFER, hvbo);
                glLineWidth(z==active ? 2.0f : 1.0f);

                if (zones[z].type == 1) {
                    /* circle outline */
                    float cx = zones[z].corners[0].x;
                    float cy = zones[z].corners[0].y;
                    float r = circle_radius(&zones[z]);
                    float cv[CIRCLE_SEGS * 4];
                    for (int i = 0; i < CIRCLE_SEGS; i++) {
                        float a = (float)i / CIRCLE_SEGS * 2.0f * (float)M_PI;
                        cv[i*4+0] = cx + r * cosf(a);
                        cv[i*4+1] = cy + r * sinf(a);
                        cv[i*4+2] = 0; cv[i*4+3] = 0;
                    }
                    glBufferData(GL_ARRAY_BUFFER, sizeof(cv), cv, GL_DYNAMIC_DRAW);
                    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)0);
                    glEnableVertexAttribArray(0);
                    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)(2*sizeof(float)));
                    glEnableVertexAttribArray(1);
                    glDrawArrays(GL_LINE_LOOP, 0, CIRCLE_SEGS);
                } else {
                    /* quad outline */
                    float bv[16];
                    for (int j = 0; j < 4; j++) {
                        bv[j*4]   = zones[z].corners[j].x;
                        bv[j*4+1] = zones[z].corners[j].y;
                        bv[j*4+2] = 0; bv[j*4+3] = 0;
                    }
                    glBufferData(GL_ARRAY_BUFFER, sizeof(bv), bv, GL_DYNAMIC_DRAW);
                    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)0);
                    glEnableVertexAttribArray(0);
                    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)(2*sizeof(float)));
                    glEnableVertexAttribArray(1);
                    glDrawArrays(GL_LINE_LOOP, 0, 4);
                }

                /* handles */
                if (z == active) {
                    float hs = HANDLE_SZ;
                    int nhandles = (zones[z].type == 1) ? 2 : 4;
                    for (int i = 0; i < nhandles; i++) {
                        float hx = zones[z].corners[i].x;
                        float hy = zones[z].corners[i].y;
                        glUniform4f(u_color,
                            1.0f, i==dragging ? 0.3f : 1.0f,
                            i==dragging ? 0.3f : 1.0f, 1.0f);
                        float hv[] = {
                            hx-hs,hy-hs,0,0, hx+hs,hy-hs,0,0, hx+hs,hy+hs,0,0,
                            hx-hs,hy-hs,0,0, hx+hs,hy+hs,0,0, hx-hs,hy+hs,0,0,
                        };
                        glBufferData(GL_ARRAY_BUFFER, sizeof(hv), hv, GL_DYNAMIC_DRAW);
                        glDrawArrays(GL_TRIANGLES, 0, 6);
                    }
                }
            }
        }

        /* CAT-MAP overlay (SDL_ttf + GL): „Signaali ootel...!" / countdown number. */
        catmap_render_overlay(ww, wh);
        catmap_manual_render(win);
        catmap_screen_render(win);

        SDL_GL_SwapWindow(win);

        /* Eksport admin mapping-modali jaoks (pärast Swap — front-buffer värske) */
        if (g_export_vaja) {
            eksporda_projmap(ww, wh);
            g_export_vaja = 0;
        }

        /* fallback frame cap kui VSync ei ole saadaval (nt offscreen) — hoiab CPU madalal */
        if (!vsync_ok) {
            Uint32 elapsed = SDL_GetTicks() - frame_start;
            if (elapsed < 16) SDL_Delay(16 - elapsed);
        }
    }

    catmap_render_shutdown();
    catmap_shutdown();

    /* save on exit */
    if (dirty) do_autosave();

    for (int i = 0; i < nzones; i++) zone_destroy(&zones[i]);
    glDeleteBuffers(1, &hvbo);
    glDeleteVertexArrays(1, &hvao);
    glDeleteProgram(prog);
    SDL_GL_DeleteContext(gl);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
