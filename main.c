#define GL_GLEXT_PROTOTYPES
#include <SDL2/SDL.h>
#include <SDL2/SDL_opengl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <sys/stat.h>
#include "mesh.h"
#include "video.h"
#include "config.h"

#define SUBDIV    32
#define HANDLE_SZ 0.03f
#define CFG_FILE  "projmap.cfg"
#define AUTOSAVE_MS 3000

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
    Uint32  last_frame;
    double  frame_ms;
    int     paused;
    int     type;   /* 0=quad, 1=circle */
    int     ni;     /* index count for this zone */
} Zone;

static Zone zones[MAX_ZONES];
static int nzones = 0, active = 0, show_handles = 1;
static int dirty = 0;
static char session_path[512];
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
            z->frame_ms = 1000.0 / video_fps(z->vp);
            z->last_frame = SDL_GetTicks();
            video_decode_frame(z->vp);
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
    config_save(CFG_FILE, sc, nzones);
    dirty = 0;
}

/* ---- main ---- */
int main(int argc, char **argv)
{
    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    int nd = SDL_GetNumVideoDisplays();
    int disp = (nd > 1) ? 1 : 0;
    SDL_Rect bounds;
    SDL_GetDisplayBounds(disp, &bounds);

    printf("projmap v3 — display %d (%dx%d)\n", disp, bounds.w, bounds.h);
    printf("Tab/1-9=zone  N=uus ristkülik  R=uus ring  M=meedia\n");
    printf("X=kustuta  S=salvesta  L=laadi  C=handles  F=fullscreen\n");
    printf("SPACE=paus  Q=exit\n");

    SDL_Window *win = SDL_CreateWindow("projmap",
        bounds.x, bounds.y, bounds.w, bounds.h,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    if (!win) { fprintf(stderr, "win: %s\n", SDL_GetError()); return 1; }
    SDL_SetWindowFullscreen(win, SDL_WINDOW_FULLSCREEN_DESKTOP);

    SDL_GLContext gl = SDL_GL_CreateContext(win);
    SDL_GL_SetSwapInterval(1);

    GLuint prog = mk_program(vert_src, frag_src);
    GLint u_mode  = glGetUniformLocation(prog, "mode");
    GLint u_color = glGetUniformLocation(prog, "color");

    GLuint hvao, hvbo;
    glGenVertexArrays(1, &hvao);
    glGenBuffers(1, &hvbo);

    /* load config or create from args */
    ZoneConf conf[MAX_ZONES];
    int nconf = 0;
    int loaded = (config_load(CFG_FILE, conf, &nconf) == 0 && nconf > 0);

    if (loaded) {
        for (int i = 0; i < nconf; i++)
            zone_add(conf[i].corners, conf[i].media, i, conf[i].type);
        printf("Laaditud %d tsooni failist %s\n", nconf, CFG_FILE);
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

    while (running) {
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
                case SDLK_l: {
                    ZoneConf lc[MAX_ZONES]; int ln = 0;
                    if (config_load(CFG_FILE, lc, &ln) == 0 && ln > 0) {
                        dragging = -1;
                        for (int i = nzones-1; i >= 0; i--) zone_remove(i);
                        for (int i = 0; i < ln; i++)
                            zone_add(lc[i].corners, lc[i].media, i, lc[i].type);
                        active = 0;
                        dirty = 1;
                        printf("Laaditud %d tsooni\n", ln);
                    }
                    } break;
                case SDLK_c: show_handles = !show_handles; break;
                case SDLK_SPACE:
                    if (nzones > 0 && zones[active].vp) {
                        zones[active].paused = !zones[active].paused;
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

        /* decode video frames */
        for (int i = 0; i < nzones; i++) {
            Zone *z = &zones[i];
            if (z->vp && !z->paused && now - z->last_frame >= (Uint32)z->frame_ms) {
                /* mitu kaadrit on maha jäänud? */
                int behind = (int)((now - z->last_frame) / z->frame_ms);
                /* jäta vahepealsed kaadrid vahele (max 8) */
                if (behind > 1) {
                    int skip = (behind > 8) ? 8 : behind - 1;
                    video_skip_frames(z->vp, skip);
                }
                if (!video_decode_frame(z->vp)) {
                    video_rewind(z->vp);
                    video_decode_frame(z->vp);
                }
                glBindTexture(GL_TEXTURE_2D, z->tex);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, z->tw, z->th,
                                GL_RGB, GL_UNSIGNED_BYTE, video_rgb_data(z->vp));
                z->last_frame = now;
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

        SDL_GL_SwapWindow(win);
    }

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
