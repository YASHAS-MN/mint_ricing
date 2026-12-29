// Slanted wallpaper picker for Hyprland + Noctalia.
// One position value drives everything; it draws only while something moves.
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/signalfd.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <jpeglib.h>
#include <wayland-client.h>
#include <wayland-egl.h>
#include <xkbcommon/xkbcommon.h>
#include "cursor-shape.h"
#include "layer-shell.h"

// Look, in pixels at 1080p. Everything scales with screen height.
#define WIDE 600.0f      // open slice
#define NARROW 205.0f    // folded slice
#define TALL 428.0f      // open slice height
#define SHORT 415.0f     // folded slice height
#define GAP 10.0f
#define SLANT 0.32f      // sideways lean per pixel of height
#define CENTER 0.51f     // strip center, share of screen height
#define SPRING 21.0      // higher = snappier; settles in about 0.3 s
#define IMG_W 776
#define IMG_H 436
#define PRELOAD 7
#define MAXTEX 20
#define MAXQ 64

typedef struct { int bucket; float avg[3]; char key[41]; char *path; } Item;
static Item *items; static int nitems;
static int *view, nview;               // filtered list -> items
static char cachedir[512], home[256], selfdir[512];

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float lerp(float a, float b, float t) { return a + (b - a) * t; }
static int mod(int a, int n) { int r = a % n; return r < 0 ? r + n : r; }

// ---------- index ----------
static void load_index(void) {
    char p[600]; snprintf(p, sizeof p, "%s/index", cachedir);
    FILE *f = fopen(p, "rb"); char *line = NULL; size_t cap = 0; ssize_t len; int room = 0;
    for (int i = 0; i < nitems; i++) free(items[i].path);
    nitems = 0;
    if (!f) return;
    while ((len = getline(&line, &cap, f)) > 0) {
        if (line[len - 1] == '\n') line[--len] = 0;
        int b, off = 0; unsigned rgb; char key[41];
        if (sscanf(line, "%d\t%6x\t%40[0-9a-f]%n", &b, &rgb, key, &off) != 3 || line[off] != '\t') continue;
        if (nitems == room) items = realloc(items, (room = room ? room * 2 : 128) * sizeof *items);
        Item *it = &items[nitems++];
        it->bucket = b; strcpy(it->key, key); it->path = strdup(line + off + 1);
        for (int c = 0; c < 3; c++) it->avg[c] = ((rgb >> (16 - 8 * c)) & 255) / 255.0f;
    }
    free(line); fclose(f);
}

// ---------- async JPEG decoding ----------
typedef struct { char key[41]; unsigned char *px; } Job;
static Job queue[MAXQ], done[MAXQ]; static int nqueue, ndone;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int wakefd;
struct jerr { struct jpeg_error_mgr m; jmp_buf j; };
static void jfail(j_common_ptr c) { longjmp(((struct jerr *)c->err)->j, 1); }
static void jquiet(j_common_ptr c) { (void)c; }

static unsigned char *decode(const char *key) {
    char p[600]; snprintf(p, sizeof p, "%s/%s.jpg", cachedir, key);
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    unsigned char *volatile px = malloc(IMG_W * IMG_H * 4);
    struct jpeg_decompress_struct c; struct jerr e;
    c.err = jpeg_std_error(&e.m); e.m.error_exit = jfail; e.m.output_message = jquiet;
    if (setjmp(e.j)) { free(px); px = NULL; goto out; }
    jpeg_create_decompress(&c); jpeg_stdio_src(&c, f); jpeg_read_header(&c, TRUE);
    c.out_color_space = JCS_EXT_RGBX;
    if (c.image_width != IMG_W || c.image_height != IMG_H) longjmp(e.j, 1);
    jpeg_start_decompress(&c);
    while (c.output_scanline < c.output_height) { JSAMPROW r = px + c.output_scanline * IMG_W * 4; jpeg_read_scanlines(&c, &r, 1); }
    jpeg_finish_decompress(&c);
out:
    jpeg_destroy_decompress(&c); fclose(f); return px;
}
static void *worker(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&mu);
        while (!nqueue || ndone >= 6) pthread_cond_wait(&cv, &mu);   // never pile up decoded images
        Job j = queue[0]; memmove(queue, queue + 1, --nqueue * sizeof *queue);
        pthread_mutex_unlock(&mu);
        j.px = decode(j.key);
        pthread_mutex_lock(&mu); if (ndone < MAXQ) done[ndone++] = j; else free(j.px); pthread_mutex_unlock(&mu);
        uint64_t one = 1; if (write(wakefd, &one, 8) < 0) {}
    }
    return NULL;
}

// ---------- textures ----------
typedef struct { char key[41]; GLuint tex; int state; double since; unsigned used; } Tex;   // 0 free 1 loading 2 ready 3 failed
static Tex tex[MAXTEX]; static unsigned stamp;
static Tex *find_tex(const char *key) { for (int i = 0; i < MAXTEX; i++) if (tex[i].state && !strcmp(tex[i].key, key)) return &tex[i]; return NULL; }
static Tex *want_tex(const char *key) {
    Tex *t = find_tex(key); if (t) { t->used = stamp; return t; }
    Tex *best = NULL;
    for (int i = 0; i < MAXTEX; i++) {
        if (!tex[i].state) { best = &tex[i]; break; }
        if (tex[i].state != 1 && tex[i].used != stamp && (!best || tex[i].used < best->used)) best = &tex[i];
    }
    if (!best) return NULL;
    strcpy(best->key, key); best->state = 1; best->used = stamp;
    return best;
}

