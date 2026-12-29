// Window switcher in slanted slices for Hyprland. Look and motion come from magellan-slices.
// Pictures of windows live in graphics memory only and vanish with the process.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <gbm.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <fontconfig/fontconfig.h>
#include <wayland-client.h>
#include <wayland-egl.h>
#include <xkbcommon/xkbcommon.h>
#include "cursor-shape.h"
#include "dmabuf.h"
#include "export.h"
#include "inhibit.h"
#include "layer-shell.h"

// Look, in pixels at 1080p; same numbers as the wallpaper slices.
#define NARROW 205.0f
#define TALL 428.0f
#define SHORT 415.0f
#define GAP 10.0f
#define SLANT 0.32f
#define CENTER 0.51f
#define SPRING 21.0
#define WMIN 300.0f      // open slice: at least this wide ...
#define WMAX 727.0f      // ... and at most this (45% of the screen, lean included)
#define HOLD 0.12        // a shorter tap switches without showing anything
#define MAXW 64
#define SLOTS 3

typedef struct { uint64_t addr; char cls[64], title[256], ws[24], shown[256]; int hist, w, h; bool gone, noshare, seen; float life, wide, iw, ih; GLuint tex, ttex, icon; int tw, th, ttw, tth, cap; bool iconasked; double since, capat; } Win;
static Win win_[MAXW]; static int nw; static const char *only;
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float lerp(float a, float b, float t) { return a + (b - a) * t; }
static void die(const char *m) { fprintf(stderr, "magellan-windows: %s\n", m); exit(1); }

// ---------- Hyprland ----------
static int hsock(const char *name) {
    const char *rt = getenv("XDG_RUNTIME_DIR"), *sg = getenv("HYPRLAND_INSTANCE_SIGNATURE"); struct sockaddr_un a = {.sun_family = AF_UNIX};
    if (!rt || !sg || snprintf(a.sun_path, sizeof a.sun_path, "%s/hypr/%s/%s", rt, sg, name) >= (int)sizeof a.sun_path) return -1;
    int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0); if (connect(s, (void *)&a, sizeof a)) { close(s); return -1; } return s;
}
static char *hypr(const char *cmd) {
    static char *b; static size_t cap; int s = hsock(".socket.sock"); size_t n = 0; ssize_t r; if (s < 0) return NULL;
    struct timeval tv = {0, 400000}; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    if (write(s, cmd, strlen(cmd)) > 0) for (;;) { if (cap - n < 4096) b = realloc(b, cap = cap ? cap * 2 : 65536); r = read(s, b + n, cap - n - 1); if (r <= 0) break; n += r; }
    close(s); if (b) b[n] = 0; return n ? b : NULL;
}
static void unquote(const char *s, char *o, size_t cap) {         // JSON string starting at the opening quote
    size_t n = 0; if (*s == '"') s++;
    while (*s && *s != '"' && n < cap - 1) { char c = *s++; if (c == '\\' && *s) { c = *s++; if (c == 'u') { for (int i = 0; i < 4 && *s; i++) s++; c = ' '; } else if (c == 'n' || c == 't' || c == 'r') c = ' '; } o[n++] = c; }
    while (n && (o[n - 1] & 0xc0) == 0x80 && n == cap - 1) n--;
    o[n] = 0;
}
static uint64_t active_addr(void) { char *s = hypr("j/activewindow"), *a = s ? strstr(s, "\"address\": \"0x") : NULL; return a ? strtoull(a + 12, NULL, 16) : 0; }
static int byhist(const void *a, const void *b) { return ((Win *)a)->hist - ((Win *)b)->hist; }
static bool load_windows(void) {                 // true when something changed; vanished windows are marked and fold away
    char *s = hypr("j/clients"); if (!s) return false;
    static Win got[MAXW]; int n = 0; Win c; static int loads; bool in = false, hidden = false, mapped = true, special = false, wsp = false, change = false;
    for (char *l = s, *e; l && *l; l = e ? e + 1 : NULL) {
        e = strchr(l, '\n'); char *k = l; while (*k == ' ') k++;
        if (!strncmp(k, "\"address\"", 9)) { memset(&c, 0, sizeof c); c.addr = strtoull(k + 12, NULL, 16); in = true; hidden = special = wsp = false; mapped = true; }
        if (!in) continue;
        if (!strncmp(k, "\"mapped\": ", 10)) mapped = k[10] == 't'; else if (!strncmp(k, "\"hidden\": ", 10)) hidden = k[10] == 't';
        else if (!strncmp(k, "\"size\": ", 8)) sscanf(k + 8, "[%d, %d", &c.w, &c.h);
        else if (!strncmp(k, "\"workspace\"", 11)) wsp = true; else if (wsp && !strncmp(k, "\"name\": ", 8)) { unquote(k + 8, c.ws, sizeof c.ws); special = !strncmp(c.ws, "special", 7); wsp = false; }
        else if (!strncmp(k, "\"class\": ", 9)) unquote(k + 9, c.cls, sizeof c.cls); else if (!strncmp(k, "\"title\": ", 9)) unquote(k + 9, c.title, sizeof c.title);
        else if (!strncmp(k, "\"focusHistoryID\": ", 18)) { c.hist = atoi(k + 18); }
        else if (*k == '}' && k - l <= 4 && k - l == 0) { in = false; if (mapped && !hidden && !special && c.addr && n < MAXW && (!only || !strncmp(c.cls, only, strlen(only)))) got[n++] = c; }
    }
    qsort(got, n, sizeof *got, byhist); for (int i = 0; i < nw; i++) win_[i].seen = false;
    for (int j = 0; j < n; j++) {
        Win *w = NULL; for (int i = 0; i < nw; i++) if (win_[i].addr == got[j].addr && !win_[i].gone) w = &win_[i];
        if (w) { w->seen = true; if (strcmp(w->title, got[j].title) || strcmp(w->ws, got[j].ws)) { strcpy(w->title, got[j].title); strcpy(w->ws, got[j].ws); change = true; } continue; }
        if (nw == MAXW) continue;
        win_[nw] = got[j]; win_[nw].seen = true; win_[nw].life = loads ? 0 : 1; if (loads) change = true; if (!win_[nw].title[0]) strcpy(win_[nw].title, win_[nw].cls);
        char q[80]; snprintf(q, sizeof q, "getprop address:0x%lx no_screen_share", (unsigned long)got[j].addr); char *r = hypr(q); win_[nw].noshare = r && !strncmp(r, "true", 4); nw++;
    }
    for (int i = 0; i < nw; i++) if (!win_[i].seen && !win_[i].gone) { win_[i].gone = true; change = true; }
    loads++; return change;
}
// Changing workspace makes Hyprland focus a neighbour for an instant, which would then pass for the previous window.
// So the last switch is remembered (three window numbers, in the runtime folder) and used as long as nothing else was focused since.
static char lastfile[420];
static void remember(uint64_t to, uint64_t from) {
    char *s = hypr("j/clients"); uint64_t a = 0, second = 0; if (!s || !from || to == from) return;
    for (char *l = s; (l = strchr(l, '\n')); l++) { char *k = l + 1; while (*k == ' ') k++; if (!strncmp(k, "\"address\"", 9)) a = strtoull(k + 12, NULL, 16); else if (!strncmp(k, "\"focusHistoryID\": 1,", 20)) second = a; }
    FILE *f = fopen(lastfile, "w"); if (f) { fprintf(f, "%lx %lx %lx\n", (unsigned long)to, (unsigned long)from, (unsigned long)second); fclose(f); }
}
static void repair_order(void) {
    unsigned long to, from, second; FILE *f = fopen(lastfile, "r"); if (!f) return; int n = fscanf(f, "%lx %lx %lx", &to, &from, &second); fclose(f);
    if (n != 3 || nw < 3 || win_[0].addr != to || win_[1].addr != second || second == from) return;
    for (int i = 2; i < nw; i++) if (win_[i].addr == from) { Win w = win_[i]; memmove(&win_[2], &win_[1], (i - 1) * sizeof w); win_[1] = w; return; }
}
static void shape_win(Win *w) {                  // how wide it opens and how large its picture is, at 1080p
    float A = w->w > 0 && w->h > 0 ? (float)w->w / w->h : 1.6f, lean = SLANT * TALL; w->wide = clampf(A * TALL - lean, WMIN, WMAX); float bw = w->wide + lean;
    w->ih = fmaxf(TALL, bw / A); w->iw = w->ih * A;
}

