// Magellan level: volume, brightness and AC charger events in a small compass.
// Sleeps until PulseAudio/PipeWire or the kernel announces a change. While hidden there is no surface at all.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/netlink.h>
#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_STROKER_H
#include <fontconfig/fontconfig.h>
#include <pulse/pulseaudio.h>
#include <wayland-client.h>
#include "layer-shell.h"
#include "power.h"

#define N 184                    // canvas; the ring is 150 across
#define C (N / 2.0f)
#define R 75.0f
#define BOTTOM 64                // gap between the canvas and the screen edge
#define STAY 1.2
#define FADE .22
typedef struct { float r, g, b; } Rgb;
static const Rgb PURPLE = {.77f, .70f, 1}, CYAN = {.55f, .79f, 1}, AMBER = {1, .73f, .42f}, WHITE = {1, 1, 1}, SOFT = {.8f, .84f, .9f}, GLASS = {.035f, .05f, .085f}, BLACK = {0, 0, 0};
typedef float Canvas[N][N][4];   // premultiplied r g b a
static Canvas base, cv;
static double mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static float cl(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static void die(const char *m) { fprintf(stderr, "magellan-level: %s\n", m); exit(1); }

// ---------- drawing (same family as the dial) ----------
static inline void over(int x, int y, Rgb c, float a) { if (a <= 0) return; float *p = cv[y][x], k = 1 - a; p[0] = p[0] * k + c.r * a; p[1] = p[1] * k + c.g * a; p[2] = p[2] * k + c.b * a; p[3] = p[3] * k + a; }
#define EACH(x0, y0, x1, y1) for (int y = (int)cl(floorf(y0), 0, N), ye = (int)cl(ceilf(y1), 0, N); y < ye; y++) for (int x = (int)cl(floorf(x0), 0, N), xe = (int)cl(ceilf(x1), 0, N); x < xe; x++)
static void line(float ax, float ay, float bx, float by, float w, Rgb c, float al) {
    float m = w + 2, dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
    EACH(fminf(ax, bx) - m, fminf(ay, by) - m, fmaxf(ax, bx) + m, fmaxf(ay, by) + m) { float px = x + .5f - ax, py = y + .5f - ay, t = l2 > 0 ? cl((px * dx + py * dy) / l2, 0, 1) : 0; over(x, y, c, cl(.5f + w / 2 - hypotf(px - t * dx, py - t * dy), 0, 1) * al); }
}
static void arc(float cx, float cy, float r, float w, float a0, float a1, Rgb c, float al) {      // degrees clockwise from the top
    float half = (a1 - a0) / 2, mid = (a0 + a1) / 2; if (half <= 0) return;
    EACH(cx - r - w, cy - r - w, cx + r + w + 1, cy + r + w + 1) {
        float px = x + .5f - cx, py = y + .5f - cy, d = fabsf(hypotf(px, py) - r) - w / 2; if (d > .5f) continue;
        float e = half >= 180 ? -1 : (fabsf(remainderf(atan2f(px, -py) * 57.29578f - mid, 360)) - half) * r / 57.29578f; over(x, y, c, cl(.5f - d, 0, 1) * cl(.5f - e, 0, 1) * al);
    }
}
static FT_Library ft; static FT_Face font;
static void font_open(void) {
    if (FT_Init_FreeType(&ft)) die("no freetype");
    FcPattern *p = FcPatternBuild(NULL, FC_FAMILY, FcTypeString, "Zekton", FC_WEIGHT, FcTypeInteger, FC_WEIGHT_BOLD, NULL); FcConfigSubstitute(NULL, p, FcMatchPattern); FcDefaultSubstitute(p);
    FcResult r; FcPattern *m = FcFontMatch(NULL, p, &r); FcChar8 *f; int i = 0; if (!m || FcPatternGetString(m, FC_FILE, 0, &f) != FcResultMatch) die("no font");
    FcPatternGetInteger(m, FC_INDEX, 0, &i); if (FT_New_Face(ft, (char *)f, i & 0xffff, &font)) die("cannot open the font");
    FcPatternDestroy(m); FcPatternDestroy(p); FcFini();
}
static void text(float cx, float y0, const char *s, float size, Rgb col, float al) {              // centered, with the dial's dark outline
    FT_Set_Char_Size(font, 0, size * 64, 72, 72); float w = 0, x = 0; for (const char *p = s; *p; p++) if (!FT_Load_Char(font, *p, FT_LOAD_NO_HINTING)) w += font->glyph->linearHoriAdvance / 65536.f;
    FT_Stroker st; FT_Stroker_New(ft, &st); FT_Stroker_Set(st, 1.25 * 64, FT_STROKER_LINECAP_ROUND, FT_STROKER_LINEJOIN_ROUND, 0);
    for (int pass = 0; pass < 2; pass++, x = 0) for (const char *p = s; *p; p++) {
        if (FT_Load_Char(font, *p, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP)) continue;
        float adv = font->glyph->linearHoriAdvance / 65536.f; FT_Glyph g; if (FT_Get_Glyph(font->glyph, &g)) continue;
        if (!pass) FT_Glyph_Stroke(&g, st, 1);
        FT_Vector d = {(FT_Pos)((cx - w / 2 + x) * 64), (FT_Pos)(-y0 * 64)}; FT_Glyph_Transform(g, NULL, &d); x += adv;
        if (!FT_Glyph_To_Bitmap(&g, FT_RENDER_MODE_NORMAL, NULL, 1)) { FT_BitmapGlyph b = (FT_BitmapGlyph)g; for (int r = 0; r < (int)b->bitmap.rows; r++) for (int k = 0; k < (int)b->bitmap.width; k++) { int X = b->left + k, Y = r - b->top; if (X >= 0 && Y >= 0 && X < N && Y < N) over(X, Y, pass ? col : BLACK, b->bitmap.buffer[r * b->bitmap.pitch + k] / 255.f * al * (pass ? 1 : .8f)); } }
        FT_Done_Glyph(g);
    }
    FT_Stroker_Done(st);
}
static void speaker(float cx, float cy, bool mute, Rgb c, float al) {
    float x0 = cx - 7; EACH(x0 - 1, cy - 8, x0 + 9, cy + 8) { float px = x + .5f - x0, py = fabsf(y + .5f - cy), h = px < 3 ? 2.4f : 2.4f + (px - 3) * 1.0f, d = fmaxf(fmaxf(-px, px - 7), (py - h) * (px < 3 ? 1 : .707f)); over(x, y, c, cl(.5f - d, 0, 1) * al); }
    if (mute) { line(cx + 3.5f, cy - 3, cx + 9, cy + 3, 1.5f, c, al); line(cx + 9, cy - 3, cx + 3.5f, cy + 3, 1.5f, c, al); }
    else { arc(cx + 1, cy, 4.6f, 1.5f, 45, 135, c, al); arc(cx + 1, cy, 8, 1.5f, 48, 132, c, al * .75f); }
}
static void sunny(float cx, float cy, Rgb c, float al) { arc(cx, cy, 1.6f, 3.2f, 0, 360, c, al); for (int i = 0; i < 8; i++) { float a = i * .7853982f; line(cx + sinf(a) * 5.6f, cy - cosf(a) * 5.6f, cx + sinf(a) * 7.8f, cy - cosf(a) * 7.8f, 1.4f, c, al); } }
static void base_init(void) {                    // glass that fades out softly, and the ticks: never change, so drawn once
    memset(cv, 0, sizeof cv);
    EACH(0, 0, N, N) { float r = hypotf(x + .5f - C, y + .5f - C), t = cl((r - 50) / (C - 50), 0, 1); over(x, y, GLASS, .74f * (1 - t * t * (3 - 2 * t))); }
    for (int i = 0; i < 60; i++) { bool big = i % 15 == 0; float a = i * .10471976f, s = sinf(a), k = -cosf(a), in = big ? R - 8 : R - 4.5f; line(C + s * in, C + k * in, C + s * R, C + k * R, big ? 3.4f : 2.8f, BLACK, .3f); line(C + s * in, C + k * in, C + s * R, C + k * R, big ? 1.6f : 1.1f, big ? WHITE : PURPLE, big ? .9f : .7f); }
    memcpy(base, cv, sizeof cv);
}
enum { VOLUME, LIGHT, CHARGE };
static PowerState power = {-1, -1};
static bool charge_online;
static bool charge_has_percent;
static void power_icon(float x, float y, bool connected, Rgb c) {
    if (connected) {
        // angular lightning bolt, drawn with the same antialiased strokes
        line(x + 2, y - 9, x - 5, y + 1, 1.8f, c, .95f);
        line(x - 5, y + 1, x + 1, y + 1, 1.8f, c, .95f);
        line(x + 1, y + 1, x - 1, y + 9, 1.8f, c, .95f);
        line(x - 1, y + 9, x + 6, y - 2, 1.8f, c, .95f);
        line(x + 6, y - 2, x, y - 2, 1.8f, c, .95f);
        line(x, y - 2, x + 2, y - 9, 1.8f, c, .95f);
    } else {
        // unplugged plug: two prongs, body and disconnected cable
        line(x - 4, y - 8, x - 4, y - 2, 1.6f, c, .95f);
        line(x + 4, y - 8, x + 4, y - 2, 1.6f, c, .95f);
        line(x - 7, y - 2, x + 7, y - 2, 1.6f, c, .95f);
        line(x - 7, y - 2, x - 7, y + 4, 1.6f, c, .95f);
        line(x + 7, y - 2, x + 7, y + 4, 1.6f, c, .95f);
        line(x - 7, y + 4, x + 7, y + 4, 1.6f, c, .95f);
        line(x, y + 4, x, y + 9, 1.6f, c, .95f);
        line(x + 10, y - 7, x + 15, y - 12, 1.5f, c, .95f);
    }
}
static int kind; static bool muted; static float shown, target;      // 1 is 100 %
static void paint(uint32_t *out, float alpha) {
    memcpy(cv, base, sizeof cv); bool dim = kind == VOLUME && muted; float v = cl(shown, 0, 2), al = dim ? .32f : 1, a = fminf(v, 1) * 360, r = R - 14;
    Rgb accent = kind == CHARGE && !charge_online ? PURPLE : AMBER;
    arc(C, C, r, 1, 0, 360, PURPLE, .16f);
    if (a > .4f) { arc(C, C, r, 5, 0, a, BLACK, .34f); arc(C, C, r, 2.4f, 0, a, dim ? SOFT : accent, al); }
    if (v > 1.001f) arc(C, C, r, 2.4f, 0, (v - 1) * 360, CYAN, al);
    if (v > .001f) { float q = v * 6.2831853f, x1 = C + sinf(q) * r, y1 = C - cosf(q) * r; line(x1, y1, x1, y1, 7, BLACK, .4f); line(x1, y1, x1, y1, 5, dim ? SOFT : v > 1.001f ? CYAN : accent, dim ? .55f : 1); }
    if (kind == CHARGE) {
        char b[8] = "AC";
        if (charge_has_percent) snprintf(b, sizeof b, "%d%%", (int)lroundf(target * 100));
        power_icon(C, C - 32, charge_online, accent);
        text(C, C + 9, b, 29, WHITE, 1);
        text(C, C + 29, charge_online ? "CONNECTED" : "UNPLUGGED", 11, accent, 1);
    } else {
        char b[8]; snprintf(b, sizeof b, "%d", (int)lroundf(target * 100)); text(C, C + 9, b, 33, dim ? SOFT : WHITE, dim ? .6f : 1);
        Rgb ic = dim ? SOFT : v > 1.001f ? CYAN : AMBER; if (kind == VOLUME) speaker(C - 1, C + 28, muted, ic, dim ? .75f : .95f); else sunny(C, C + 28, ic, .95f);
    }
    float *p = &cv[0][0][0]; for (int i = 0; i < N * N; i++, p += 4) { uint32_t z = 0; const int sh[4] = {16, 8, 0, 24}; for (int k = 0; k < 4; k++) z |= (uint32_t)(cl(p[k] * alpha, 0, 1) * 255 + .5f) << sh[k]; out[i] = z; }
}

// ---------- wayland ----------
static struct wl_display *dpy; static struct wl_compositor *comp; static struct wl_shm *shm; static struct zwlr_layer_shell_v1 *shell; static struct wl_surface *surf; static struct zwlr_layer_surface_v1 *ls; static struct wl_callback *fcb;
static struct { struct wl_buffer *b; uint32_t *px; bool busy; } bufs[3]; static bool configured, dirty, quit; static double touched, last, sent; static long frames;
static void nop() {}
static void released(void *d, struct wl_buffer *b) { (void)b; *(bool *)d = false; } static const struct wl_buffer_listener buf_l = {released};
static void framed(void *d, struct wl_callback *c, uint32_t t) { (void)d; (void)t; wl_callback_destroy(c); fcb = NULL; } static const struct wl_callback_listener frame_l = {framed};
static void hide(void) { if (fcb) wl_callback_destroy(fcb); fcb = NULL; if (ls) zwlr_layer_surface_v1_destroy(ls); if (surf) wl_surface_destroy(surf); ls = NULL; surf = NULL; configured = false; }
static void conf(void *d, struct zwlr_layer_surface_v1 *l, uint32_t s, uint32_t w, uint32_t h) { (void)d; (void)w; (void)h; zwlr_layer_surface_v1_ack_configure(l, s); configured = dirty = true; }
static void gone(void *d, struct zwlr_layer_surface_v1 *l) { (void)d; (void)l; hide(); } static const struct zwlr_layer_surface_v1_listener ls_l = {conf, gone};
static void reg(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v) { (void)d; if (!strcmp(i, "wl_compositor")) comp = wl_registry_bind(r, n, &wl_compositor_interface, 4); else if (!strcmp(i, "wl_shm")) shm = wl_registry_bind(r, n, &wl_shm_interface, 1); else if (!strcmp(i, "zwlr_layer_shell_v1")) shell = wl_registry_bind(r, n, &zwlr_layer_shell_v1_interface, v < 4 ? v : 4); }
static const struct wl_registry_listener reg_l = {reg, nop};
static double born; static bool verbose;
static void show(int k, float from, float to) {
    if (mono() - born < 3) return;               // levels being restored at login are not news
    if (verbose) {
        if (k == CHARGE) printf("charger %s (battery %d%%)\n", charge_online ? "connected" : "unplugged", power.percent);
        else printf("%s %.0f%%%s\n", k == LIGHT ? "brightness" : "volume", to * 100, k == VOLUME && muted ? " muted" : "");
        fflush(stdout);
    }
    if (!surf || kind != k) shown = from;
    kind = k; target = to; touched = mono(); dirty = true; if (surf) return;
    surf = wl_compositor_create_surface(comp); ls = zwlr_layer_shell_v1_get_layer_surface(shell, surf, NULL, 3, "magellan-level"); zwlr_layer_surface_v1_add_listener(ls, &ls_l, NULL);
    zwlr_layer_surface_v1_set_size(ls, N, N); zwlr_layer_surface_v1_set_anchor(ls, 2); zwlr_layer_surface_v1_set_margin(ls, 0, 0, BOTTOM, 0); zwlr_layer_surface_v1_set_exclusive_zone(ls, -1);
    struct wl_region *rg = wl_compositor_create_region(comp); wl_surface_set_input_region(surf, rg); wl_region_destroy(rg); wl_surface_commit(surf); last = 0;       // empty region: clicks go through
}
static double tick(void) {                       // draws if needed; returns seconds until it wants to run again, below 0 for never
    if (!surf) return -1;
    double n = mono(), age = n - touched; if (age >= STAY + FADE) { hide(); return -1; }
    bool moving = shown != target, fading = age > STAY; if (!configured) return .25;
    if (fcb) return n - sent > .5 ? STAY + FADE - age : .25;
    if (dirty || moving || fading) {
        float dt = last > 0 ? cl(n - last, 0, .05f) : .007f; last = n; shown += (target - shown) * (1 - expf(-dt / .035f)); if (fabsf(shown - target) < .0008f) shown = target;
        int i = 0; while (i < 3 && bufs[i].busy) i++;
        if (i == 3) return .01;
        paint(bufs[i].px, fading ? 1 - (age - STAY) / FADE : 1); bufs[i].busy = true; wl_surface_attach(surf, bufs[i].b, 0, 0); wl_surface_damage_buffer(surf, 0, 0, N, N); fcb = wl_surface_frame(surf); wl_callback_add_listener(fcb, &frame_l, NULL); wl_surface_commit(surf); dirty = false; sent = n; frames++; return .25;
    }
    last = 0; return STAY - age + .001;
}

// ---------- volume ----------
static pa_mainloop *ml; static pa_mainloop_api *api; static pa_context *pc; static char sink[256], port[128]; static float vol = -1; static double retry;
static void sinkinfo(pa_context *c, const pa_sink_info *i, int eol, void *u) {
    (void)c; (void)u; if (eol || !i) return;
    float v = pa_cvolume_max(&i->volume) / (float)PA_VOLUME_NORM; bool m = i->mute; const char *p = i->active_port ? i->active_port->name : ""; bool same = vol >= 0 && !strcmp(sink, i->name) && !strcmp(port, p); float was = vol;
    bool news = same && (fabsf(v - vol) > .0005f || m != muted); snprintf(sink, sizeof sink, "%s", i->name); snprintf(port, sizeof port, "%s", p); vol = v; muted = m;       // another output or plug is taken over silently
    if (news) show(VOLUME, was, v);
}
static void server(pa_context *c, const pa_server_info *i, void *u) { (void)u; if (!i || !i->default_sink_name) return; pa_operation *o = pa_context_get_sink_info_by_name(c, i->default_sink_name, sinkinfo, NULL); if (o) pa_operation_unref(o); }
static void ask(pa_context *c) { pa_operation *o = pa_context_get_server_info(c, server, NULL); if (o) pa_operation_unref(o); }
static void event(pa_context *c, pa_subscription_event_type_t t, uint32_t i, void *u) { (void)t; (void)i; (void)u; ask(c); }
static void state(pa_context *c, void *u) {
    (void)u; pa_context_state_t s = pa_context_get_state(c);
    if (s == PA_CONTEXT_READY) { pa_context_set_subscribe_callback(c, event, NULL); pa_operation *o = pa_context_subscribe(c, PA_SUBSCRIPTION_MASK_SINK | PA_SUBSCRIPTION_MASK_SERVER, NULL, NULL); if (o) pa_operation_unref(o); vol = -1; ask(c); }
    else if (!PA_CONTEXT_IS_GOOD(s)) retry = mono() + 2;                                       // the sound server restarted
}
static void sound(void) { if (pc) { pa_context_set_state_callback(pc, NULL, NULL); pa_context_unref(pc); } retry = 0; pc = pa_context_new(api, "magellan-level"); pa_context_set_state_callback(pc, state, NULL); if (pa_context_connect(pc, NULL, PA_CONTEXT_NOAUTOSPAWN, NULL) < 0) retry = mono() + 2; }

// ---------- brightness ----------
static char light[300]; static long lmax, lnow = -1;
static long num(const char *f) { char p[340]; long v = -1; snprintf(p, sizeof p, "%s/%s", light, f); FILE *h = fopen(p, "r"); if (h) { if (fscanf(h, "%ld", &v) != 1) v = -1; fclose(h); } return v; }
static void uevent(pa_mainloop_api *a, pa_io_event *e, int fd, pa_io_event_flags_t f, void *u) {
    (void)a; (void)e; (void)f; (void)u;
    char b[8192]; ssize_t n; bool light_hit = false, power_hit = false;
    // The netlink packet contains NUL-separated properties, not one C string.
    while ((n = recv(fd, b, sizeof b - 1, MSG_DONTWAIT)) > 0) {
        b[n] = 0;
        for (size_t i = 0; i < (size_t)n; i += strlen(b + i) + 1) {
            if (!strcmp(b + i, "SUBSYSTEM=power_supply")) power_hit = true;
            if (!strcmp(b + i, "SUBSYSTEM=backlight")) light_hit = true;
            if (i == 0 && strstr(b, "/backlight/")) light_hit = true;
        }
    }
    if (n < 0 && errno == ENOBUFS) power_hit = light_hit = true;
    if (light_hit && lmax > 0) {
        long v = num("brightness"), was = lnow;
        if (v >= 0 && v != was) {
            lnow = v;
            if (was >= 0 && labs(v - was) * 400 >= lmax) show(LIGHT, was / (float)lmax, v / (float)lmax);
        }
    }
    if (power_hit) {
        PowerState next = power_read_state("/sys/class/power_supply");
        if (power_transition(&power, next)) {
            charge_online = power.online == 1;
            charge_has_percent = power.percent >= 0;
            float pct = charge_has_percent ? power.percent / 100.f : 0.f;
            // Both states use the same existing popup and short lifetime.
            show(CHARGE, pct, pct);
        }
    }
}
static void way(pa_mainloop_api *a, pa_io_event *e, int fd, pa_io_event_flags_t f, void *u) { (void)a; (void)e; (void)fd; (void)u; if ((f & (PA_IO_EVENT_ERROR | PA_IO_EVENT_HANGUP)) || wl_display_dispatch(dpy) < 0) quit = true; }
static void stop(int s) { (void)s; quit = true; }

int main(int argc, char **argv) {
    font_open(); base_init();
    if (argc > 5 && !strcmp(argv[1], "--render")) {          // --render file volume|brightness percent muted(0|1): draws off screen
        kind = !strcmp(argv[3], "charge") ? CHARGE : !strcmp(argv[3], "brightness") ? LIGHT : VOLUME;
        shown = target = cl(atof(argv[4]) / 100, 0, kind == VOLUME ? 2 : 1);
        muted = atoi(argv[5]); charge_online = atoi(argv[5]) != 0;
        charge_has_percent = atof(argv[4]) >= 0; uint32_t *o = malloc(N * N * 4); double t = mono(); for (int i = 0; i < 50; i++) paint(o, 1); printf("paint %.2f ms\n", (mono() - t) * 20); FILE *f = fopen(argv[2], "wb"); if (!f) return 1; fwrite(o, 4, N * N, f); return fclose(f);
    }
    double life = argc > 2 && !strcmp(argv[1], "--for") ? atof(argv[2]) : 0; verbose = life > 0; born = mono();                                 // --for seconds: a short trial that reports what it saw
    const char *rt = getenv("XDG_RUNTIME_DIR"); char p[300]; snprintf(p, sizeof p, "%s/magellan-level.lock", rt ? rt : "/tmp"); int lock = open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600); if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB)) die("already running");
    struct sigaction sa = {.sa_handler = stop}; sigaction(SIGTERM, &sa, NULL); sigaction(SIGINT, &sa, NULL); signal(SIGPIPE, SIG_IGN);
    if (!(dpy = wl_display_connect(NULL))) die("no Wayland display");
    wl_registry_add_listener(wl_display_get_registry(dpy), &reg_l, NULL); wl_display_roundtrip(dpy); if (!comp || !shm || !shell) die("the compositor has no layer-shell");
    size_t one = N * N * 4; int fd = memfd_create("level", MFD_CLOEXEC); if (ftruncate(fd, one * 3)) die("no memory"); uint32_t *map = mmap(NULL, one * 3, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); if (map == MAP_FAILED) die("no memory");
    struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, one * 3); for (int i = 0; i < 3; i++) { bufs[i].px = map + i * N * N; bufs[i].b = wl_shm_pool_create_buffer(pool, i * one, N, N, N * 4, WL_SHM_FORMAT_ARGB8888); wl_buffer_add_listener(bufs[i].b, &buf_l, &bufs[i].busy); } wl_shm_pool_destroy(pool); close(fd);
    ml = pa_mainloop_new(); api = pa_mainloop_get_api(ml); api->io_new(api, wl_display_get_fd(dpy), PA_IO_EVENT_INPUT, way, NULL); sound();
    glob_t g; if (!glob("/sys/class/backlight/*", 0, NULL, &g) && g.gl_pathc) { snprintf(light, sizeof light, "%s", g.gl_pathv[0]); lmax = num("max_brightness"); lnow = num("brightness"); } globfree(&g);
    struct sockaddr_nl nl = {.nl_family = AF_NETLINK, .nl_groups = 1}; power = power_read_state("/sys/class/power_supply"); // read initial state silently
    int nf = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT);
    if (nf >= 0 && !bind(nf, (void *)&nl, sizeof nl)) api->io_new(api, nf, PA_IO_EVENT_INPUT, uevent, NULL);
    else { if (nf >= 0) close(nf); fprintf(stderr, "magellan-level: kernel power/backlight events unavailable\n"); }
    while (!quit) {
        wl_display_dispatch_pending(dpy); double n = mono(), to = tick(); if (retry && n >= retry) sound();
        if (retry) to = to < 0 ? retry - n : fmin(to, retry - n);
        if (life) { if (n - born > life) break; to = to < 0 ? life - (n - born) + .01 : fmin(to, life - (n - born) + .01); }
        if (wl_display_flush(dpy) < 0 && errno != EAGAIN) break;
        if (pa_mainloop_prepare(ml, to < 0 ? -1 : (int)(fmax(to, 0) * 1e6) + 1) < 0) break;
        if (pa_mainloop_poll(ml) < 0 && errno != EINTR) break;
        if (quit || pa_mainloop_dispatch(ml) < 0) break;
    }
    hide(); wl_display_flush(dpy); if (life) printf("frames %ld\n", frames); return 0;
}