// ---------- GL ----------
static const char *VS = "#version 300 es\nuniform vec4 rect;uniform vec2 screen;out vec2 p;void main(){vec2 q=vec2(gl_VertexID&1,gl_VertexID>>1);p=(q-.5)*rect.zw;vec2 s=rect.xy+q*rect.zw;gl_Position=vec4(s.x/screen.x*2.-1.,1.-s.y/screen.y*2.,0,1);}";
static const char *FS_SLICE = "#version 300 es\nprecision highp float;in vec2 p;out vec4 o;uniform vec2 size;uniform float slant;uniform vec4 fill;uniform float mixv;uniform vec2 img;uniform sampler2D t;"
    "void main(){float dx=(abs(p.x+slant*p.y)-size.x*.5)/sqrt(1.+slant*slant);float dy=abs(p.y)-size.y*.5;float a=clamp(.5-dx,0.,1.)*clamp(.5-dy,0.,1.);if(a<=0.)discard;"
    "vec3 c=fill.rgb;if(mixv>0.)c=mix(c,texture(t,p/img+.5).rgb,mixv);o=vec4(c,1.)*(a*fill.a);}";
static const char *FS_BOX = "#version 300 es\nprecision highp float;in vec2 p;out vec4 o;uniform vec2 size;uniform float rad;uniform float ring;uniform vec4 fill;"
    "void main(){vec2 q=abs(p)-size*.5+rad;float d=length(max(q,0.))+min(max(q.x,q.y),0.)-rad;if(ring>0.)d=abs(d+ring*.5)-ring*.5;o=vec4(fill.rgb,1.)*(clamp(.5-d,0.,1.)*fill.a);}";
static const char *FS_GLYPH = "#version 300 es\nprecision highp float;in vec2 p;out vec4 o;uniform vec2 size;uniform vec4 uv;uniform vec4 fill;uniform sampler2D t;"
    "void main(){o=vec4(fill.rgb,1.)*(texture(t,uv.xy+(p/size+.5)*uv.zw).r*fill.a);}";
static GLuint prog[3], atlas; static GLint U[3][12];
static const char *UN[] = {"rect", "screen", "size", "slant", "fill", "mixv", "img", "t", "rad", "ring", "uv"};
enum { RECT, SCREEN, SIZE, SLANTU, FILL, MIXV, IMG, TEX, RAD, RING, UV };
static struct { float x, y, w, h, ox, oy, adv; } glyph[128]; static int aw, ah;

static GLuint shader(GLenum k, const char *s) {
    GLuint h = glCreateShader(k); glShaderSource(h, 1, &s, NULL); glCompileShader(h);
    GLint ok; glGetShaderiv(h, GL_COMPILE_STATUS, &ok);
    if (!ok) { char b[1024]; glGetShaderInfoLog(h, sizeof b, NULL, b); fprintf(stderr, "shader: %s\n", b); exit(1); }
    return h;
}
static void gl_init(void) {
    const char *fs[] = {FS_SLICE, FS_BOX, FS_GLYPH};
    GLuint v = shader(GL_VERTEX_SHADER, VS), vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    for (int i = 0; i < 3; i++) {
        prog[i] = glCreateProgram(); glAttachShader(prog[i], v); glAttachShader(prog[i], shader(GL_FRAGMENT_SHADER, fs[i])); glLinkProgram(prog[i]);
        for (int u = 0; u < 11; u++) U[i][u] = glGetUniformLocation(prog[i], UN[u]);
    }
    glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    char p[600]; snprintf(p, sizeof p, "%s/atlas", cachedir); FILE *f = fopen(p, "rb"); int n;
    if (!f) return;
    if (fscanf(f, "%d %d %d", &aw, &ah, &n) == 3 && aw * ah < 1 << 22) {
        for (int i = 0; i < n; i++) { int c; float g[7]; if (fscanf(f, "%d %f %f %f %f %f %f %f", &c, g, g+1, g+2, g+3, g+4, g+5, g+6) == 8 && c >= 0 && c < 128) memcpy(&glyph[c], g, sizeof g); }
        fgetc(f); unsigned char *b = calloc(1, aw * ah); if (fread(b, 1, aw * ah, f)) {}
        glGenTextures(1, &atlas); glBindTexture(GL_TEXTURE_2D, atlas); glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, aw, ah, 0, GL_RED, GL_UNSIGNED_BYTE, b);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        free(b);
    }
    fclose(f);
}
static bool upload(int limit) {            // returns true if more are waiting
    for (int k = 0; k < limit; k++) {
        pthread_mutex_lock(&mu);
        if (!ndone) { pthread_mutex_unlock(&mu); return false; }
        Job j = done[0]; memmove(done, done + 1, --ndone * sizeof *done);
        pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu);
        Tex *t = find_tex(j.key);
        if (t && t->state == 1) {
            if (j.px) {
                bool fresh = !t->tex;
                if (fresh) glGenTextures(1, &t->tex);
                glBindTexture(GL_TEXTURE_2D, t->tex);
                if (fresh) {
                    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, IMG_W, IMG_H);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                }
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, IMG_W, IMG_H, GL_RGBA, GL_UNSIGNED_BYTE, j.px);
                t->state = 2; t->since = now();
            } else t->state = 3;
        }
        free(j.px);
    }
    pthread_mutex_lock(&mu); bool more = ndone > 0; pthread_mutex_unlock(&mu); return more;
}

// ---------- state ----------
static int W = 1920, H = 1080; static float S = 1;
static double pos, target, vel, openv, swapv = 1, searchv, labelv;   // 0..1 animations
static bool closing, finger, searching; static int filter, nextfilter = -1; static char query[64], nextquery[64]; static double lastfinger;
static const char *NAMES[] = {"All", "Red", "Orange", "Yellow", "Green", "Blue", "Purple", "Pink", "Gray"};
static const float SW[9][3] = {{0}, {1,.27,.04}, {1,.62,.04}, {1,.85,.05}, {.18,.80,.25}, {.12,.55,.98}, {.52,.18,.86}, {1,.40,.70}, {.66,.66,.66}};
static int count[9];