// ---------- text ----------
static FT_Library ft; static FT_Face faces[8]; static int nfaces; static char facefile[8][512];
static FT_Face open_font(FcPattern *p) {
    FcConfigSubstitute(NULL, p, FcMatchPattern); FcDefaultSubstitute(p); FcResult r; FcPattern *m = FcFontMatch(NULL, p, &r); FcPatternDestroy(p); FcChar8 *f; int idx = 0; FT_Face face = NULL;
    if (m && FcPatternGetString(m, FC_FILE, 0, &f) == FcResultMatch) {
        FcPatternGetInteger(m, FC_INDEX, 0, &idx); for (int i = 0; i < nfaces && !face; i++) if (!strcmp(facefile[i], (char *)f)) face = faces[i];
        if (!face && nfaces < 8 && !FT_New_Face(ft, (char *)f, idx & 0xffff, &face)) { snprintf(facefile[nfaces], 512, "%s", f); faces[nfaces++] = face; }
    }
    if (m) FcPatternDestroy(m);
    return face;
}
static FT_Face face_for(uint32_t ch) {
    if (!nfaces) open_font(FcPatternBuild(NULL, FC_FAMILY, FcTypeString, "Valley Sans", NULL));       // the color pill's font
    for (int i = 0; i < nfaces; i++) if (FT_Get_Char_Index(faces[i], ch)) return faces[i];
    if (nfaces >= 8) return NULL;
    FcCharSet *cs = FcCharSetCreate(); FcCharSetAddChar(cs, ch); FcPattern *p = FcPatternBuild(NULL, FC_FAMILY, FcTypeString, "sans", FC_SCALABLE, FcTypeBool, FcTrue, NULL); FcPatternAddCharSet(p, FC_CHARSET, cs); FcCharSetDestroy(cs);
    FT_Face f = open_font(p); return f && FT_Get_Char_Index(f, ch) ? f : NULL;
}
static uint32_t utf8(const char **s) { const unsigned char *p = (const unsigned char *)*s; uint32_t c = *p++; int n = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0; if (n) c &= 0x3f >> n; while (n-- && (*p & 0xc0) == 0x80) c = c << 6 | (*p++ & 0x3f); *s = (const char *)p; return c; }
typedef struct { uint32_t cp, mask, cluster, v1, v2; } hb_glyph_info_t; typedef struct { int32_t xa, ya, xo, yo; uint32_t v; } hb_glyph_position_t;
void *hb_buffer_create(void); void hb_buffer_destroy(void *); void hb_buffer_add_utf8(void *, const char *, int, unsigned, int); void hb_buffer_guess_segment_properties(void *); hb_glyph_info_t *hb_buffer_get_glyph_infos(void *, unsigned *); hb_glyph_position_t *hb_buffer_get_glyph_positions(void *, unsigned *);
void *hb_ft_font_create_referenced(FT_Face); void hb_ft_font_set_load_flags(void *, int); void hb_font_destroy(void *); void hb_shape(void *, void *, const void *, unsigned);
typedef struct { FT_Face f; uint32_t g; float x, y; } Glyph;
static int shape(const char *s, float size, Glyph *out, int max, float *w) {
    int n = 0; float x = 0;
    while (*s) {
        const char *a = s, *e; FT_Face f = NULL;
        while (*s) { e = s; uint32_t c = utf8(&e); if (c < 32) c = ' '; bool join = (c >= 0x200c && c <= 0x200d) || (c >= 0x300 && c < 0x370) || (c >= 0xfe00 && c <= 0xfe0f); FT_Face k = join && f ? f : f && c > 127 && FT_Get_Char_Index(f, c) ? f : face_for(c); if (f && k && k != f) break; if (!f) f = k; s = e; }
        if (!f) continue;
        FT_Set_Char_Size(f, 0, size * 64, 72, 72); void *b = hb_buffer_create(), *h = hb_ft_font_create_referenced(f); hb_ft_font_set_load_flags(h, FT_LOAD_NO_HINTING); hb_buffer_add_utf8(b, a, s - a, 0, s - a); hb_buffer_guess_segment_properties(b); hb_shape(h, b, NULL, 0);
        unsigned k; hb_glyph_info_t *i = hb_buffer_get_glyph_infos(b, &k); hb_glyph_position_t *q = hb_buffer_get_glyph_positions(b, &k);
        for (unsigned j = 0; j < k; j++) { if (n < max && i[j].cp) out[n++] = (Glyph){f, i[j].cp, x + q[j].xo / 64.f, q[j].yo / 64.f}; x += q[j].xa / 64.f; }
        hb_font_destroy(h); hb_buffer_destroy(b);
    }
    *w = x; return n;
}
static GLuint text_tex(const char *str, float size, float max, int *tw, int *th) {      // one line as a small coverage picture; "…" when too long
    Glyph g[300]; float w; char b[300]; snprintf(b, sizeof b - 4, "%s", str); int n = shape(b, size, g, 300, &w); size_t len = strlen(b);
    while (w > max && len) { do len--; while (len && (b[len] & 0xc0) == 0x80); while (len && b[len - 1] == ' ') len--; strcpy(b + len, "\xe2\x80\xa6"); n = shape(b, size, g, 300, &w); }
    int W = (int)ceilf(w) + 4, H = (int)ceilf(size * 1.7f), base = (int)(size * 1.2f); unsigned char *p = calloc(W, H);
    for (int i = 0; i < n; i++) {
        FT_Set_Char_Size(g[i].f, 0, size * 64, 72, 72); FT_Vector d = {(FT_Pos)((g[i].x - floorf(g[i].x)) * 64), 0}; FT_Set_Transform(g[i].f, NULL, &d); int bad = FT_Load_Glyph(g[i].f, g[i].g, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP | FT_LOAD_RENDER); FT_Set_Transform(g[i].f, NULL, NULL); if (bad) continue;
        FT_GlyphSlot s = g[i].f->glyph; if (s->bitmap.pixel_mode != FT_PIXEL_MODE_GRAY) continue; int x0 = 2 + (int)floorf(g[i].x) + s->bitmap_left, y0 = base - s->bitmap_top - (int)roundf(g[i].y);
        for (int y = 0; y < (int)s->bitmap.rows; y++) for (int x = 0; x < (int)s->bitmap.width; x++) { int X = x0 + x, Y = y0 + y; if (X >= 0 && Y >= 0 && X < W && Y < H) { int v = p[Y * W + X] + s->bitmap.buffer[y * s->bitmap.pitch + x]; p[Y * W + X] = v > 255 ? 255 : v; } }
    }
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glPixelStorei(GL_UNPACK_ALIGNMENT, 1); glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, W, H, 0, GL_RED, GL_UNSIGNED_BYTE, p); free(p);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE); *tw = W; *th = H; return t;
}

// ---------- GL ----------
#define HEAD "#version 300 es\nprecision highp float;"
static const char *VS = "#version 300 es\nuniform vec4 rect;uniform vec2 screen;out vec2 p;void main(){vec2 q=vec2(gl_VertexID&1,gl_VertexID>>1);p=(q-.5)*rect.zw;vec2 s=rect.xy+q*rect.zw;gl_Position=vec4(s.x/screen.x*2.-1.,1.-s.y/screen.y*2.,0,1);}";
static const char *FS_SLICE = HEAD "in vec2 p;out vec4 o;uniform vec2 size;uniform float slant;uniform vec4 fill;uniform float mixv;uniform vec4 img;uniform sampler2D t;"
    "void main(){float dx=(abs(p.x+slant*p.y)-size.x*.5)/sqrt(1.+slant*slant);float dy=abs(p.y)-size.y*.5;float a=clamp(.5-dx,0.,1.)*clamp(.5-dy,0.,1.);if(a<=0.)discard;"
    "vec3 c=fill.rgb;if(mixv>0.){vec4 s=texture(t,(p-img.zw)/img.xy+.5);c=mix(c,s.rgb+c*(1.-s.a),mixv);}o=vec4(c,1.)*(a*fill.a);}";
static const char *FS_BOX = HEAD "in vec2 p;out vec4 o;uniform vec2 size;uniform float rad;uniform vec4 fill;"
    "void main(){vec2 q=abs(p)-size*.5+rad;float d=length(max(q,0.))+min(max(q.x,q.y),0.)-rad;o=vec4(fill.rgb,1.)*(clamp(.5-d,0.,1.)*fill.a);}";