static bool wraps(void) { return nview >= 12; }
static int slot_item(int s) { if (!nview) return -1; if (wraps()) return view[mod(s, nview)]; return s >= 0 && s < nview ? view[s] : -1; }
static void clamp_target(void) { if (!wraps()) target = nview ? fmin(fmax(target, 0), nview - 1) : 0; }

static void build_view(const char *keep) {
    view = realloc(view, (nitems + 1) * sizeof *view); nview = 0; memset(count, 0, sizeof count);
    for (int i = 0; i < nitems; i++) {
        const char *b = strrchr(items[i].path, '/'); if (b) while (b > items[i].path && b[-1] != '/') b--; else b = items[i].path;     // folder/name, so a folder name finds all of it
        if (query[0] && !strcasestr(b, query)) continue;
        count[0]++; if (items[i].bucket > 0 && items[i].bucket < 9) count[items[i].bucket]++;
        if (!filter || items[i].bucket == filter) view[nview++] = i;
    }
    int at = 0;
    if (keep) for (int i = 0; i < nview; i++) if (!strcmp(items[view[i]].path, keep)) { at = i; break; }
    pos = target = at; vel = 0;
}

// Left edge and width of a slot, in 1080p units relative to the screen center.
static void place(int s, float *x, float *w, float *t) {
    int k = (int)floor(pos); float f = pos - k;
    float open = clampf(1 - fabsf((float)(s - pos)), 0, 1);
    float left = -WIDE / 2 - f * (NARROW + GAP);
    float wk = lerp(WIDE, NARROW, f), wn = lerp(NARROW, WIDE, f);
    if (s < k) *x = left - (k - s) * (NARROW + GAP);
    else if (s == k) *x = left;
    else *x = left + wk + GAP + (s == k + 1 ? 0 : wn + GAP + (s - k - 2) * (NARROW + GAP));
    *w = lerp(NARROW, WIDE, open); *t = open;
}
static float ease_out(float t) { t = 1 - clampf(t, 0, 1); return 1 - t * t * t; }

// ---------- drawing ----------
static void box(float x, float y, float w, float h, float r, float ring, const float *c, float a) {
    glUseProgram(prog[1]); glUniform2f(U[1][SCREEN], W, H); glUniform4f(U[1][RECT], x - 1, y - 1, w + 2, h + 2); glUniform2f(U[1][SIZE], w, h);
    glUniform1f(U[1][RAD], r); glUniform1f(U[1][RING], ring); glUniform4f(U[1][FILL], c[0] * 1, c[1], c[2], a); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
static float put(int c, float x, float y, float a, float scale) {
    if (c < 0 || c > 127 || !glyph[c].adv) return 0;
    float w = glyph[c].w * scale, h = glyph[c].h * scale;
    glUniform4f(U[2][RECT], x + glyph[c].ox * scale, y + glyph[c].oy * scale, w, h); glUniform2f(U[2][SIZE], w, h);
    glUniform4f(U[2][UV], glyph[c].x / aw, glyph[c].y / ah, glyph[c].w / aw, glyph[c].h / ah); glUniform4f(U[2][FILL], .93, .92, .96, a);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); return glyph[c].adv * scale;
}
static void glyphs(void) { glUseProgram(prog[2]); glUniform2f(U[2][SCREEN], W, H); glBindTexture(GL_TEXTURE_2D, atlas); }

typedef struct { float x, y, w, h, label, all, sw, step, size, find; } Pill;
static bool labelled(void) { return (nextfilter >= 0 ? nextfilter : filter) || searching || query[0]; }
static Pill pill(void) {
    Pill p; float ex = (lerp(0, 78, labelv) + 140 * searchv) * S;    // the label only takes room when there is one
    p.h = 50 * S; p.w = 464 * S + ex; p.x = roundf(W / 2.0f - p.w / 2); p.y = roundf(H * CENTER - TALL / 2 * S - 25 * S - p.h);
    p.label = p.x + 20 * S; p.all = p.x + 19 * S + ex; p.sw = p.x + 62 * S + ex; p.step = 44 * S; p.size = 32 * S; p.find = p.sw + 8 * p.step - 2 * S; return p;
}
static void draw(void) {
    double T = now(); S = H / 1080.0f;
    glViewport(0, 0, W, H); glClearColor(0, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT);
    float e = ease_out(openv * 1.35f), alpha = closing ? openv : e, pa = closing ? openv : clampf((openv - .35f) / .65f, 0, 1);
    float settle = closing ? 0 : (1 - e) * 22 * S;          // the strip drops into place as it appears
    glUseProgram(prog[0]); glUniform2f(U[0][SCREEN], W, H); glUniform1f(U[0][SLANTU], SLANT); glActiveTexture(GL_TEXTURE0);
    int c = (int)lround(pos);
    for (int o = 0; o <= 14; o++) for (int side = o ? -1 : 1; side <= 1; side += 2) {
        int s = c + side * o, it = slot_item(s); if (it < 0) continue;
        float x, w, t; place(s, &x, &w, &t);
        // Filter change: collapse to the bottom edge, then slide in and grow. Far slices lag a little.
        float far = clampf(fabsf((float)(s - pos)) / 5, 0, 1), grow = 1, a0 = alpha, slide = 0;
        if (swapv < 0) { float q = clampf((-swapv - far * .3f) / .7f, 0, 1); q = q * q * (3 - 2 * q); grow = 1 - .92f * q; a0 *= 1 - q; }
        else if (swapv < 1) { float q = ease_out((swapv - far * .3f) / .7f); grow = lerp(.25f, 1, q); a0 *= q; slide = (1 - q) * 210 * S; }
        float full = lerp(SHORT, TALL, t) * S, h = full * grow, cy = roundf(H * CENTER) - settle + (full - h) / 2;
        w *= S; x = W / 2.0f + x * S + slide - SLANT * (full - h) / 2;
        float bw = w + SLANT * h + 2; if (x - SLANT * h > W || x + w + SLANT * h < 0) continue;
        float cx = x + w / 2; Tex *tx = find_tex(items[it].key); float m = tx && tx->state == 2 ? clampf((T - tx->since) / .14, 0, 1) : 0;
        float *a = items[it].avg;
        glUniform4f(U[0][RECT], cx - bw / 2, cy - h / 2 - 1, bw, h + 2); glUniform2f(U[0][SIZE], w, h);
        glUniform4f(U[0][FILL], a[0], a[1], a[2], a0); glUniform1f(U[0][MIXV], m);
        glUniform2f(U[0][IMG], (float)IMG_W / IMG_H * full, full);
        if (m > 0) glBindTexture(GL_TEXTURE_2D, tx->tex);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    Pill p = pill(); int f = nextfilter >= 0 ? nextfilter : filter; const float dark[] = {.075, .072, .09}, light[] = {.95, .94, .98};
    box(p.x, p.y, p.w, p.h, 14 * S, 0, dark, .86f * pa);
    for (int i = 1; i < 9; i++) {
        float x = p.sw + (i - 1) * p.step, y = p.y + (p.h - p.size) / 2;
        box(x, y, p.size, p.size, 9 * S, 0, SW[i], pa * (count[i] ? 1 : .22f));
        if (f == i) box(x - 4 * S, y - 4 * S, p.size + 8 * S, p.size + 8 * S, 12 * S, 1.6f * S, light, pa * .9f);
    }
    if (!f) box(p.all - 6 * S, p.y + p.h / 2 - 17 * S, 34 * S, 34 * S, 10 * S, 1.6f * S, light, pa * .8f);
    glyphs(); float base = p.y + p.h / 2 + 6 * S, x = p.label;
    const char *txt = searching ? nextquery : (query[0] && !f ? query : f ? NAMES[f] : ""); size_t len = strlen(txt), room = searching ? 21 : 8;
    if (searching && !len) for (const char *g = "file name"; *g; g++) x += put(*g, x, base, .38f * pa * searchv, S);
    else for (const char *g = txt + (searching && len > room ? len - room : 0); *g && (searching || (size_t)(g - txt) < room); g++) x += put(*g, x, base, .92f * pa * labelv, S);
    put(1, p.all, p.y + p.h / 2 - 11 * S, (f ? .55f : .95f) * pa, S); put(2, p.find, p.y + p.h / 2 - 11 * S, (searching ? .95f : .7f) * pa, S);
    if (searching) box((len ? x : p.label) + (len ? 2 * S : -3 * S), p.y + 15 * S, 1.6f * S, p.h - 30 * S, .8f * S, 0, light, .8f * pa);
}
static void request(void) {              // nearest first; forget work that scrolled away
    stamp++; pthread_mutex_lock(&mu);
    for (int i = 0; i < nqueue; i++) { Tex *t = find_tex(queue[i].key); if (t) t->state = 0; }
    nqueue = 0; int c = (int)lround(pos), ahead = vel > 1 ? 2 : vel < -1 ? -2 : 0;
    // mark everything still needed first, so it is never evicted
    for (int o = -PRELOAD; o <= PRELOAD; o++) { int it = slot_item(c + ahead + o); if (it >= 0) { Tex *t = find_tex(items[it].key); if (t) t->used = stamp; } }
    for (int o = 0; o <= PRELOAD; o++) for (int s = o ? -1 : 1; s <= 1; s += 2) {
        int it = slot_item(c + ahead + s * o); if (it < 0) continue;
        bool had = find_tex(items[it].key) != NULL; Tex *t = want_tex(items[it].key);
        if (t && !had && nqueue < MAXQ) { strcpy(queue[nqueue].key, items[it].key); queue[nqueue++].px = NULL; }
    }
    pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu);
}

// Advances every animation; returns true while something still moves.
static bool step(double dt) {
    bool busy = false; double w = finger ? 45 : SPRING;
    if (finger && now() - lastfinger > .12) { finger = false; target = round(target); clamp_target(); }
    double d = pos - target;
    if (fabs(d) > .0006 || fabs(vel) > .01) {           // exact critically damped spring, any frame rate
        double b = vel + w * d, ex = exp(-w * dt); pos = target + (d + b * dt) * ex; vel = (vel - w * b * dt) * ex; busy = true;
    } else { pos = target; vel = 0; }
    if (finger) busy = true;
    if (closing) { openv -= dt / .07; if (openv < 0) openv = 0; busy = true; }
    else if (openv < 1) { openv = fmin(1, openv + dt / .26); busy = true; }
    if (nextfilter >= 0) {                              // slide out, swap the list, slide in
        if (swapv == 1) swapv = 0;
        swapv -= dt / .22; busy = true;
        if (swapv <= -1) {
            int it = slot_item((int)lround(pos)); char *keep = it >= 0 ? strdup(items[it].path) : NULL;
            filter = nextfilter; nextfilter = -1; strcpy(query, nextquery); build_view(keep); free(keep); swapv = 0;
        }
    } else if (swapv < 1) { swapv = fmin(1, swapv + dt / .32); busy = true; }
    double sg = searching ? 1 : 0; if (searchv != sg) { searchv += (sg - searchv) * (1 - exp(-dt * 20)); if (fabs(sg - searchv) < .004) searchv = sg; busy = true; }
    double lg = labelled(); if (labelv != lg) { labelv += (lg - labelv) * (1 - exp(-dt * 20)); if (fabs(lg - labelv) < .004) labelv = lg; busy = true; }
    double T = now(); for (int i = 0; i < MAXTEX; i++) if (tex[i].state == 2 && T - tex[i].since < .16) busy = true;
    return busy;
}