static const char *FS_TEXT = HEAD "in vec2 p;out vec4 o;uniform vec2 size;uniform vec4 fill;uniform sampler2D t;void main(){o=vec4(fill.rgb,1.)*(texture(t,p/size+.5).r*fill.a);}";
static const char *FS_ICON = HEAD "in vec2 p;out vec4 o;uniform vec2 size;uniform vec4 fill;uniform sampler2D t;void main(){o=texture(t,p/size+.5)*fill.a;}";
static const char *FS_DOWN = HEAD "in vec2 p;out vec4 o;uniform vec2 size;uniform vec4 img;uniform sampler2D t;"     // four soft samples per output pixel; img.z flips rows, img.w = opaque format
    "void main(){vec2 u=p/size+.5,d=.25/size;u.y=1.-u.y;if(img.z>0.)u.y=1.-u.y;vec4 c=(texture(t,u+d)+texture(t,u-d)+texture(t,u+vec2(d.x,-d.y))+texture(t,u+vec2(-d.x,d.y)))*.25;o=img.w>0.?vec4(c.rgb,1.):c;}";
enum { SLICE, BOX, TEXT, ICON, DOWN, NPROG }; enum { RECT, SCREEN, SIZE, SLANTU, FILL, MIXV, IMG, RAD, NU };
static GLuint prog[NPROG]; static GLint U[NPROG][NU]; static const char *UN[] = {"rect", "screen", "size", "slant", "fill", "mixv", "img", "rad"};
static bool glready; static int W = 1920, H = 1080; static float S = 1;
static GLuint shader(GLenum k, const char *s) { GLuint h = glCreateShader(k); glShaderSource(h, 1, &s, NULL); glCompileShader(h); GLint ok; glGetShaderiv(h, GL_COMPILE_STATUS, &ok); if (!ok) { char b[1024]; glGetShaderInfoLog(h, sizeof b, NULL, b); fprintf(stderr, "shader: %s\n", b); exit(1); } return h; }
static void gl_init(void) {
    const char *fs[] = {FS_SLICE, FS_BOX, FS_TEXT, FS_ICON, FS_DOWN}; GLuint v = shader(GL_VERTEX_SHADER, VS), vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    for (int i = 0; i < NPROG; i++) { prog[i] = glCreateProgram(); glAttachShader(prog[i], v); glAttachShader(prog[i], shader(GL_FRAGMENT_SHADER, fs[i])); glLinkProgram(prog[i]); for (int u = 0; u < NU; u++) U[i][u] = glGetUniformLocation(prog[i], UN[u]); }
    glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); glready = true;
}

// ---------- wayland globals ----------
static struct wl_display *dpy; static struct wl_compositor *comp; static struct wl_shm *shm; static struct zwlr_layer_shell_v1 *shell; static struct wl_seat *seat; static struct wp_cursor_shape_manager_v1 *shapes;
static struct zwp_linux_dmabuf_v1 *dmabuf; static struct hyprland_toplevel_export_manager_v1 *exporter; static struct zwp_keyboard_shortcuts_inhibit_manager_v1 *inhibitor;
static struct wl_surface *surf; static struct wl_egl_window *win; static struct zwlr_layer_surface_v1 *layer; static struct wl_pointer *ptr; static struct wl_keyboard *kbd;
static EGLDisplay ed; static EGLContext ctx; static EGLSurface es; static EGLConfig cfg; static struct gbm_device *gbm; static int drmfd = -1;
static bool dirty = true, closing, testing; static double pos, target, vel, openv; static bool finger; static double lastfinger; static long ncaps, nfail;
static int at(void) { return nw ? (int)clampf(lround(target), 0, nw - 1) : -1; }

// ---------- pictures of windows ----------
typedef struct { struct hyprland_toplevel_export_frame_v1 *f; uint64_t addr; uint32_t fmt, w, h, bfmt, flags; struct gbm_bo *bo; struct wl_buffer *buf; EGLImageKHR img; GLuint tex; GLsync fence; double t0; } Slot;
static Slot slot[SLOTS]; static PFNEGLCREATEIMAGEKHRPROC mkimg; static PFNEGLDESTROYIMAGEKHRPROC rmimg; static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC settex;
static Win *by_addr(uint64_t a) { for (int i = 0; i < nw; i++) if (win_[i].addr == a) return &win_[i]; return NULL; }
static bool slot_idle(Slot *s) {                 // the buffer may only be written again once the GPU has finished reading it
    if (s->f) return false;
    if (s->fence) { GLenum e = glClientWaitSync(s->fence, 0, 0); if (e == GL_TIMEOUT_EXPIRED) return false; glDeleteSync(s->fence); s->fence = 0; }
    return true;
}
static void slot_free(Slot *s) { if (s->fence) glDeleteSync(s->fence); s->fence = 0; if (s->tex) glDeleteTextures(1, &s->tex); if (s->img) rmimg(ed, s->img); if (s->buf) wl_buffer_destroy(s->buf); if (s->bo) gbm_bo_destroy(s->bo); s->tex = 0; s->img = 0; s->buf = NULL; s->bo = NULL; }
static void slot_end(Slot *s, bool ok) {
    hyprland_toplevel_export_frame_v1_destroy(s->f); s->f = NULL; Win *w = by_addr(s->addr); if (!w) return;
    if (!ok) { nfail++; if (w->cap != 2) w->cap = 3; w->capat = now(); }
}
static bool slot_buffer(Slot *s) {
    if (s->bo && gbm_bo_get_width(s->bo) == s->w && gbm_bo_get_height(s->bo) == s->h && s->bfmt == s->fmt) return true;
    slot_free(s); s->bo = gbm_bo_create(gbm, s->w, s->h, s->fmt, GBM_BO_USE_RENDERING); if (!s->bo) return false; s->bfmt = s->fmt;
    uint64_t m = gbm_bo_get_modifier(s->bo); int np = gbm_bo_get_plane_count(s->bo); static const EGLint FD[] = {EGL_DMA_BUF_PLANE0_FD_EXT, EGL_DMA_BUF_PLANE1_FD_EXT, EGL_DMA_BUF_PLANE2_FD_EXT, EGL_DMA_BUF_PLANE3_FD_EXT}, ML[] = {EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE2_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE3_MODIFIER_LO_EXT};
    EGLint a[64] = {EGL_WIDTH, s->w, EGL_HEIGHT, s->h, EGL_LINUX_DRM_FOURCC_EXT, s->fmt}; int k = 6, fds[4]; struct zwp_linux_buffer_params_v1 *q = zwp_linux_dmabuf_v1_create_params(dmabuf);
    for (int i = 0; i < np && i < 4; i++) {
        fds[i] = gbm_bo_get_fd_for_plane(s->bo, i); uint32_t off = gbm_bo_get_offset(s->bo, i), st = gbm_bo_get_stride_for_plane(s->bo, i); zwp_linux_buffer_params_v1_add(q, fds[i], i, off, st, m >> 32, m & 0xffffffff);
        a[k++] = FD[i]; a[k++] = fds[i]; a[k++] = FD[i] + 1; a[k++] = off; a[k++] = FD[i] + 2; a[k++] = st; if (m != 0xffffffffffffffULL) { a[k++] = ML[i]; a[k++] = m & 0xffffffff; a[k++] = ML[i] + 1; a[k++] = m >> 32; }
    }
    a[k] = EGL_NONE; s->buf = zwp_linux_buffer_params_v1_create_immed(q, s->w, s->h, s->fmt, 0); zwp_linux_buffer_params_v1_destroy(q); wl_display_flush(dpy);
    s->img = mkimg(ed, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, a); for (int i = 0; i < np && i < 4; i++) close(fds[i]);
    if (!s->img) { slot_free(s); return false; }
    glGenTextures(1, &s->tex); glBindTexture(GL_TEXTURE_2D, s->tex); settex(GL_TEXTURE_2D, s->img); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return true;
}
static void nop() {}
static void e_dmabuf(void *d, struct hyprland_toplevel_export_frame_v1 *f, uint32_t fmt, uint32_t w, uint32_t h) { (void)f; Slot *s = d; s->fmt = fmt; s->w = w; s->h = h; }
static void e_flags(void *d, struct hyprland_toplevel_export_frame_v1 *f, uint32_t v) { (void)f; ((Slot *)d)->flags = v; }
static void e_done(void *d, struct hyprland_toplevel_export_frame_v1 *f) { Slot *s = d; if (!s->w || !s->h || !slot_buffer(s)) { slot_end(s, false); return; } hyprland_toplevel_export_frame_v1_copy(f, s->buf, 1); }
static void e_failed(void *d, struct hyprland_toplevel_export_frame_v1 *f) { (void)f; slot_end(d, false); }
static void e_ready(void *d, struct hyprland_toplevel_export_frame_v1 *f, uint32_t a, uint32_t b, uint32_t c) {
    (void)f; (void)a; (void)b; (void)c; Slot *s = d; Win *w = by_addr(s->addr); static GLuint fb;
    if (w && !w->gone) {
        if ((int)s->w * w->h != (int)s->h * w->w) { w->w = s->w; w->h = s->h; shape_win(w); }
        int tw = (int)fminf(w->iw * S, s->w), th = (int)fminf(w->ih * S, s->h); if (tw < 1) tw = 1; if (th < 1) th = 1;
        if (w->tex && (w->tw != tw || w->th != th)) { glDeleteTextures(1, &w->tex); w->tex = 0; }
        if (!w->tex) { glGenTextures(1, &w->tex); glBindTexture(GL_TEXTURE_2D, w->tex); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, tw, th); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE); w->tw = tw; w->th = th; }
        if (!fb) glGenFramebuffers(1, &fb);
        glBindFramebuffer(GL_FRAMEBUFFER, fb); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, w->tex, 0); glViewport(0, 0, tw, th); glDisable(GL_BLEND); glUseProgram(prog[DOWN]); glBindTexture(GL_TEXTURE_2D, s->tex);
        glUniform2f(U[DOWN][SCREEN], tw, th); glUniform4f(U[DOWN][RECT], 0, 0, tw, th); glUniform2f(U[DOWN][SIZE], tw, th); glUniform4f(U[DOWN][IMG], 0, 0, s->flags & 1, s->fmt >> 24 == '4' && (s->fmt & 255) == 'X'); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glEnable(GL_BLEND); glBindFramebuffer(GL_FRAMEBUFFER, 0); if (s->fence) glDeleteSync(s->fence); s->fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0); glFlush(); if (w->cap != 2) w->since = now(); w->cap = 2; w->capat = now(); ncaps++; dirty = true;
    }
    slot_end(s, true);
}
static const struct hyprland_toplevel_export_frame_v1_listener exp_l = {.buffer = nop, .damage = nop, .flags = e_flags, .ready = e_ready, .failed = e_failed, .linux_dmabuf = e_dmabuf, .buffer_done = e_done};
static void capture(Slot *s, Win *w) { s->addr = w->addr; s->w = s->h = s->flags = 0; s->t0 = now(); if (w->cap == 0) w->cap = 1; w->capat = now(); s->f = hyprland_toplevel_export_manager_v1_capture_toplevel(exporter, 0, (uint32_t)w->addr); hyprland_toplevel_export_frame_v1_add_listener(s->f, &exp_l, s); }
static double capture_tick(void) {               // first one still of each, nearest first; then only the open one, at most 30 times a second
    double n = now(), next = 1e9; if (!glready || closing || !nw) return next;
    if (!exporter || !dmabuf || !gbm) { for (int i = 0; i < nw; i++) if (!win_[i].cap) win_[i].cap = 3; return next; }
    int c = at(); bool pending = false; for (int k = 0; k < SLOTS; k++) if (slot[k].f) { if (n - slot[k].t0 > .5) slot_end(&slot[k], false); else pending = true; }
    bool drain = false; for (int k = 0; k < SLOTS; k++) if (slot[k].f) continue; else if (!slot_idle(&slot[k])) drain = true; else {
        Win *w = NULL; for (int o = 0; o < nw && !w; o++) for (int s = o ? -1 : 1; s <= 1 && !w; s += 2) { int i = c + s * o; if (i >= 0 && i < nw && !win_[i].cap && !win_[i].gone) { if (win_[i].noshare) win_[i].cap = 3; else w = &win_[i]; } }
        if (w) { capture(&slot[k], w); pending = true; } else if (k) slot_free(&slot[k]);
    }
    Win *a = &win_[c]; if (slot_idle(&slot[0]) && a->cap == 2 && !a->gone) { double due = a->capat + 1 / 30.0; if (n >= due) { capture(&slot[0], a); pending = true; } else next = due - n; }
    return drain ? .001 : pending ? fmin(next, .1) : next;
}