// ---------- actions ----------
static pid_t setter; static bool dry;
static void spin(double d) { target = round(target) + d; finger = false; clamp_target(); }
static void set_filter(int f) { if (f && !count[f]) return; nextfilter = f == filter && f ? 0 : f; }
static void apply(void) {
    int it = slot_item((int)lround(target)); if (it < 0 || closing) return;
    if (dry) printf("apply item %d\n", it);
    else if (!(setter = fork())) {
        setsid(); int n = open("/dev/null", O_RDWR); dup2(n, 1); dup2(n, 2);
        sigset_t none; sigemptyset(&none); sigprocmask(SIG_SETMASK, &none, NULL);
        pid_t c = fork(); if (!c) { execlp("noctalia", "noctalia", "msg", "wallpaper-set", items[it].path, NULL); _exit(127); }
        int st = 1; waitpid(c, &st, 0);
        if (st) execlp("notify-send", "notify-send", "Wallpaper", "Noctalia could not set that wallpaper.", NULL);
        _exit(0);
    }
    closing = true;
}
static void key(xkb_keysym_t k, const char *text) {
    if (searching) {
        size_t n = strlen(nextquery);
        if (k == XKB_KEY_Escape) { searching = false; nextquery[0] = 0; nextfilter = nextfilter >= 0 ? nextfilter : filter; return; }
        if (k == XKB_KEY_BackSpace) { while (n && (nextquery[n - 1] & 0xC0) == 0x80) n--; if (n) nextquery[n - 1] = 0; nextfilter = nextfilter >= 0 ? nextfilter : filter; return; }
        if (text && (unsigned char)text[0] >= 32 && text[0] != 127 && n + strlen(text) < sizeof nextquery - 1) { strcat(nextquery, text); nextfilter = nextfilter >= 0 ? nextfilter : filter; return; }
    }
    switch (k) {
    case XKB_KEY_Right: case XKB_KEY_Down: case XKB_KEY_l: spin(1); break;
    case XKB_KEY_Left: case XKB_KEY_Up: case XKB_KEY_h: spin(-1); break;
    case XKB_KEY_Page_Down: spin(5); break; case XKB_KEY_Page_Up: spin(-5); break;
    case XKB_KEY_Home: spin(-mod((int)lround(target), nview ? nview : 1)); break;
    case XKB_KEY_End: if (nview) spin(nview - 1 - mod((int)lround(target), nview)); break;
    case XKB_KEY_r: if (nview > 1) { int d = 1 + rand() % (nview - 1), at = mod((int)lround(target), nview); if (wraps()) spin(d > nview / 2 ? d - nview : d); else spin(mod(at + d, nview) - at); } break;
    case XKB_KEY_slash: searching = true; break;
    case XKB_KEY_0: set_filter(0); break;
    case XKB_KEY_1: case XKB_KEY_2: case XKB_KEY_3: case XKB_KEY_4: case XKB_KEY_5: case XKB_KEY_6: case XKB_KEY_7: case XKB_KEY_8: set_filter(k - XKB_KEY_0); break;
    case XKB_KEY_Return: case XKB_KEY_KP_Enter: apply(); break;
    case XKB_KEY_Escape: case XKB_KEY_q: closing = true; break;
    }
}
static void click(float mx, float my) {
    Pill p = pill();
    if (mx >= p.x && mx <= p.x + p.w && my >= p.y && my <= p.y + p.h) {
        if (mx >= p.find - 8 * S) { if (searching) key(XKB_KEY_Escape, NULL); else searching = true; }
        else if (mx >= p.sw - 6 * S) set_filter(1 + (int)clampf((mx - p.sw + 6 * S) / p.step, 0, 7));
        else if (mx >= p.all - 10 * S) set_filter(0);
        return;
    }
    float dy = my - roundf(H * CENTER), ux = (mx + SLANT * dy - W / 2.0f) / S;
    int c = (int)lround(pos);
    for (int s = c - 14; s <= c + 14; s++) {
        float x, w, t; place(s, &x, &w, &t); if (slot_item(s) < 0) continue;
        if (ux >= x && ux <= x + w && fabsf(dy) <= lerp(SHORT, TALL, t) / 2 * S) { if (s == lround(target)) apply(); else { target = s; finger = false; } return; }
    }
    closing = true;
}

// ---------- wayland ----------
static struct wl_display *dpy; static struct wl_compositor *comp; static struct zwlr_layer_shell_v1 *shell; static struct wl_seat *seat; static struct wp_cursor_shape_manager_v1 *shapes;
static struct wl_surface *surf; static struct wl_egl_window *win; static struct zwlr_layer_surface_v1 *layer; static struct wl_pointer *ptr; static struct wl_keyboard *kbd;
static EGLDisplay ed; static EGLContext ctx; static EGLSurface es; static EGLConfig cfg;
static struct xkb_context *xc; static struct xkb_keymap *xm; static struct xkb_state *xs;
static bool configured, waiting, dirty = true, testing; static double lastframe; static float px, py;
static int rep_rate = 25, rep_delay = 300; static uint32_t rep_key; static double rep_next;
static double ax; static int ax120; static bool axfinger, axstop;
static double ival[8192], work[8192]; static int niv; static double prevcb;

static void nop() {}
static void frame_done(void *d, struct wl_callback *cb, uint32_t t) {
    (void)d; (void)t; wl_callback_destroy(cb); waiting = false; double n = now();
    if (testing && prevcb && niv < 8192) ival[niv++] = n - prevcb;
    prevcb = n;
}
static const struct wl_callback_listener frame_l = {frame_done};
static void ls_conf(void *d, struct zwlr_layer_surface_v1 *l, uint32_t serial, uint32_t w, uint32_t h) {
    (void)d; zwlr_layer_surface_v1_ack_configure(l, serial); if (w && h) { W = w; H = h; } if (win) wl_egl_window_resize(win, W, H, 0, 0); configured = dirty = true;
}
static void ls_closed(void *d, struct zwlr_layer_surface_v1 *l) { (void)d; (void)l; exit(0); }
static const struct zwlr_layer_surface_v1_listener ls_l = {ls_conf, ls_closed};

static void p_enter(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y) {
    (void)d; (void)s; px = wl_fixed_to_double(x); py = wl_fixed_to_double(y);
    if (shapes) { struct wp_cursor_shape_device_v1 *c = wp_cursor_shape_manager_v1_get_pointer(shapes, p); wp_cursor_shape_device_v1_set_shape(c, serial, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT); wp_cursor_shape_device_v1_destroy(c); }
}
static void p_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y) { (void)d; (void)p; (void)t; px = wl_fixed_to_double(x); py = wl_fixed_to_double(y); }
static void p_button(void *d, struct wl_pointer *p, uint32_t s, uint32_t t, uint32_t b, uint32_t st) { (void)d; (void)p; (void)s; (void)t; if (b == BTN_LEFT && st && !closing) { click(px, py); dirty = true; } }
static void p_axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v) { (void)d; (void)p; (void)t; (void)a; ax += wl_fixed_to_double(v); }
static void p_source(void *d, struct wl_pointer *p, uint32_t s) { (void)d; (void)p; axfinger = s != WL_POINTER_AXIS_SOURCE_WHEEL; }
static void p_stop(void *d, struct wl_pointer *p, uint32_t t, uint32_t a) { (void)d; (void)p; (void)t; (void)a; axstop = true; }
static void p_120(void *d, struct wl_pointer *p, uint32_t a, int32_t v) { (void)d; (void)p; (void)a; ax120 += v; }
static void scroll_frame(void) {
    static int acc;
    if (axfinger) {
        if (ax != 0) { finger = true; lastfinger = now(); target += ax / 95; clamp_target(); dirty = true; }
        if (axstop) { finger = false; target = round(target + clampf(vel * .05, -1, 1)); clamp_target(); dirty = true; }
    } else if (ax120) { acc += ax120; int n = acc / 120; if (n) { acc -= n * 120; spin(n); dirty = true; } }
    else if (ax != 0) { spin(ax > 0 ? 1 : -1); dirty = true; }
    ax = 0; ax120 = 0; axstop = false; axfinger = false;
}
static void p_frame(void *d, struct wl_pointer *p) { (void)d; (void)p; scroll_frame(); }
static const struct wl_pointer_listener ptr_l = {.enter = p_enter, .leave = nop, .motion = p_motion, .button = p_button, .axis = p_axis, .frame = p_frame, .axis_source = p_source, .axis_stop = p_stop, .axis_discrete = nop, .axis_value120 = p_120, .axis_relative_direction = nop};

static void press(uint32_t code) { char b[16] = ""; xkb_state_key_get_utf8(xs, code + 8, b, sizeof b); key(xkb_state_key_get_one_sym(xs, code + 8), b); dirty = true; }
static void k_map(void *d, struct wl_keyboard *k, uint32_t f, int fd, uint32_t size) {
    (void)d; (void)k; (void)f; char *m = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (m != MAP_FAILED) { xm = xkb_keymap_new_from_string(xc, m, XKB_KEYMAP_FORMAT_TEXT_V1, 0); if (xm) xs = xkb_state_new(xm); munmap(m, size); } close(fd);
}
static void k_key(void *d, struct wl_keyboard *k, uint32_t s, uint32_t t, uint32_t code, uint32_t st) {
    (void)d; (void)k; (void)s; (void)t; if (!xs || closing) return;
    if (st == 1) { if (xkb_state_mod_name_is_active(xs, XKB_MOD_NAME_LOGO, XKB_STATE_MODS_EFFECTIVE) > 0) return; press(code); if (xkb_keymap_key_repeats(xm, code + 8)) { rep_key = code; rep_next = now() + rep_delay / 1000.0; } }
    else if (st == 0 && code == rep_key) rep_key = 0;
}
static void k_mods(void *d, struct wl_keyboard *k, uint32_t s, uint32_t a, uint32_t b, uint32_t c, uint32_t g) { (void)d; (void)k; (void)s; if (xs) xkb_state_update_mask(xs, a, b, c, 0, 0, g); }
static void k_leave(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *f) { (void)d; (void)k; (void)s; (void)f; rep_key = 0; }
static void k_rep(void *d, struct wl_keyboard *k, int32_t r, int32_t dl) { (void)d; (void)k; rep_rate = r; rep_delay = dl; }
static const struct wl_keyboard_listener kbd_l = {k_map, nop, k_leave, k_key, k_mods, k_rep};
static void s_caps(void *d, struct wl_seat *s, uint32_t c) {
    (void)d;
    if ((c & WL_SEAT_CAPABILITY_POINTER) && !ptr) { ptr = wl_seat_get_pointer(s); wl_pointer_add_listener(ptr, &ptr_l, NULL); }
    if ((c & WL_SEAT_CAPABILITY_KEYBOARD) && !kbd && !testing) { kbd = wl_seat_get_keyboard(s); wl_keyboard_add_listener(kbd, &kbd_l, NULL); }
}
static const struct wl_seat_listener seat_l = {s_caps, nop};
static void reg(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v) {
    (void)d;
    if (!strcmp(i, "wl_compositor")) comp = wl_registry_bind(r, n, &wl_compositor_interface, 4);
    else if (!strcmp(i, "zwlr_layer_shell_v1")) shell = wl_registry_bind(r, n, &zwlr_layer_shell_v1_interface, v < 4 ? v : 4);
    else if (!strcmp(i, "wl_seat") && !seat) { seat = wl_registry_bind(r, n, &wl_seat_interface, v < 8 ? v : 8); wl_seat_add_listener(seat, &seat_l, NULL); }
    else if (!strcmp(i, "wp_cursor_shape_manager_v1")) shapes = wl_registry_bind(r, n, &wp_cursor_shape_manager_v1_interface, 1);
}
static const struct wl_registry_listener reg_l = {reg, nop};