// ---------- icons ----------
static char selfdir[512];
static GLuint icon_load(const char *cls) {
    char p[600], c[64]; int n = 0; for (; cls[n] && n < 60; n++) { char k = cls[n]; if (k >= 'A' && k <= 'Z') k += 32; c[n] = (k >= 'a' && k <= 'z') || (k >= '0' && k <= '9') || k == '.' || k == '_' || k == '-' ? k : '_'; } c[n] = 0;
    snprintf(p, sizeof p, "%s/.cache/magellan-windows/%s.rgba", getenv("HOME") ? getenv("HOME") : "", c); FILE *f = fopen(p, "rb"); if (!f) return 0; static unsigned char b[128 * 128 * 4]; size_t got = fread(b, 1, sizeof b, f); fclose(f); if (got != sizeof b) return 0;
    for (size_t i = 0; i < sizeof b; i += 4) for (int k = 0; k < 3; k++) b[i + k] = b[i + k] * b[i + 3] / 255;
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glTexStorage2D(GL_TEXTURE_2D, 8, GL_RGBA8, 128, 128); glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, b); glGenerateMipmap(GL_TEXTURE_2D); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR); return t;
}
static void icon_want(Win *w) {
    if (w->icon || w->iconasked) return;
    if ((w->icon = icon_load(w->cls)) || !w->cls[0]) return;
    w->iconasked = true; if (fork()) return;     // unknown app: find its icon in the background, once
    sigset_t none; sigemptyset(&none); sigprocmask(SIG_SETMASK, &none, NULL); int n = open("/dev/null", O_RDWR); dup2(n, 0); dup2(n, 1); dup2(n, 2); char s[600]; snprintf(s, sizeof s, "%s/icons.py", selfdir); execlp("python3", "python3", "-B", s, w->cls, NULL); _exit(127);
}