static void die(const char *m) { fprintf(stderr, "magellan-slices: %s\n", m); exit(1); }
static void egl_init(void) {
    if (!access("/usr/share/glvnd/egl_vendor.d/50_mesa.json", R_OK)) setenv("__EGL_VENDOR_LIBRARY_FILENAMES", "/usr/share/glvnd/egl_vendor.d/50_mesa.json", 0);   // leave the NVIDIA card asleep
    ed = eglGetPlatformDisplay(EGL_PLATFORM_WAYLAND_KHR, dpy, NULL); if (!eglInitialize(ed, NULL, NULL)) die("no EGL");
    eglBindAPI(EGL_OPENGL_ES_API); EGLint n, a[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    if (!eglChooseConfig(ed, a, &cfg, 1, &n) || !n) die("no EGL config");
    EGLint c[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE}; ctx = eglCreateContext(ed, cfg, EGL_NO_CONTEXT, c); if (!ctx) die("no GLES3 context");
}
static int run_index(bool wait) {
    pid_t p = fork();
    if (!p) { sigset_t none; sigemptyset(&none); sigprocmask(SIG_SETMASK, &none, NULL); if (nice(10)) {} char s[600]; snprintf(s, sizeof s, "%s/index.py", selfdir); execlp("python3", "python3", "-B", s, NULL); _exit(127); }
    if (wait) { int st; waitpid(p, &st, 0); return 0; }
    return p;
}
static char *current(void) {
    static char b[4096]; FILE *f = popen("noctalia msg wallpaper-get 2>/dev/null", "r"); if (!f) return NULL;
    if (!fgets(b, sizeof b, f)) b[0] = 0;
    pclose(f); b[strcspn(b, "\n")] = 0; return b;
}
static int cmp(const void *a, const void *b) { double d = *(double *)a - *(double *)b; return d < 0 ? -1 : d > 0; }

static int shot(int argc, char **argv) {     // render one state off screen: --shot out.ppm pos open filter [search]
    eglMakeCurrent(ed, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx); gl_init();
    filter = argc > 5 ? atoi(argv[5]) : 0; if (argc > 6) { searching = true; searchv = labelv = 1; strncpy(nextquery, argv[6], 60); strcpy(query, nextquery); }
    build_view(NULL); pos = target = atof(argv[3]); openv = atof(argv[4]); if (labelled()) labelv = 1; if (getenv("SWAP")) swapv = atof(getenv("SWAP"));
    for (int k = 0; k < 200; k++) { request(); upload(9); usleep(5000); }
    usleep(200000); GLuint fb, t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H); glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
    draw(); unsigned char *b = malloc(W * H * 4); glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, b); FILE *f = fopen(argv[2], "wb"); if (!f) return 1;
    fwrite(b, 4, W * H, f); fclose(f); printf("GPU: %s\n", glGetString(GL_RENDERER)); return 0;   // raw premultiplied RGBA, bottom row first
}