// ---------- layout and drawing ----------
static float X[MAXW], Wd[MAXW], Op[MAXW];
static void layout(void) {                       // left edges and widths around the screen center, at 1080p
    float x = 0; for (int i = 0; i < nw; i++) { float o = clampf(1 - fabsf((float)(i - pos)), 0, 1); Op[i] = o; Wd[i] = lerp(NARROW, win_[i].wide, o) * win_[i].life; X[i] = x; x += Wd[i] + GAP * win_[i].life; }
    float total = x - GAP, room = W / S - 2 * 62 - SLANT * TALL; int k = (int)clampf(floorf(pos), 0, nw - 1), k1 = k + 1 < nw ? k + 1 : k; float f = pos - k, mid = lerp(X[k] + Wd[k] / 2, X[k1] + Wd[k1] / 2, f), off = -mid;
    if (total <= room) off = -total / 2; else off = clampf(off, room / 2 - total, -room / 2);       // a short strip sits centered; a long one follows the open slice up to its ends
    for (int i = 0; i < nw; i++) X[i] += off;
}
static float ease_out(float t) { t = 1 - clampf(t, 0, 1); return 1 - t * t * t; }
static void quad(int p, float x, float y, float w, float h, const float *c, float a) { glUseProgram(prog[p]); glUniform2f(U[p][SCREEN], W, H); glUniform4f(U[p][RECT], x, y, w, h); glUniform2f(U[p][SIZE], w, h); glUniform4f(U[p][FILL], c[0], c[1], c[2], a); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); }
static void box(float x, float y, float w, float h, float r, const float *c, float a) { glUseProgram(prog[BOX]); glUniform2f(U[BOX][SCREEN], W, H); glUniform4f(U[BOX][RECT], x - 1, y - 1, w + 2, h + 2); glUniform2f(U[BOX][SIZE], w, h); glUniform1f(U[BOX][RAD], r); glUniform4f(U[BOX][FILL], c[0], c[1], c[2], a); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); }
static struct { char s[24]; GLuint t; int w, h; } wst[16];
static int ws_tex(const char *s) { int i = 0; for (; i < 15 && wst[i].t; i++) if (!strcmp(wst[i].s, s)) return i; if (!wst[i].t || strcmp(wst[i].s, s)) { if (wst[i].t) glDeleteTextures(1, &wst[i].t); snprintf(wst[i].s, 24, "%s", s); wst[i].t = text_tex(s, 15 * S, 80 * S, &wst[i].w, &wst[i].h); } return i; }
static float pill_w(Win *w) {                    // also prepares what the pill shows
    if (!w->ttex || strcmp(w->shown, w->title)) { if (w->ttex) glDeleteTextures(1, &w->ttex); strcpy(w->shown, w->title); w->ttex = text_tex(w->title, 17 * S, 300 * S, &w->ttw, &w->tth); }
    return 14 * S + 24 * S + 10 * S + w->ttw + 12 * S + wst[ws_tex(w->ws)].w + 14 * S;
}
static void draw(void) {
    static const float glass[] = {.035f, .05f, .085f}, dark[] = {.075f, .072f, .09f}, light[] = {.93f, .92f, .96f}; double T = now(); S = H / 1080.0f;
    glViewport(0, 0, W, H); glClearColor(0, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT); if (!nw) return;
    layout(); float e = ease_out(openv * 1.35f), alpha = closing ? openv : e, pa = closing ? openv : clampf((openv - .2f) / .5f, 0, 1), settle = closing ? 0 : (1 - e) * 22 * S, mid = roundf(H * CENTER);
    glActiveTexture(GL_TEXTURE0);
    for (int i = 0; i < nw; i++) {
        Win *w = &win_[i]; float full = lerp(SHORT, TALL, Op[i]) * S, h = full * (.3f + .7f * w->life), cy = mid - settle + (full - h) / 2, wd = Wd[i] * S, x = W / 2.0f + X[i] * S - SLANT * (full - h) / 2, bw = wd + SLANT * h + 2, cx = x + wd / 2, a = alpha * clampf(w->life * 1.4f, 0, 1);
        if (wd < 1 || cx - bw / 2 > W || cx + bw / 2 < 0) continue;
        float m = w->cap == 2 && w->tex ? clampf((T - w->since) / .14, 0, 1) : 0, z = full / TALL; glUseProgram(prog[SLICE]); glUniform2f(U[SLICE][SCREEN], W, H); glUniform1f(U[SLICE][SLANTU], SLANT);
        glUniform4f(U[SLICE][RECT], cx - bw / 2, cy - h / 2 - 1, bw, h + 2); glUniform2f(U[SLICE][SIZE], wd, h); glUniform4f(U[SLICE][FILL], glass[0], glass[1], glass[2], a * lerp(.9f, 1, m)); glUniform1f(U[SLICE][MIXV], m);
        glUniform4f(U[SLICE][IMG], w->iw * z, w->ih * z, 0, (w->ih * z - full) / 2); if (m > 0) glBindTexture(GL_TEXTURE_2D, w->tex);      // a taller picture shows its top
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        if (m < 1) { icon_want(w); float s = lerp(64, 88, Op[i]) * S * w->life; if (w->icon && s > 2) { glBindTexture(GL_TEXTURE_2D, w->icon); quad(ICON, cx - s / 2, cy - s / 2, s, s, light, a * (1 - m) * (w->cap == 3 ? 1 : .5f)); } }
    }
    int k = (int)clampf(floorf(pos), 0, nw - 1), k1 = k + 1 < nw ? k + 1 : k; float f = pos - k, pw = lerp(pill_w(&win_[k]), pill_w(&win_[k1]), f), ph = 44 * S, lean = SLANT * TALL / 2;
    float cx = W / 2.0f + (lerp(X[k] + Wd[k] / 2, X[k1] + Wd[k1] / 2, f) + lean) * S, px = roundf(clampf(cx - pw / 2, 12 * S, W - pw - 12 * S)), py = roundf(H * CENTER - TALL / 2 * S - 22 * S - ph); box(px, py, pw, ph, 13 * S, dark, .86f * pa);
    for (int j = 0; j < 2; j++) {
        Win *w = &win_[j ? k1 : k]; float v = clampf(1 - 2 * (j ? 1 - f : f), 0, 1) * pa; if (v <= 0 || (j && k1 == k)) continue;
        icon_want(w); float x = px + 14 * S; if (w->icon) { glBindTexture(GL_TEXTURE_2D, w->icon); quad(ICON, x, py + 10 * S, 24 * S, 24 * S, light, v); }
        x += 34 * S; glBindTexture(GL_TEXTURE_2D, w->ttex); quad(TEXT, roundf(x), roundf(py + ph / 2 + 6 * S - 17 * S * 1.2f), w->ttw, w->tth, light, v * .93f);
        int s = ws_tex(w->ws); glBindTexture(GL_TEXTURE_2D, wst[s].t); quad(TEXT, roundf(x + w->ttw + 12 * S), roundf(py + ph / 2 + 5.5f * S - 15 * S * 1.2f), wst[s].w, wst[s].h, light, v * .4f);
    }
}

// ---------- motion and actions ----------
static bool step(double dt) {
    bool busy = false; double w = finger ? 45 : SPRING; if (finger && now() - lastfinger > .12) { finger = false; target = round(target); }
    double d = pos - target; if (fabs(d) > .0006 || fabs(vel) > .01) { double b = vel + w * d, ex = exp(-w * dt); pos = target + (d + b * dt) * ex; vel = (vel - w * b * dt) * ex; busy = true; } else { pos = target; vel = 0; }
    pos = fmin(fmax(pos, 0), nw ? nw - 1 : 0); if (finger) busy = true;
    if (closing) { openv = fmax(0, openv - dt / .07); busy = true; } else if (openv < 1) { openv = fmin(1, openv + dt / .26); busy = true; }
    double T = now(); for (int i = 0; i < nw; i++) { Win *q = &win_[i]; if (q->cap == 2 && T - q->since < .16) busy = true; if (q->gone) { q->life = fmaxf(0, q->life - dt / .2f); busy = true; } else if (q->life < 1) { q->life = fminf(1, q->life + dt / .22f); busy = true; } }
    for (int i = 0; i < nw; i++) if (win_[i].gone && win_[i].life <= 0 && (fabs(pos - target) < .002 || fabs(i - pos) >= 1.001)) {
        Win *q = &win_[i]; if (q->tex) glDeleteTextures(1, &q->tex); if (q->ttex) glDeleteTextures(1, &q->ttex); if (q->icon) glDeleteTextures(1, &q->icon);
        memmove(q, q + 1, (--nw - i) * sizeof *q); if (target > i) target--; if (pos > i) pos -= 1; i--;
    }
    return busy;
}
static int alive(void) { int n = 0; for (int i = 0; i < nw; i++) n += !win_[i].gone; return n; }
static void spin(int d) { if (!alive()) return; int i = at(); do i = (i + d + nw) % nw; while (win_[i].gone); target = i; finger = false; }
static void settle_target(void) {                // never rest on a window that is folding away
    if (!alive()) { closing = true; return; }
    int i = at(); for (int o = 0; o < nw; o++) { if (i + o < nw && !win_[i + o].gone) { target = i + o; return; } if (i - o >= 0 && !win_[i - o].gone) { target = i - o; return; } }
}
static uint64_t chosen, active; static int lockfd = -1;
static void let_go(void) {                       // give keyboard and mouse back at once
    if (!surf) return;
    struct wl_region *r = wl_compositor_create_region(comp); wl_surface_set_input_region(surf, r); wl_region_destroy(r); zwlr_layer_surface_v1_set_keyboard_interactivity(layer, 0); wl_surface_commit(surf); wl_display_flush(dpy); if (lockfd >= 0) close(lockfd); lockfd = -1;
}
static void focus(uint64_t a) { char c[80]; snprintf(c, sizeof c, "dispatch focuswindow address:0x%lx", (unsigned long)a); hypr(c); }
static void cancel(void) { if (closing) return; closing = true; let_go(); }
static void unmap(void) { if (!layer) return; zwlr_layer_surface_v1_destroy(layer); wl_surface_destroy(surf); layer = NULL; surf = NULL; wl_display_roundtrip(dpy); }
static void choose(void) { if (closing) return; int i = at(); closing = true; if (i >= 0 && !win_[i].gone) chosen = win_[i].addr; if (testing || getenv("MW_TIME")) fprintf(stderr, "choose %d of %d\n", i, nw);
    if (openv <= 0) { let_go(); unmap(); if (chosen) { focus(chosen); remember(chosen, active); } }        // nothing was shown yet: leave first
    else { if (chosen) { focus(chosen); remember(chosen, active); } let_go(); }                            // focus first, so the mouse is already on the chosen window when the strip lets go of it
}
static void close_sel(int i) { if (i < 0 || win_[i].gone) return; char c[80]; snprintf(c, sizeof c, "dispatch closewindow address:0x%lx", (unsigned long)win_[i].addr); hypr(c); }      // a normal close request; the app may still ask
static int hit(float mx, float my) { float dy = my - roundf(H * CENTER), ux = (mx + SLANT * dy - W / 2.0f) / S; for (int i = 0; i < nw; i++) if (ux >= X[i] && ux <= X[i] + Wd[i] && fabsf(dy) <= lerp(SHORT, TALL, Op[i]) / 2 * S && !win_[i].gone) return i; return -1; }

// ---------- input ----------
static struct xkb_context *xc; static struct xkb_keymap *xm; static struct xkb_state *xs; static bool configured, waiting, entered, havemods, stay, held; static double lastinput, lastframe; static float mxp, myp; static int hold_logo, hold_alt;
static int rep_rate = 25, rep_delay = 300; static uint32_t rep_key; static double rep_next; static double ax; static int ax120; static bool axfinger, axstop; static double ival[4096], work[4096], prevcb; static int niv;
static bool mod(const char *n) { return xs && xkb_state_mod_name_is_active(xs, n, XKB_STATE_MODS_EFFECTIVE) > 0; }
static void check_held(void) { if (stay || !havemods) return; bool h = (hold_logo && mod(XKB_MOD_NAME_LOGO)) || (hold_alt && mod(XKB_MOD_NAME_ALT)); if (!h) { held = false; } }
static void frame_done(void *d, struct wl_callback *cb, uint32_t t) { (void)d; (void)t; wl_callback_destroy(cb); waiting = false; double n = now(); if (testing && prevcb && niv < 4096) ival[niv++] = n - prevcb; prevcb = n; } static const struct wl_callback_listener frame_l = {frame_done};
static void ls_conf(void *d, struct zwlr_layer_surface_v1 *l, uint32_t s, uint32_t w, uint32_t h) { (void)d; zwlr_layer_surface_v1_ack_configure(l, s); if (w && h) { W = w; H = h; } if (win) wl_egl_window_resize(win, W, H, 0, 0); S = H / 1080.0f; configured = dirty = true; }
static void ls_closed(void *d, struct zwlr_layer_surface_v1 *l) { (void)d; (void)l; _exit(0); } static const struct zwlr_layer_surface_v1_listener ls_l = {ls_conf, ls_closed};
static void p_enter(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *f, wl_fixed_t x, wl_fixed_t y) { (void)d; (void)f; mxp = wl_fixed_to_double(x); myp = wl_fixed_to_double(y); if (shapes) { struct wp_cursor_shape_device_v1 *c = wp_cursor_shape_manager_v1_get_pointer(shapes, p); wp_cursor_shape_device_v1_set_shape(c, s, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT); wp_cursor_shape_device_v1_destroy(c); } }
static void p_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y) { (void)d; (void)p; (void)t; mxp = wl_fixed_to_double(x); myp = wl_fixed_to_double(y); }
static void p_button(void *d, struct wl_pointer *p, uint32_t s, uint32_t t, uint32_t b, uint32_t st) { (void)d; (void)p; (void)s; (void)t; if (!st || closing || openv <= 0) return; lastinput = now(); int i = hit(mxp, myp); if (b == BTN_LEFT) { if (i < 0) cancel(); else { target = i; finger = false; choose(); } } else if (b == BTN_MIDDLE) close_sel(i); dirty = true; }
static void p_axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v) { (void)d; (void)p; (void)t; (void)a; ax += wl_fixed_to_double(v); }
static void p_source(void *d, struct wl_pointer *p, uint32_t s) { (void)d; (void)p; axfinger = s != WL_POINTER_AXIS_SOURCE_WHEEL; } static void p_stop(void *d, struct wl_pointer *p, uint32_t t, uint32_t a) { (void)d; (void)p; (void)t; (void)a; axstop = true; } static void p_120(void *d, struct wl_pointer *p, uint32_t a, int32_t v) { (void)d; (void)p; (void)a; ax120 += v; }
static void p_frame(void *d, struct wl_pointer *p) {
    (void)d; (void)p; static int acc; if (closing || !nw) goto end;
    if (axfinger) { if (ax != 0) { finger = true; lastfinger = now(); target = fmin(fmax(target + ax / 95, 0), nw - 1); dirty = true; } if (axstop) { finger = false; target = fmin(fmax(round(target + clampf(vel * .05, -1, 1)), 0), nw - 1); settle_target(); dirty = true; } }
    else if (ax120) { acc += ax120; int n = acc / 120; acc -= n * 120; for (int i = 0; i < abs(n); i++) spin(n > 0 ? 1 : -1); dirty = true; } else if (ax != 0) { spin(ax > 0 ? 1 : -1); dirty = true; }
    if (ax != 0 || ax120) lastinput = now();
end: ax = 0; ax120 = 0; axstop = axfinger = false;
}
static const struct wl_pointer_listener ptr_l = {.enter = p_enter, .leave = nop, .motion = p_motion, .button = p_button, .axis = p_axis, .frame = p_frame, .axis_source = p_source, .axis_stop = p_stop, .axis_discrete = nop, .axis_value120 = p_120, .axis_relative_direction = nop};
static void press(uint32_t code) {
    xkb_keysym_t k = xkb_state_key_get_one_sym(xs, code + 8); lastinput = now(); dirty = true;
    switch (k) {
    case XKB_KEY_Tab: spin(mod(XKB_MOD_NAME_SHIFT) ? -1 : 1); break; case XKB_KEY_ISO_Left_Tab: spin(-1); break;
    case XKB_KEY_Right: case XKB_KEY_Down: spin(1); break; case XKB_KEY_Left: case XKB_KEY_Up: spin(-1); break;
    case XKB_KEY_Return: case XKB_KEY_KP_Enter: choose(); break; case XKB_KEY_Escape: cancel(); break;
    case XKB_KEY_q: case XKB_KEY_Q: case XKB_KEY_F4: close_sel(at()); break;
    }
}
static void k_map(void *d, struct wl_keyboard *k, uint32_t f, int fd, uint32_t size) { (void)d; (void)k; (void)f; char *m = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0); if (m != MAP_FAILED) { if (xs) xkb_state_unref(xs); if (xm) xkb_keymap_unref(xm); xs = NULL; xm = xkb_keymap_new_from_string(xc, m, XKB_KEYMAP_FORMAT_TEXT_V1, 0); if (xm) xs = xkb_state_new(xm); munmap(m, size); } close(fd); }
static void k_enter(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *f, struct wl_array *a) { (void)d; (void)k; (void)s; (void)f; (void)a; entered = true; }
static void k_leave(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *f) { (void)d; (void)k; (void)s; (void)f; rep_key = 0; if (!closing) { cancel(); dirty = true; } }
static void k_key(void *d, struct wl_keyboard *k, uint32_t s, uint32_t t, uint32_t code, uint32_t st) { (void)d; (void)k; (void)s; (void)t; if (!xs || closing) return; if (st == 1) { press(code); xkb_keysym_t y = xkb_state_key_get_one_sym(xs, code + 8); if (y != XKB_KEY_q && y != XKB_KEY_Q && y != XKB_KEY_F4 && xkb_keymap_key_repeats(xm, code + 8)) { rep_key = code; rep_next = now() + rep_delay / 1000.0; } } else if (st == 0 && code == rep_key) rep_key = 0; }
static void k_mods(void *d, struct wl_keyboard *k, uint32_t s, uint32_t a, uint32_t b, uint32_t c, uint32_t g) {
    (void)d; (void)k; (void)s; if (!xs) return; xkb_state_update_mask(xs, a, b, c, 0, 0, g);
    if (!havemods && entered) { havemods = true; hold_logo = mod(XKB_MOD_NAME_LOGO); hold_alt = !hold_logo && mod(XKB_MOD_NAME_ALT); held = hold_logo || hold_alt; } check_held();
}
static void k_rep(void *d, struct wl_keyboard *k, int32_t r, int32_t dl) { (void)d; (void)k; rep_rate = r; rep_delay = dl; } static const struct wl_keyboard_listener kbd_l = {k_map, k_enter, k_leave, k_key, k_mods, k_rep};
static void s_caps(void *d, struct wl_seat *s, uint32_t c) { (void)d; if ((c & WL_SEAT_CAPABILITY_POINTER) && !ptr) { ptr = wl_seat_get_pointer(s); wl_pointer_add_listener(ptr, &ptr_l, NULL); } if ((c & WL_SEAT_CAPABILITY_KEYBOARD) && !kbd && !testing) { kbd = wl_seat_get_keyboard(s); wl_keyboard_add_listener(kbd, &kbd_l, NULL); } } static const struct wl_seat_listener seat_l = {s_caps, nop};
static void reg(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v) {
    (void)d; if (!strcmp(i, "wl_compositor")) comp = wl_registry_bind(r, n, &wl_compositor_interface, 4); else if (!strcmp(i, "wl_shm")) shm = wl_registry_bind(r, n, &wl_shm_interface, 1);
    else if (!strcmp(i, "zwlr_layer_shell_v1")) shell = wl_registry_bind(r, n, &zwlr_layer_shell_v1_interface, v < 4 ? v : 4); else if (!strcmp(i, "wl_seat") && !seat) { seat = wl_registry_bind(r, n, &wl_seat_interface, v < 8 ? v : 8); wl_seat_add_listener(seat, &seat_l, NULL); }
    else if (!strcmp(i, "wp_cursor_shape_manager_v1")) shapes = wl_registry_bind(r, n, &wp_cursor_shape_manager_v1_interface, 1); else if (!strcmp(i, "zwp_linux_dmabuf_v1") && v >= 3) dmabuf = wl_registry_bind(r, n, &zwp_linux_dmabuf_v1_interface, 3);
    else if (!strcmp(i, "hyprland_toplevel_export_manager_v1")) exporter = wl_registry_bind(r, n, &hyprland_toplevel_export_manager_v1_interface, 1); else if (!strcmp(i, "zwp_keyboard_shortcuts_inhibit_manager_v1")) inhibitor = wl_registry_bind(r, n, &zwp_keyboard_shortcuts_inhibit_manager_v1_interface, 1);
}
static const struct wl_registry_listener reg_l = {reg, nop};
static void egl_init(void) {
    if (!access("/usr/share/glvnd/egl_vendor.d/50_mesa.json", R_OK)) setenv("__EGL_VENDOR_LIBRARY_FILENAMES", "/usr/share/glvnd/egl_vendor.d/50_mesa.json", 0);   // leave the NVIDIA card asleep
    ed = eglGetPlatformDisplay(EGL_PLATFORM_WAYLAND_KHR, dpy, NULL); if (!eglInitialize(ed, NULL, NULL)) die("no EGL"); eglBindAPI(EGL_OPENGL_ES_API);
    EGLint n, a[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE}, c[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    if (!eglChooseConfig(ed, a, &cfg, 1, &n) || !n || !(ctx = eglCreateContext(ed, cfg, EGL_NO_CONTEXT, c))) die("no GLES3 context");
    PFNEGLQUERYDISPLAYATTRIBEXTPROC qd = (void *)eglGetProcAddress("eglQueryDisplayAttribEXT"); PFNEGLQUERYDEVICESTRINGEXTPROC qs = (void *)eglGetProcAddress("eglQueryDeviceStringEXT"); EGLAttrib dev = 0; const char *node = NULL;
    if (qd && qs && qd(ed, EGL_DEVICE_EXT, &dev)) node = qs((EGLDeviceEXT)dev, 0x3377 /* render node file */); if (node) drmfd = open(node, O_RDWR | O_CLOEXEC); if (drmfd >= 0) gbm = gbm_create_device(drmfd);
    mkimg = (void *)eglGetProcAddress("eglCreateImageKHR"); rmimg = (void *)eglGetProcAddress("eglDestroyImageKHR"); settex = (void *)eglGetProcAddress("glEGLImageTargetTexture2DOES"); if (!mkimg || !rmimg || !settex) { if (gbm) gbm_device_destroy(gbm); gbm = NULL; }
    win = wl_egl_window_create(surf, W, H); es = eglCreatePlatformWindowSurface(ed, cfg, win, NULL); eglMakeCurrent(ed, es, es, ctx); eglSwapInterval(ed, 0); gl_init();
}
static void wait_events(int fd, double sec) {    // dispatch Wayland, waiting at most sec
    while (wl_display_prepare_read(dpy)) wl_display_dispatch_pending(dpy);
    wl_display_flush(dpy); struct pollfd p[] = {{wl_display_get_fd(dpy), POLLIN, 0}, {fd, POLLIN, 0}}; poll(p, fd >= 0 ? 2 : 1, sec < 0 ? 0 : (int)(sec * 1000) + 1);
    if (p[0].revents & POLLIN) { if (wl_display_read_events(dpy) < 0) _exit(1); } else wl_display_cancel_read(dpy);
    if (p[0].revents & (POLLERR | POLLHUP)) _exit(1);
    wl_display_dispatch_pending(dpy);
}
static int cmp(const void *a, const void *b) { double d = *(double *)a - *(double *)b; return d < 0 ? -1 : d > 0; }
static void shot(const char *file) { unsigned char *b = malloc(W * H * 4); glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, b); FILE *f = fopen(file, "wb"); if (f) { fwrite(b, 4, W * H, f); fclose(f); } free(b); }