int main(int argc, char **argv) {
    double t0 = now(); srand(time(NULL));
    snprintf(home, sizeof home, "%s", getenv("HOME") ? getenv("HOME") : "/"); snprintf(cachedir, sizeof cachedir, "%s/.cache/magellan-slices", home);
    ssize_t l = readlink("/proc/self/exe", selfdir, sizeof selfdir - 1); if (l > 0) { selfdir[l] = 0; *strrchr(selfdir, '/') = 0; }
    bool shoot = argc > 4 && !strcmp(argv[1], "--shot"); testing = argc > 1 && !strcmp(argv[1], "--test"); bool applytest = testing && argc > 2; dry = testing && !applytest;
    if (!shoot) {                                      // a second press closes the open one
        char p[300]; snprintf(p, sizeof p, "%s/magellan-slices.lock", getenv("XDG_RUNTIME_DIR") ? getenv("XDG_RUNTIME_DIR") : "/tmp");
        int fd = open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600); if (fd < 0) die("cannot create lock file");
        if (flock(fd, LOCK_EX | LOCK_NB)) { char b[32] = ""; if (pread(fd, b, 31, 0) > 0 && atoi(b) > 1) kill(atoi(b), SIGTERM); return 0; }
        char b[32]; int n = snprintf(b, sizeof b, "%d", getpid()); if (ftruncate(fd, 0) || pwrite(fd, b, n, 0) < 0) {}
    }
    sigset_t ss; sigemptyset(&ss); sigaddset(&ss, SIGTERM); sigaddset(&ss, SIGINT); sigaddset(&ss, SIGCHLD); sigprocmask(SIG_BLOCK, &ss, NULL); int sfd = signalfd(-1, &ss, SFD_CLOEXEC | SFD_NONBLOCK);
    wakefd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK); xc = xkb_context_new(0);
    load_index(); if (!nitems) { run_index(true); load_index(); }
    if (!nitems) { if (fork()) return 1; execlp("notify-send", "notify-send", "Wallpaper", "No images found in your wallpaper folder.", NULL); return 1; }
    dpy = wl_display_connect(NULL); if (!dpy) die("no Wayland display");
    struct wl_registry *r = wl_display_get_registry(dpy); wl_registry_add_listener(r, &reg_l, NULL); wl_display_roundtrip(dpy);
    if (!comp || !shell) die("compositor lacks layer-shell");
    egl_init(); for (int i = 0; i < 2; i++) { pthread_t th; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 256 << 10); pthread_create(&th, &at, worker, NULL); }
    if (shoot) return shot(argc, argv);
    build_view(current()); request();                  // start decoding while the surface is set up
    surf = wl_compositor_create_surface(comp); layer = zwlr_layer_shell_v1_get_layer_surface(shell, surf, NULL, 3, "magellan-slices");
    zwlr_layer_surface_v1_add_listener(layer, &ls_l, NULL); zwlr_layer_surface_v1_set_anchor(layer, 15); zwlr_layer_surface_v1_set_exclusive_zone(layer, -1); zwlr_layer_surface_v1_set_keyboard_interactivity(layer, testing ? 0 : 1);
    wl_surface_commit(surf); while (!configured) if (wl_display_dispatch(dpy) < 0) die("display closed");
    win = wl_egl_window_create(surf, W, H); es = eglCreatePlatformWindowSurface(ed, cfg, win, NULL); eglMakeCurrent(ed, es, es, ctx); eglSwapInterval(ed, 0); gl_init();
    pid_t indexer = testing ? 0 : run_index(false); double shown = 0; int tstep = 0; double tnext = 0;
    for (;;) {
        if (applytest && shown) {                      // click the neighbour, then click it again to apply
            double n = now();
            if (tstep == 0 && n - shown > .5) { click(W / 2.0f + 420 * S, H * CENTER); printf("neighbour click moved by %.0f\n", target - pos); tstep = 1; dirty = true; }
            else if (tstep == 1 && n - shown > 1.1) { click(W / 2.0f, H * CENTER); printf("active click applied: %d\n", closing); tstep = 2; dirty = true; }
        } else if (testing && shown) {                        // scripted: fast scroll through everything, then filters
            double n = now(); static const int steps = 65;
            if (tstep < steps && n - shown > .4 && n > tnext) { spin(1); tstep++; tnext = n + .03; dirty = true; }
            else if (tstep >= steps && n > tnext + .5 * (tstep - steps + 1)) { int k = tstep - steps; if (k == 0) set_filter(5); else if (k == 1) set_filter(0); else if (k == 2) { searching = true; key(0, "a"); } else if (k == 3) key(XKB_KEY_Escape, NULL); else closing = true; tstep++; dirty = true; }
            if (niv > 8000) closing = true;
        }
        if (rep_key && now() >= rep_next) { press(rep_key); rep_next = now() + 1.0 / (rep_rate > 0 ? (rep_rate < 14 ? rep_rate : 14) : 14); }
        if (dirty && !waiting) {
            double n = now(), dt = lastframe ? fmin(n - lastframe, .035) : 1 / 144.0; lastframe = n;
            static int lastc = 1 << 30; static int lastn = -1;
            bool more = upload(1); dirty = step(dt) || more;
            int c = (int)lround(pos); if (c != lastc || lastn != nview || nextfilter >= 0) { request(); lastc = c; lastn = nview; }
            draw(); struct wl_callback *cb = wl_surface_frame(surf); wl_callback_add_listener(cb, &frame_l, NULL); waiting = true;
            if (testing && niv < 8192) work[niv] = now() - n;
            eglSwapBuffers(ed, es);
            if (!shown) { shown = now(); if (testing) printf("first frame after %.0f ms\n", (shown - t0) * 1000); }
            if (closing && openv <= 0) break;
        }
        if (!dirty) { lastframe = 0; prevcb = 0; }     // idle: sleep until the next event
        while (wl_display_prepare_read(dpy)) wl_display_dispatch_pending(dpy);
        if (dirty && !waiting) { wl_display_cancel_read(dpy); continue; }
        wl_display_flush(dpy); struct pollfd pf[] = {{wl_display_get_fd(dpy), POLLIN, 0}, {wakefd, POLLIN, 0}, {sfd, POLLIN, 0}};
        int to = testing ? 3 : -1; if (rep_key) { double w = (rep_next - now()) * 1000; to = w < 0 ? 0 : (int)w + 1; }
        poll(pf, 3, to);
        if (pf[0].revents & POLLIN) { if (wl_display_read_events(dpy) < 0) break; } else wl_display_cancel_read(dpy);
        if (pf[0].revents & (POLLERR | POLLHUP)) break;
        wl_display_dispatch_pending(dpy);
        uint64_t v; if (pf[1].revents && read(wakefd, &v, 8) == 8) dirty = true;
        struct signalfd_siginfo si; while (read(sfd, &si, sizeof si) == sizeof si) {
            if (si.ssi_signo != SIGCHLD) { closing = dirty = true; continue; }
            int st; pid_t p; while ((p = waitpid(-1, &st, WNOHANG)) > 0) if (p == indexer && WIFEXITED(st) && WEXITSTATUS(st) == 10) {   // new or removed files
                int it = slot_item((int)lround(target)); char *keep = it >= 0 ? strdup(items[it].path) : NULL; load_index(); build_view(keep); free(keep); dirty = true; }
        }
    }
    if (testing && !applytest) {
        double s = 0, w = 0; int late = 0, a = niv > 60 ? 45 : 0; for (int i = a; i < niv; i++) { s += ival[i]; if (ival[i] > 1.5 / 144) late++; } for (int i = 0; i < niv; i++) w += work[i];
        int m = niv - a; qsort(ival + a, m, sizeof *ival, cmp); qsort(work, niv, sizeof *work, cmp);
        printf("frames %d: interval avg %.2f p99 %.2f worst %.2f ms, late %d\ncpu work per frame avg %.2f p99 %.2f worst %.2f ms\n", m, s / m * 1e3, ival[a + m * 99 / 100] * 1e3, ival[niv - 1] * 1e3, late, w / niv * 1e3, work[niv * 99 / 100] * 1e3, work[niv - 1] * 1e3);
        char b[4096]; FILE *f = fopen("/proc/self/smaps_rollup", "r"); while (f && fgets(b, sizeof b, f)) if (!strncmp(b, "Rss", 3) || !strncmp(b, "Pss:", 4) || !strncmp(b, "Private_Dirty", 13)) fputs(b, stdout);
        struct rusage u; getrusage(RUSAGE_SELF, &u); printf("cpu time %.2fs over %.1fs\n", u.ru_utime.tv_sec + u.ru_stime.tv_sec + (u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1e6, now() - t0);
    }
    fflush(stdout); _exit(0);
}