int main(int argc, char **argv) {               // [reverse] while holding the key, "stay" to open without holding, --test for a scripted run
    double t0 = now(); bool reverse = false; for (int i = 1; i < argc; i++) { if (!strcmp(argv[i], "reverse")) reverse = true; if (!strcmp(argv[i], "stay")) stay = true; if (!strcmp(argv[i], "--test")) testing = stay = true; }
    only = testing ? "mgtest" : NULL; const char *shotfile = testing ? getenv("MW_SHOT") : NULL;      // pictures can only ever be saved of the test windows
    ssize_t l = readlink("/proc/self/exe", selfdir, sizeof selfdir - 1); if (l > 0) { selfdir[l] = 0; *strrchr(selfdir, '/') = 0; }
    char p[400]; const char *sig = getenv("HYPRLAND_INSTANCE_SIGNATURE"); snprintf(p, sizeof p, "%s/magellan-windows-%.100s.lock", getenv("XDG_RUNTIME_DIR") ? getenv("XDG_RUNTIME_DIR") : "/tmp", sig ? sig : ""); lockfd = open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600); if (lockfd < 0) die("cannot create lock file");
    if (flock(lockfd, LOCK_EX | LOCK_NB)) { char b[32] = ""; if (pread(lockfd, b, 31, 0) > 0 && atoi(b) > 1) kill(atoi(b), stay ? SIGTERM : reverse ? SIGUSR2 : SIGUSR1); return 0; }      // already open: one step further
    sigset_t ss; sigemptyset(&ss); sigaddset(&ss, SIGTERM); sigaddset(&ss, SIGINT); sigaddset(&ss, SIGCHLD); sigaddset(&ss, SIGUSR1); sigaddset(&ss, SIGUSR2); sigprocmask(SIG_BLOCK, &ss, NULL); int sfd = signalfd(-1, &ss, SFD_CLOEXEC | SFD_NONBLOCK);
    char b[32]; int bl = snprintf(b, sizeof b, "%d", getpid()); if (ftruncate(lockfd, 0) || pwrite(lockfd, b, bl, 0) < 0) {}
    alarm(30);                                   // last resort: if this program ever hangs, the system ends it and the keyboard is free
    int evfd = hsock(".socket2.sock"); if (evfd >= 0) fcntl(evfd, F_SETFL, O_NONBLOCK);
    snprintf(lastfile, sizeof lastfile, "%s.last", p); active = active_addr(); load_windows(); if (!nw) return 0;
    if (active) repair_order();
    for (int i = 0; i < nw; i++) shape_win(&win_[i]);
    int first = nw > 1 && win_[0].addr == active ? (reverse ? nw - 1 : 1) : 0; pos = target = first;
    dpy = wl_display_connect(NULL); if (!dpy) die("no Wayland display"); xc = xkb_context_new(0); wl_registry_add_listener(wl_display_get_registry(dpy), &reg_l, NULL); wl_display_roundtrip(dpy); if (!comp || !shell || !shm || !seat) die("compositor lacks layer-shell"); wl_display_roundtrip(dpy);
    surf = wl_compositor_create_surface(comp); layer = zwlr_layer_shell_v1_get_layer_surface(shell, surf, NULL, 3, "magellan-windows"); zwlr_layer_surface_v1_add_listener(layer, &ls_l, NULL); zwlr_layer_surface_v1_set_anchor(layer, 15); zwlr_layer_surface_v1_set_exclusive_zone(layer, -1); zwlr_layer_surface_v1_set_keyboard_interactivity(layer, testing ? 0 : 1);
    struct wl_region *none = wl_compositor_create_region(comp); wl_surface_set_input_region(surf, none); wl_region_destroy(none);      // the mouse stays with the windows until the strip is visible
    if (inhibitor && !testing) zwp_keyboard_shortcuts_inhibit_manager_v1_inhibit_shortcuts(inhibitor, surf, seat);     // Super+Q, Super+arrows reach the switcher, not Hyprland, while it is open
    wl_surface_commit(surf); while (!configured) if (wl_display_dispatch(dpy) < 0) die("display closed");
    int m = memfd_create("dot", MFD_CLOEXEC); if (ftruncate(m, 4)) die("no memory"); struct wl_shm_pool *pool = wl_shm_create_pool(shm, m, 4); struct wl_buffer *dot = wl_shm_pool_create_buffer(pool, 0, 1, 1, 4, WL_SHM_FORMAT_ARGB8888);     // one invisible pixel takes the keyboard before graphics start
    wl_surface_attach(surf, dot, 0, 0); wl_surface_commit(surf);
    if (!stay) {
        while (!havemods && now() - t0 < .35) wait_events(-1, .35 - (now() - t0));
        if (!havemods) { if (entered) { wl_display_roundtrip(dpy); } if (!havemods) die("the keyboard was not handed over"); }
        if (!held) { choose(); goto out; }
    }
    lastinput = now(); if (FT_Init_FreeType(&ft)) die("no freetype"); egl_init();
    double shown = 0, tnext = 0; int tstep = 0, tsteps = getenv("MW_STEPS") ? atoi(getenv("MW_STEPS")) : 24; double showat = stay ? t0 : t0 + HOLD;
    for (;;) {
        double n = now(); alarm(30);
        if (!stay && !held && !closing) { choose(); dirty = true; if (!shown) break; }
        if (!closing && n - lastinput > (stay ? 60 : 20)) { cancel(); dirty = true; }          // a key release that never arrived
        if (closing && !shown) break;
        if (testing && shown && n - shown > .5 && n > tnext && !closing) { if (tstep < tsteps) { spin(1); tnext = n + (tsteps < 4 ? .1 : .09 + .16 * (tstep % 5 == 0)); lastinput = n; } else if (tstep == tsteps) tnext = n + .6; else { if (shotfile) { draw(); glFinish(); shot(shotfile); } cancel(); } tstep++; dirty = true; }
        if (rep_key && n >= rep_next) { press(rep_key); rep_next = now() + 1.0 / (rep_rate > 0 && rep_rate < 14 ? rep_rate : 14); }
        double cap = capture_tick(); bool show = shown || n >= showat;
        if (dirty && !waiting && show) {
            if (!shown && !testing) wl_surface_set_input_region(surf, NULL);
            double dt = lastframe ? fmin(n - lastframe, .035) : 1 / 144.0; lastframe = n; dirty = step(dt); draw(); struct wl_callback *cb = wl_surface_frame(surf); wl_callback_add_listener(cb, &frame_l, NULL); waiting = true; if (testing && niv < 4096) work[niv] = now() - n;
            eglSwapBuffers(ed, es); if (!shown) { shown = now(); if (testing || getenv("MW_TIME")) fprintf(stderr, "strip visible %.0f ms after start\n", (shown - t0) * 1e3); }
            if (closing && openv <= 0) break;
        }
        if (!dirty) { lastframe = 0; prevcb = 0; }
        while (wl_display_prepare_read(dpy)) wl_display_dispatch_pending(dpy);
        if ((dirty && !waiting && show) || (!stay && !held && !closing)) { wl_display_cancel_read(dpy); continue; }
        double to = fmin(cap, 5); if (!show) to = fmin(to, showat - now()); if (testing) to = fmin(to, .003); if (rep_key) to = fmin(to, rep_next - now());
        wl_display_flush(dpy); struct pollfd pf[] = {{wl_display_get_fd(dpy), POLLIN, 0}, {sfd, POLLIN, 0}, {evfd, POLLIN, 0}}; poll(pf, 3, to <= 0 ? 0 : (int)(to * 1000) + 1);
        if (pf[0].revents & POLLIN) { if (wl_display_read_events(dpy) < 0) break; } else wl_display_cancel_read(dpy);
        if (pf[0].revents & (POLLERR | POLLHUP)) break;
        wl_display_dispatch_pending(dpy);
        struct signalfd_siginfo si; while (read(sfd, &si, sizeof si) == sizeof si) {
            if (si.ssi_signo == SIGUSR1 || si.ssi_signo == SIGUSR2) { if (!closing) spin(si.ssi_signo == SIGUSR1 ? 1 : -1); lastinput = now(); }
            else if (si.ssi_signo == SIGCHLD) { while (waitpid(-1, NULL, WNOHANG) > 0) {} for (int i = 0; i < nw; i++) if (!win_[i].icon && win_[i].iconasked) win_[i].icon = icon_load(win_[i].cls); }
            else cancel();
            dirty = true;
        }
        if (pf[2].revents) {
            char e[8192]; ssize_t k; bool look = false; while ((k = read(evfd, e, sizeof e - 1)) > 0) { e[k] = 0; if (strstr(e, "openwindow>>") || strstr(e, "closewindow>>") || strstr(e, "windowtitle") || strstr(e, "movewindow")) look = true; } if (k == 0) { close(evfd); evfd = -1; }
            if (look && !closing && load_windows()) { for (int i = 0; i < nw; i++) if (!win_[i].wide) shape_win(&win_[i]); settle_target(); if (closing) { closing = false; cancel(); } dirty = true; }
        }
    }
out:
    if (testing) {
        double s = 0, w = 0; int late = 0; for (int i = 0; i < niv; i++) { s += ival[i]; w += work[i]; } int q = niv; double med; qsort(ival, q, sizeof *ival, cmp); med = q ? ival[q / 2] : 0; for (int i = 0; i < q; i++) if (ival[i] > 1.5 * med) late++;
        if (q) { qsort(work, q, sizeof *work, cmp); printf("windows %d, frames %d: avg %.2f p99 %.2f worst %.2f ms, late %d; own work avg %.2f worst %.2f ms; pictures taken %ld, failed %ld\nGPU %s\n", nw, q, s / q * 1e3, ival[q * 99 / 100] * 1e3, ival[q - 1] * 1e3, late, w / q * 1e3, work[q - 1] * 1e3, ncaps, nfail, glGetString(GL_RENDERER)); }
        char r[4096]; FILE *f = fopen("/proc/self/smaps_rollup", "r"); while (f && fgets(r, sizeof r, f)) if (!strncmp(r, "Pss:", 4)) fputs(r, stdout);
        char fi[64]; snprintf(fi, sizeof fi, "/proc/self/fdinfo/%d", drmfd); f = fopen(fi, "r"); while (f && fgets(r, sizeof r, f)) if (strstr(r, "drm-memory-vram") || strstr(r, "drm-memory-gtt")) fputs(r, stdout);
        fflush(stdout);
    }
    unmap();
    // Closing the strip can hand focus to the window under the mouse, a moment later; put it right unless the switcher was opened again.
    uint64_t want = chosen ? chosen : active; int lk = open(p, O_RDWR | O_CLOEXEC);
    for (int i = 0; want && i < 4 && !testing; i++) {
        if (i) usleep(25000);
        char o[32] = ""; if (lk < 0 || pread(lk, o, 31, 0) < 1 || atoi(o) != getpid()) break;      // a newer press has taken over
        uint64_t a = active_addr(); if (a == want) { if (chosen) remember(chosen, active); continue; }
        char *c = hypr("j/clients"), k[32]; snprintf(k, sizeof k, "\"0x%lx\"", (unsigned long)want); if (!c || !strstr(c, k)) break;
        if (getenv("MW_TIME")) fprintf(stderr, "refocus at check %d\n", i);
        focus(want);
    }
    _exit(0);
}
