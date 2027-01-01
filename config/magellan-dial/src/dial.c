// Magellan dial: one circle on the home screen with several faces.
// Resting face: redrawn once a minute. Music face: only while something plays.
// Drawn on the CPU into a small shared-memory buffer, so it needs no GPU context of its own.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_STROKER_H
#include <fontconfig/fontconfig.h>
#include <wayland-client.h>
#include "layer-shell.h"
#include "idle.h"

#define N 420                    // canvas size; the circle is 380 across
#define C (N / 2.0f)
#define R 186.0f
#define TICKS 96
#define HALF 48                  // sound bands, mirrored left and right
typedef struct { float r, g, b; } Rgb;
// The hexagon widget's own colors
static const Rgb PURPLE = {.77f, .70f, 1}, CYAN = {.55f, .79f, 1}, AMBER = {1, .73f, .42f}, WHITE = {1, 1, 1}, SOFT = {.8f, .84f, .9f}, GLASS = {.035f, .05f, .085f}, BLACK = {0, 0, 0};
typedef float Canvas[N][N][4];   // premultiplied r g b a
static int part = 0;             // 0 everything, 1 without center, 2 only the texts
static Canvas *cv;               // what the primitives draw on
static double mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static float cl(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

// ---------- primitives (signed distance, antialiased) ----------
static inline void over(int x, int y, Rgb c, float a) {
    float *p = (*cv)[y][x], k = 1 - a; p[0] = p[0] * k + c.r * a; p[1] = p[1] * k + c.g * a; p[2] = p[2] * k + c.b * a; p[3] = p[3] * k + a;
}
#define EACH(x0, y0, x1, y1) for (int y = (int)cl(floorf(y0), 0, N), ye = (int)cl(ceilf(y1), 0, N); y < ye; y++) for (int x = (int)cl(floorf(x0), 0, N), xe = (int)cl(ceilf(x1), 0, N); x < xe; x++)
static void taper(float ax, float ay, float bx, float by, float wa, float wb, Rgb c, float al) {   // line whose width goes from wa to wb
    if (part == 2) return;
    float m = fmaxf(wa, wb) + 2, dx = bx - ax, dy = by - ay, len = hypotf(dx, dy); dx /= len; dy /= len;
    EACH(fminf(ax, bx) - m, fminf(ay, by) - m, fmaxf(ax, bx) + m, fmaxf(ay, by) + m) {
        float px = x + .5f - ax, py = y + .5f - ay, t = px * dx + py * dy, s = fabsf(px * dy - py * dx), w = (wa + (wb - wa) * cl(t / len, 0, 1)) / 2;
        float a = cl(.5f - fmaxf(s - w, fmaxf(-t, t - len)), 0, 1) * fminf(1, 2 * w + .25f); if (a > 0) over(x, y, c, a * al);
    }
}
static void arc(float r, float w, float a0, float a1, Rgb c, float al) {                          // degrees clockwise from the top
    if (part == 2) return;
    EACH(C - r - w - 1, C - r - w - 1, C + r + w + 1, C + r + w + 1) {
        float px = x + .5f - C, py = y + .5f - C, d = fabsf(hypotf(px, py) - r) - w / 2; if (d > .5f) continue;
        float t = atan2f(px, -py) * 57.29578f, mid = (a0 + a1) / 2, off = remainderf(t - mid, 360); float e = (fabsf(off) - (a1 - a0) / 2) * r / 57.29578f;
        over(x, y, c, cl(.5f - d, 0, 1) * cl(.5f - e, 0, 1) * al);
    }
}
static float hexd(float px, float py, float r) { px = fabsf(px); py = fabsf(py); return fmaxf(px, px * .5f + py * .8660254f) - r * .8660254f; }   // pointy top, like the widget
static void hexagon(float cx, float cy, float r, Rgb accent, float glass) {
    if (part) return;
    EACH(cx - r - 4, cy - r - 4, cx + r + 4, cy + r + 4) {
        float d = hexd(x + .5f - cx, y + .5f - cy, r); if (d > 3) continue;
        over(x, y, GLASS, cl(.5f - d, 0, 1) * glass); over(x, y, BLACK, cl(2.5f - fabsf(d), 0, 1) * .9f); over(x, y, accent, cl(1.15f - fabsf(d), 0, 1) * .9f);
    }
}

// ---------- text ----------
static FT_Library ft; static FT_Face faces[8]; static int nfaces; static char facefile[8][512];
static FT_Face open_font(FcPattern *p) {
    FcConfigSubstitute(NULL, p, FcMatchPattern); FcDefaultSubstitute(p); FcResult r; FcPattern *m = FcFontMatch(NULL, p, &r); FcPatternDestroy(p);
    FcChar8 *f; int idx = 0; FT_Face face = NULL;
    if (m && FcPatternGetString(m, FC_FILE, 0, &f) == FcResultMatch) {
        FcPatternGetInteger(m, FC_INDEX, 0, &idx);
        for (int i = 0; i < nfaces && !face; i++) if (!strcmp(facefile[i], (char *)f)) face = faces[i];
        if (!face && nfaces < 8 && !FT_New_Face(ft, (char *)f, idx & 0xffff, &face)) { snprintf(facefile[nfaces], 512, "%s", f); faces[nfaces++] = face; }
    }
    if (m) FcPatternDestroy(m);
    return face;
}
static FT_Face face_for(uint32_t ch) {            // Zekton first, any installed font for other scripts
    if (!nfaces) open_font(FcPatternBuild(NULL, FC_FAMILY, FcTypeString, "Zekton", FC_WEIGHT, FcTypeInteger, FC_WEIGHT_BOLD, NULL));
    for (int i = 0; i < nfaces; i++) if (FT_Get_Char_Index(faces[i], ch)) return faces[i];
    FcCharSet *cs = FcCharSetCreate(); FcCharSetAddChar(cs, ch); FcPattern *p = FcPatternBuild(NULL, FC_FAMILY, FcTypeString, "sans", FC_SCALABLE, FcTypeBool, FcTrue, NULL); FcPatternAddCharSet(p, FC_CHARSET, cs); FcCharSetDestroy(cs);
    FT_Face f = open_font(p); return f && FT_Get_Char_Index(f, ch) ? f : NULL;
}
static uint32_t utf8(const char **s) {
    const unsigned char *p = (const unsigned char *)*s; uint32_t c = *p++; int n = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0; if (n) c &= 0x3f >> n;
    while (n-- && (*p & 0xc0) == 0x80) c = c << 6 | (*p++ & 0x3f);
    *s = (const char *)p; return c;
}
// HarfBuzz joins letters correctly in Hindi, Kannada and others (library only, no headers here, so declare what is used)
typedef struct { uint32_t cp, mask, cluster, v1, v2; } hb_glyph_info_t; typedef struct { int32_t xa, ya, xo, yo; uint32_t v; } hb_glyph_position_t;
void *hb_buffer_create(void); void hb_buffer_destroy(void *); void hb_buffer_add_utf8(void *, const char *, int, unsigned, int); void hb_buffer_guess_segment_properties(void *); hb_glyph_info_t *hb_buffer_get_glyph_infos(void *, unsigned *); hb_glyph_position_t *hb_buffer_get_glyph_positions(void *, unsigned *);
void *hb_ft_font_create_referenced(FT_Face); void hb_ft_font_set_load_flags(void *, int); void hb_font_destroy(void *); void hb_shape(void *, void *, const void *, unsigned);
typedef struct { FT_Face f; uint32_t g; float x, y; } Glyph;
static int shape(const char *s, float size, Glyph *out, int max, float *w) {
    int n = 0; float x = 0;
    while (*s) {
        const char *a = s, *e; FT_Face f = NULL;
        while (*s) { e = s; uint32_t c = utf8(&e); if (c < 32) c = ' '; bool joiner = (c >= 0x200c && c <= 0x200d) || (c >= 0x300 && c < 0x370) || (c >= 0xfe00 && c <= 0xfe0f); FT_Face k = joiner && f ? f : f && c > 127 && FT_Get_Char_Index(f, c) ? f : face_for(c); if (f && k && k != f) break; if (!f) f = k; s = e; }
        if (!f) continue;
        FT_Set_Char_Size(f, 0, size * 64, 72, 72); void *b = hb_buffer_create(), *h = hb_ft_font_create_referenced(f); hb_ft_font_set_load_flags(h, FT_LOAD_NO_HINTING); hb_buffer_add_utf8(b, a, s - a, 0, s - a); hb_buffer_guess_segment_properties(b); hb_shape(h, b, NULL, 0);
        unsigned k; hb_glyph_info_t *i = hb_buffer_get_glyph_infos(b, &k); hb_glyph_position_t *q = hb_buffer_get_glyph_positions(b, &k);
        for (unsigned j = 0; j < k; j++) { if (n < max && i[j].cp) out[n++] = (Glyph){f, i[j].cp, x + q[j].xo / 64.f, q[j].yo / 64.f}; x += q[j].xa / 64.f; }
        hb_font_destroy(h); hb_buffer_destroy(b);
    }
    *w = x; return n;
}
static float width(const char *s, float size) { Glyph g[256]; float w; shape(s, size, g, 256, &w); return w; }
static void blit(FT_Glyph g, Rgb c, float al) {
    if (FT_Glyph_To_Bitmap(&g, FT_RENDER_MODE_NORMAL, NULL, 1)) return;
    FT_BitmapGlyph b = (FT_BitmapGlyph)g;
    for (unsigned r = 0; r < b->bitmap.rows; r++) for (unsigned k = 0; k < b->bitmap.width; k++) { int x = b->left + k, y = (int)r - b->top; if (x >= 0 && y >= 0 && x < N && y < N) over(x, y, c, b->bitmap.buffer[r * b->bitmap.pitch + k] / 255.0f * al); }
    FT_Done_Glyph(g);
}
static void text(float cx, float base, const char *str, float size, Rgb col) {     // centered, with the widget's dark outline
    if (part == 1) return;
    Glyph g[256]; float w; int n = shape(str, size, g, 256, &w); FT_Stroker st; FT_Stroker_New(ft, &st); FT_Stroker_Set(st, 1.25 * 64, FT_STROKER_LINECAP_ROUND, FT_STROKER_LINEJOIN_ROUND, 0);
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < n; i++) {
        FT_Set_Char_Size(g[i].f, 0, size * 64, 72, 72); if (FT_Load_Glyph(g[i].f, g[i].g, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) || g[i].f->glyph->format != FT_GLYPH_FORMAT_OUTLINE) continue;
        FT_Glyph o; if (FT_Get_Glyph(g[i].f->glyph, &o)) continue;
        if (!pass) FT_Glyph_Stroke(&o, st, 1);
        FT_Vector d = {(FT_Pos)((cx - w / 2 + g[i].x) * 64), (FT_Pos)((g[i].y - base) * 64)}; FT_Glyph_Transform(o, NULL, &d); blit(o, pass ? col : BLACK, pass ? 1 : .9f);
    }
    FT_Stroker_Done(st);
}
static void fitted(float cx, float base, const char *s, float size, Rgb c, float max) {
    if (width(s, size) <= max) { text(cx, base, s, size, c); return; }
    char b[256]; snprintf(b, sizeof b - 4, "%s", s); size_t n = strlen(b);
    while (n) { do n--; while (n && (b[n] & 0xc0) == 0x80); while (n && b[n - 1] == ' ') n--; strcpy(b + n, "\xe2\x80\xa6"); if (width(b, size) <= max) break; }
    text(cx, base, b, size, c);
}

// ---------- settings and sun ----------
static double lat = 22.5667, lon = 88.3667; static int posx = 330, posy = 540; static char dir[512], github[40];
static void settings(void) {
    char p[600], line[256], name[64], zone[128] = ""; bool a = false, b = false;
    ssize_t n = readlink("/etc/localtime", p, sizeof p - 1); if (n > 0) { p[n] = 0; char *z = strstr(p, "zoneinfo/"); if (z) snprintf(zone, sizeof zone, "%s", z + 9); }
    FILE *f = fopen("/usr/share/zoneinfo/zone.tab", "r"); char cc[8], co[32], tz[64];
    while (f && fgets(line, sizeof line, f)) if (*line != '#' && sscanf(line, "%7s %31s %63s", cc, co, tz) == 3 && !strcmp(tz, zone)) {     // +DDMM[SS]+DDDMM[SS]
        char *s = strpbrk(co + 1, "+-"); if (!s) break;
        int la = atoi(co + 1), lo = atoi(s + 1), ll = (int)(s - co) - 1, ol = (int)strlen(s + 1); if (ll > 4) la /= 100; if (ol > 5) lo /= 100;
        lat = (la / 100 + la % 100 / 60.0) * (*co == '-' ? -1 : 1); lon = (lo / 100 + lo % 100 / 60.0) * (*s == '-' ? -1 : 1); break;
    }
    if (f) fclose(f);
    snprintf(p, sizeof p, "%s/dial.conf", dir); f = fopen(p, "r"); char k[32]; double v, la = 0, lo = 0;
    while (f && fgets(line, sizeof line, f)) if (sscanf(line, " github = %39[A-Za-z0-9-]", name) == 1) strcpy(github, name); else if (sscanf(line, " %31[a-z] = %lf", k, &v) == 2) { if (!strcmp(k, "latitude")) { la = v; a = true; } else if (!strcmp(k, "longitude")) { lo = v; b = true; } else if (!strcmp(k, "x")) posx = v; else if (!strcmp(k, "y")) posy = v; }
    if (f) fclose(f);
    if (a && b) { lat = la; lon = lo; }
}
static bool sun(time_t day, double *rise, double *set) {     // hours of local time; false when the sun does not rise or set
    struct tm t; localtime_r(&day, &t); double g = 2 * M_PI / 365 * (t.tm_yday + .5), off = t.tm_gmtoff / 3600.0;
    double eq = 229.18 * (.000075 + .001868 * cos(g) - .032077 * sin(g) - .014615 * cos(2 * g) - .040849 * sin(2 * g));
    double de = .006918 - .399912 * cos(g) + .070257 * sin(g) - .006758 * cos(2 * g) + .000907 * sin(2 * g) - .002697 * cos(3 * g) + .00148 * sin(3 * g), la = lat * M_PI / 180;
    double c = cos(90.833 * M_PI / 180) / (cos(la) * cos(de)) - tan(la) * tan(de); if (c < -1 || c > 1) return false;
    double h = acos(c) * 180 / M_PI, noon = 720 - 4 * lon - eq; *rise = (noon - 4 * h) / 60 + off; *set = (noon + 4 * h) / 60 + off; return true;
}

// ---------- dates ----------
static int today(void) { time_t n = time(NULL); struct tm t; localtime_r(&n, &t); return (int)((n + t.tm_gmtoff) / 86400); }      // local day number
static void daystr(int d, char *b) { time_t t = d * 86400L; struct tm g; gmtime_r(&t, &g); strftime(b, 11, "%Y-%m-%d", &g); }
static int daynum(const char *b) { struct tm g = {0}; if (sscanf(b, "%4d-%2d-%2d", &g.tm_year, &g.tm_mon, &g.tm_mday) != 3) return -1; g.tm_year -= 1900; g.tm_mon--; return (int)(timegm(&g) / 86400); }

// ---------- screen time: app class and seconds per day, nothing else ----------
#define KEEP 60
static char datadir[400], cachedir[400], timefile[450], offfile[450];
typedef struct { int day; char app[64]; double sec; } Use; static Use use[4000]; static int nuse; static bool tracking, away, locked, usedirty; static char app[64]; static double since; static int sinceday;
static void use_add(int day, const char *a, double s) {
    for (int i = nuse - 1; i >= 0; i--) if (use[i].day == day && !strcmp(use[i].app, a)) { use[i].sec += s; return; }
    if (nuse < 4000) { use[nuse].day = day; snprintf(use[nuse].app, 64, "%s", a); use[nuse++].sec = s; }
}
static void use_load(void) {
    nuse = 0; usedirty = false; tracking = access(offfile, F_OK) != 0; FILE *f = fopen(timefile, "r"); char l[256], d[16], a[64]; double s;
    while (f && fgets(l, sizeof l, f)) if (sscanf(l, "%10s\t%63[^\t\n]\t%lf", d, a, &s) == 3 && daynum(d) > 0 && s > 0 && s <= 90000) use_add(daynum(d), a, s);
    if (f) fclose(f);
}
static void use_save(void) {                      // written beside the old file, then swapped in, so a crash cannot leave half a file
    if (!usedirty) return;
    char t[470], d[16]; snprintf(t, sizeof t, "%s.new", timefile); int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600); if (fd < 0) return;
    FILE *f = fdopen(fd, "w"); int from = today() - KEEP, k = 0; for (int i = 0; i < nuse; i++) if (use[i].day > from) use[k++] = use[i];
    nuse = k; for (int i = 0; i < nuse; i++) { daystr(use[i].day, d); fprintf(f, "%s\t%s\t%.1f\n", d, use[i].app, use[i].sec); }
    bool ok = !ferror(f); if (fclose(f)) ok = false;
    if (ok && !rename(t, timefile)) usedirty = false;
}
static char *hypr(const char *cmd);
static void account(void) {                       // books the time since the last call; the monotonic clock stands still during suspend
    double n = mono(), dt = n - since; char *l = hypr("locked"); bool was = locked; locked = l && !strncmp(l, "true", 4);
    if (tracking && !away && !was && !locked && since > 0 && dt > 0 && dt < 90) { use_add(sinceday, app[0] ? app : "desktop", dt); usedirty = true; }
    since = n; sinceday = today();
}
static void setapp(const char *c, size_t n) { if (n > 63) n = 63; memcpy(app, c, n); app[n] = 0; for (char *p = app; *p; p++) if ((unsigned char)*p < 32) *p = ' '; }
static int evfd = -1;
static void events_open(void) {
    const char *rt = getenv("XDG_RUNTIME_DIR"), *sg = getenv("HYPRLAND_INSTANCE_SIGNATURE"); struct sockaddr_un a = {.sun_family = AF_UNIX}; if (!rt || !sg || snprintf(a.sun_path, sizeof a.sun_path, "%s/hypr/%s/.socket2.sock", rt, sg) >= (int)sizeof a.sun_path) return;
    evfd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0); if (connect(evfd, (void *)&a, sizeof a)) { close(evfd); evfd = -1; return; }
    fcntl(evfd, F_SETFL, O_NONBLOCK); char *s = hypr("j/activewindow"), *c = s ? strstr(s, "\"class\": \"") : NULL, *e = c ? strchr(c + 10, '"') : NULL; if (e) setapp(c + 10, e - c - 10); else app[0] = 0;
}
static void events_read(void) {                   // "activewindow>>class,title": the title is dropped unread
    static char b[8192]; static int have; static bool skip; ssize_t n;
    while ((n = read(evfd, b + have, sizeof b - have)) > 0) {
        have += n; char *p = b, *e;
        while ((e = memchr(p, '\n', b + have - p))) { if (!skip && e - p > 14 && !memcmp(p, "activewindow>>", 14)) { char *c = p + 14, *q = memchr(c, ',', e - c); account(); setapp(c, (q ? q : e) - c); } skip = false; p = e + 1; }
        have = (int)(b + have - p); memmove(b, p, have); if (have == sizeof b) { have = 0; skip = true; }
    }
    if (n == 0) { account(); close(evfd); evfd = -1; app[0] = 0; have = 0; }
    explicit_bzero(b + have, sizeof b - have);
}
static double day_total(int d) { double s = 0; bool any = false; for (int i = 0; i < nuse; i++) if (use[i].day == d) { s += use[i].sec; any = true; } return any ? s : -1; }

// ---------- GitHub: the public contributions page, at most once an hour ----------
#define DAYS 400
static int lev[DAYS], levday0; static bool havecode; static pid_t fetcher; static char pagefile[450], codefile[450], tryfile[450];
static int level_on(int d) { int i = d - levday0; return havecode && i >= 0 && i < DAYS ? lev[i] : -1; }
static bool code_parse(const char *path, bool html) {     // all or nothing: a page that looks different changes nothing
    FILE *f = fopen(path, "r"); if (!f) return false; static int got[DAYS]; int t = today(), base = t - DAYS + 2, n = 0, newest = 0, oldest = 1 << 30; for (int i = 0; i < DAYS; i++) got[i] = -1;
    if (html) {
        char *b = malloc(2 << 20); size_t z = fread(b, 1, (2 << 20) - 1, f); b[z] = 0;
        for (char *p = b; (p = strstr(p, "<td")); p++) { char *e = strchr(p, '>'); if (!e) break; *e = 0; char *d = strstr(p, "data-date=\""), *l = strstr(p, "data-level=\""); if (d && l) { int k = daynum(d + 11), v = l[12] - '0'; if (v < 0 || v > 4 || l[13] != '"' || k < 0) { n = 0; break; } if (k >= base && k < base + DAYS) { got[k - base] = v; n++; if (k > newest) newest = k; if (k < oldest) oldest = k; } } p = e; }
        free(b);
    } else { char d[16]; int v; while (fscanf(f, "%10s %d", d, &v) == 2) { int k = daynum(d); if (k >= base && k < base + DAYS && v >= 0 && v <= 4) { got[k - base] = v; n++; if (k > newest) newest = k; if (k < oldest) oldest = k; } } }
    fclose(f); if (n < 84 || n != newest - oldest + 1 || (html && newest < t - 1)) return false;
    memcpy(lev, got, sizeof lev); levday0 = base; havecode = true; return true;
}
static void code_save(void) { char d[16], t[470]; snprintf(t, sizeof t, "%s.new", codefile); FILE *f = fopen(t, "w"); if (!f) return; for (int i = 0; i < DAYS; i++) if (lev[i] >= 0) { daystr(levday0 + i, d); fprintf(f, "%s %d\n", d, lev[i]); } if (!fclose(f)) rename(t, codefile); }
static bool online(void) { FILE *f = fopen("/proc/net/route", "r"); char l[256], i[32]; unsigned d; bool up = false; while (f && fgets(l, sizeof l, f)) if (sscanf(l, "%31s %x", i, &d) == 2 && !d) up = true; if (f) fclose(f); return up; }
static void code_fetch(void) {                    // sends the public user name and nothing else
    struct stat st; if (!github[0] || fetcher || (!stat(tryfile, &st) && time(NULL) - st.st_mtime < 3600 && time(NULL) >= st.st_mtime) || !online()) return;
    int fd = open(tryfile, O_WRONLY | O_CREAT | O_CLOEXEC, 0600); if (fd < 0) return; futimens(fd, NULL); close(fd);
    char url[128]; snprintf(url, sizeof url, "https://github.com/users/%s/contributions", github); pid_t me = getpid(); fetcher = fork();
    if (!fetcher) { prctl(PR_SET_PDEATHSIG, SIGTERM); if (getppid() != me) _exit(0); sigset_t none; sigemptyset(&none); sigprocmask(SIG_SETMASK, &none, NULL); int n = open("/dev/null", O_RDWR); dup2(n, 0); dup2(n, 1); dup2(n, 2); execlp("curl", "curl", "-q", "-s", "--fail", "--proto", "=https", "--max-time", "25", "--max-filesize", "2000000", "-A", "contributions-widget/1.0", "-o", pagefile, url, NULL); _exit(127); }
    if (fetcher < 0) fetcher = 0;
}
static bool code_reap(void) { int st; if (!fetcher || waitpid(fetcher, &st, WNOHANG) != fetcher) return false; fetcher = 0; bool ok = WIFEXITED(st) && !WEXITSTATUS(st) && code_parse(pagefile, true); if (ok) code_save(); unlink(pagefile); return ok; }
static int streak(void) { int d = today(), n = 0; if (level_on(d) <= 0) d--; while (level_on(d) > 0) { n++; d--; } return n; }     // an empty today does not break it yet
static void data_paths(void) {
    const char *t = getenv("DIAL_DATA"), *h = getenv("HOME"); if (!h) h = "/tmp";
    if (t) { snprintf(datadir, sizeof datadir, "%s", t); snprintf(cachedir, sizeof cachedir, "%s", t); } else { snprintf(datadir, sizeof datadir, "%s/.local/share/magellan-dial", h); snprintf(cachedir, sizeof cachedir, "%s/.cache/magellan-dial", h); }
    mkdir(datadir, 0700); mkdir(cachedir, 0700); snprintf(timefile, 450, "%s/screen-time.tsv", datadir); snprintf(offfile, 450, "%s/tracking-off", datadir); snprintf(codefile, 450, "%s/contributions-%s.txt", cachedir, github); snprintf(pagefile, 450, "%s/page.html", cachedir); snprintf(tryfile, 450, "%s/last-try-%s", cachedir, github);
}

// ---------- faces ----------
enum { DAY, SCREEN, CODE, MUSIC, FACES, SNAP = FACES };      // scroll order; add a face here and in build()
static uint32_t facepx[FACES + 1][N * N]; static uint8_t gam(float v);   // finished faces; SNAP holds a cross-fade that was interrupted
static float level[HALF], shown[HALF]; static double fakehour = -1;
static char title[256], artist[256]; static const char *state = "STOPPED"; static bool playing; static double songlen, songpos, songat;     // seconds; songpos was true at songat
static float hour_angle(double h) { return (h - 6) * 15; }   // 6 AM at the top
static void polar(float deg, float r, float *x, float *y) { float a = deg / 57.29578f; *x = C + sinf(a) * r; *y = C - cosf(a) * r; }
static void spoke(float deg, float r0, float r1, float w0, float w1, Rgb c, float al) { float x0, y0, x1, y1; polar(deg, r0, &x0, &y0); polar(deg, r1, &x1, &y1); taper(x0, y0, x1, y1, w0, w1, c, al); }

static void build_day(void) {
    time_t n = time(NULL); struct tm t; localtime_r(&n, &t); double h = fakehour >= 0 ? fakehour : t.tm_hour + t.tm_min / 60.0, r = 0, s = 0, r2, s2; bool ok = sun(n, &r, &s);
    for (int i = 0; i < TICKS; i++) { bool big = i % 24 == 0; float a = i * 3.75f, in = big ? R - 17 : R - 8; spoke(a, in - 1, R + 1, big ? 4.2f : 3.2f, big ? 4.2f : 3.2f, BLACK, .38f); spoke(a, in, R, big ? 2 : 1.3f, big ? 2 : 1.3f, big ? WHITE : PURPLE, big ? .95f : .8f); }
    if (ok) { arc(R - 25, 4.5f, hour_angle(r), hour_angle(s), BLACK, .38f); arc(R - 25, 2, hour_angle(r), hour_angle(s), AMBER, .9f); }
    float a = hour_angle(h); spoke(a, 74, R - 30, 10, 2, BLACK, .5f); spoke(a, 76, R - 33, 7, .3f, AMBER, 1);
    hexagon(C, C, 62, AMBER, .78f);
    if (!ok) { text(C, C + 5, "SUN", 14, AMBER); return; }
    const char *what = h < r ? "SUNRISE" : h < s ? "SUNSET" : "SUNRISE"; double at = h < r ? r : s;
    if (h >= s) { sun(n + 86400, &r2, &s2); at = r2 + 24; }
    int m = (int)lround((at - h) * 60), c = (int)lround(at * 60) % 1440; char b[32], e[16];
    if (m >= 60) snprintf(b, sizeof b, "%dh %02dm", m / 60, m % 60); else snprintf(b, sizeof b, "%d min", m);
    snprintf(e, sizeof e, "%02d:%02d", c / 60, c % 60); text(C, C - 21, what, 12, AMBER); text(C, C + 5, b, 21, WHITE); text(C, C + 25, e, 11, SOFT);
}
static double song(void) { double p = songpos + (playing ? mono() - songat : 0); return songlen > 0 ? p < 0 ? 0 : p > songlen ? songlen : p : 0; }
static void build_music(void) {                   // the ticks themselves are drawn live, see compose()
    if (songlen > 0 && title[0]) { float a = song() / songlen * 360; if (a > .3f) { arc(R - 25, 4.5f, 0, a, BLACK, .38f); arc(R - 25, 2, 0, a, AMBER, .9f); } }
    hexagon(C, C, 74, AMBER, .78f); const float W = 116; const char *t = title[0] ? title : "Nothing playing"; float z = 25, drop = artist[0] ? 0 : 6;     // larger than on the other faces, to read the song from afar
    while (z > 18 && width(t, z) > W) z -= .5f;
    if (width(t, z) <= W) { text(C, C - 26 + drop, state, 13, CYAN); text(C, C + 6 + drop, t, z, WHITE); if (artist[0]) fitted(C, C + 29, artist, 13, SOFT, W); return; }
    char a[256], b[260]; size_t n = strlen(t), cutat = 0, any = 0; z = 17;                      // two lines, broken between words when possible
    for (size_t i = 1; i <= n; i++) { if ((t[i] & 0xc0) == 0x80) continue; memcpy(a, t, i); a[i] = 0; if (width(a, z) > W) break; any = i; if (t[i] == ' ') cutat = i; }
    if (!cutat || cutat * 3 < any) cutat = any;
    memcpy(a, t, cutat); a[cutat] = 0; const char *rest = t + cutat; while (*rest == ' ') rest++; snprintf(b, sizeof b, "%s", rest);
    text(C, C - 30 + drop, state, 12, CYAN); text(C, C - 7 + drop, a, z, WHITE); fitted(C, C + 13 + drop, b, z, WHITE, W); if (artist[0]) fitted(C, C + 35, artist, 13, SOFT, 108);
}
static void cell(float cx, float cy, float r, Rgb c, float fill, float from, float line, Rgb lc) {      // flat little hexagon; filled below y = from
    EACH(cx - r - 2, cy - r - 2, cx + r + 2, cy + r + 2) { float d = hexd(x + .5f - cx, y + .5f - cy, r), in = cl(.5f - d, 0, 1); if (d > 2) continue; if (fill > 0) over(x, y, c, in * cl(y + 1 - from, 0, 1) * fill); if (line > 0) over(x, y, lc, cl(1.1f - fabsf(d + .6f), 0, 1) * line); }
}
static void build_screen(void) {
    static const float ang[7] = {0, -30, 30, 90, 150, 210, 270}; static const char *wd[] = {"THU", "FRI", "SAT", "SUN", "MON", "TUE", "WED"}; int t = today();    // clockwise from the top left, oldest first
    for (int i = 0; i < 7; i++) {
        int d = i ? t - 7 + i : t; float a = ang[i] / 57.29578f, cx = C + (i ? sinf(a) * 118 : 0), cy = C - (i ? cosf(a) * 118 : 0), r = 64; double s = day_total(d); Rgb line = i ? PURPLE : WHITE; char b[24];
        EACH(cx - r, cy - r, cx + r, cy + r) over(x, y, GLASS, cl(.5f - hexd(x + .5f - cx, y + .5f - cy, r), 0, 1) * .78f);
        if (s >= 0) cell(cx, cy, r, PURPLE, .42f, cy + r - 2 * r * cl(s / 28800, 0, 1), 0, line);
        EACH(cx - r - 4, cy - r - 4, cx + r + 4, cy + r + 4) { float e = fabsf(hexd(x + .5f - cx, y + .5f - cy, r)); if (e > 3) continue; over(x, y, BLACK, cl(2.5f - e, 0, 1) * (s < 0 && i ? .4f : .9f)); over(x, y, line, cl(1.15f - e, 0, 1) * (s < 0 && i ? .3f : .9f)); }
        int m = (int)(s / 60); if (s < 0) strcpy(b, "\xe2\x80\x93"); else if (m >= 60) snprintf(b, sizeof b, "%dh %02d", m / 60, m % 60); else snprintf(b, sizeof b, "%dm", m);
        text(cx, cy - 15, i ? wd[d % 7] : "TODAY", 12, i ? (s < 0 ? SOFT : PURPLE) : AMBER); text(cx, cy + 10, b, i ? 19 : 22, s < 0 ? SOFT : WHITE); if (!i && !tracking) text(cx, cy + 29, "OFF", 11, SOFT);
    }
}
static void build_code(void) {
    static const int dq[6] = {1, 0, -1, -1, 0, 1}, dr[6] = {0, 1, 1, 0, -1, -1}; int d = today(); float p = 34;
    for (int ringn = 2; ringn <= 5; ringn++) {                          // clockwise from the top left corner of each ring, newest first
        int q = 0, w = -ringn;
        for (int side = 0; side < 6; side++) for (int k = 0; k < ringn; k++, d--) {
            int l = level_on(d); float cx = C + p * (q + w / 2.f), cy = C + p * .8660254f * w, a = l > 0 ? (float[]){0, .34f, .55f, .77f, 1}[l] : 0;
            cell(cx, cy, 18, BLACK, l > 0 ? .5f : .22f, 0, 0, BLACK); cell(cx, cy, 17, PURPLE, a, 0, l > 0 ? .9f : havecode ? .32f : .14f, PURPLE); q += dq[side]; w += dr[side];
        }
    }
    hexagon(C, C, 50, havecode ? AMBER : SOFT, .78f); if (!havecode) { text(C, C + 5, "NO DATA", 11, SOFT); return; }
    char b[16]; int n = streak(); snprintf(b, sizeof b, "%d", n); text(C, C + 7, b, 32, WHITE); text(C, C + 25, n == 1 ? "day" : "days", 12, AMBER);
}
static void draw(int f, uint32_t *to) {
    static Canvas scratch; cv = &scratch; memset(scratch, 0, sizeof scratch);
    if (f == DAY) build_day(); else if (f == SCREEN) build_screen(); else if (f == CODE) build_code(); else build_music();
    float *p = &scratch[0][0][0]; for (int i = 0; i < N * N; i++, p += 4) to[i] = gam(p[3]) << 24 | gam(p[0]) << 16 | gam(p[1]) << 8 | gam(p[2]);
    madvise((void *)(((uintptr_t)scratch + 4095) & ~4095UL), sizeof scratch - 8192, MADV_DONTNEED);       // the drawing canvas is only needed while building
}

static void build(int f) { part = 0; draw(f, facepx[f]); }

// Ring pixels are looked up once, so a music frame costs only a few operations each.
typedef struct { uint16_t x, y; uint8_t band; bool big; float side, along; } Ring; static Ring *ring; static int nring;
static void ring_init(void) {
    ring = malloc(sizeof *ring * N * N);
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
        float px = x + .5f - C, py = y + .5f - C, r = hypotf(px, py); if (r < 160 || r > R + 16) continue;
        int i = (int)roundf(atan2f(px, -py) * 57.29578f / 3.75f); float t = i * 3.75f / 57.29578f, side = fabsf(px * cosf(t) + py * sinf(t)); bool big = i % 24 == 0; if (side > 2.7f) continue;
        ring[nring++] = (Ring){x, y, (uint8_t)cl(47 - abs(i), 0, HALF - 1), big, side - (big ? 1 : .65f), px * sinf(t) - py * cosf(t)};       // bass at the bottom
    }
    ring = realloc(ring, sizeof *ring * nring);
}
static int fa = DAY, fb = DAY; static float mixf = 1, barsa = 0, hint = 0;     // cross-fade from fa to fb; barsa: how visible the sound bars were in fa
static bool musicon;
static uint8_t gam(float v) { return (uint8_t)(cl(v, 0, 1) * 255 + .5f); }
static float ease(void) { return mixf * mixf * (3 - 2 * mixf); }
static float barsnow(void) { float e = ease(); return barsa * (1 - e) + (fb == MUSIC) * e; }
static uint32_t layer[2][2][N * N]; static bool grow;                         // Your day <-> Music: one center hexagon that changes size
static void put(uint32_t *o, Rgb c, float a);
static void mix2(uint32_t *out, const uint32_t *a, const uint32_t *b) { uint32_t m = (uint32_t)(ease() * 256), k = 256 - m; for (int i = 0; i < N * N; i++) { uint32_t p = a[i], q = b[i]; out[i] = (((p & 0xff00ff) * k + (q & 0xff00ff) * m) >> 8 & 0xff00ff) | (((p >> 8 & 0xff00ff) * k + (q >> 8 & 0xff00ff) * m) & 0xff00ff00); } }
static void blend(uint32_t *out) {
    if (mixf < 1 && grow) {
        static uint32_t tx[N * N]; mix2(out, layer[0][0], layer[1][0]); float e = ease(), r = 62 + 12 * (fb == MUSIC ? e : 1 - e);
        EACH(C - r - 4, C - r - 4, C + r + 4, C + r + 4) { float d = hexd(x + .5f - C, y + .5f - C, r); if (d > 3) continue; uint32_t *o = &out[y * N + x]; put(o, GLASS, cl(.5f - d, 0, 1) * .78f); put(o, BLACK, cl(2.5f - fabsf(d), 0, 1) * .9f); put(o, AMBER, cl(1.15f - fabsf(d), 0, 1) * .9f); }
        mix2(tx, layer[0][1], layer[1][1]);
        EACH(C - 80, C - 80, C + 80, C + 80) { uint32_t t = tx[y * N + x], *o = &out[y * N + x], v = *o, k = 255 - (t >> 24), z = 0; for (int b = 0; b < 32; b += 8) { uint32_t q = (t >> b & 255) + ((v >> b & 255) * k + 127) / 255; z |= (q > 255 ? 255 : q) << b; } *o = z; }
        return;
    }
    if (mixf >= 1) { memcpy(out, facepx[fb], sizeof facepx[0]); return; }
    mix2(out, facepx[fa], facepx[fb]);
}
static void put(uint32_t *o, Rgb c, float a) { uint32_t v = *o; float k = 1 - a, s = 1 / 255.f; *o = gam((v >> 24) * s * k + a) << 24 | gam((v >> 16 & 255) * s * k + c.r * a) << 16 | gam((v >> 8 & 255) * s * k + c.g * a) << 8 | gam((v & 255) * s * k + c.b * a); }
static void compose(uint32_t *out) {
    blend(out); float m = barsnow();
    if (m > 0) for (int i = 0; i < nring; i++) {
        Ring *q = &ring[i]; float v = shown[q->band], in = fminf(q->big ? R - 17 : R - 8, R - 8 - 13 * v), top = R + 11 * v, e = fmaxf(in - q->along, q->along - top);      // silent: exactly a tick
        float d = cl(.5f - fmaxf(q->side - (q->big ? 1.1f : .95f), e - 1), 0, 1) * .38f * m, a = cl(.5f - fmaxf(q->side, e), 0, 1) * (q->big ? .95f : .8f + .15f * v) * m; if (d <= 0 && a <= 0) continue;
        float h = cl(v * 1.5f - .25f, 0, 1); Rgb c = q->big ? WHITE : (Rgb){PURPLE.r + (CYAN.r - PURPLE.r) * h, PURPLE.g + (CYAN.g - PURPLE.g) * h, PURPLE.b + (CYAN.b - PURPLE.b) * h}; uint32_t *o = &out[q->y * N + q->x]; if (d > 0) put(o, BLACK, d); if (a > 0) put(o, c, a);
    }
    if (hint > 0) for (int i = 0; i < FACES; i++) {                       // four quiet dots under the dial while switching
        float cx = C + (i - 1.5f) * 13, cy = N - 9; bool on = i == fb; Rgb c = on ? AMBER : SOFT; float al = hint * (on ? 1 : i == MUSIC && !musicon ? .22f : .6f);
        EACH(cx - 5, cy - 5, cx + 5, cy + 5) { float d = hypotf(x + .5f - cx, y + .5f - cy); put(&out[y * N + x], BLACK, cl(4.2f - d, 0, 1) * al * .5f); put(&out[y * N + x], c, cl(3.1f - d, 0, 1) * al); }
    }
}
static void go(int f) { if (f == fb) return; if (mixf < 1) { static uint32_t t[N * N]; blend(t); barsa = barsnow(); memcpy(facepx[SNAP], t, sizeof t); fa = SNAP; } else { fa = fb; barsa = fb == MUSIC; } build(f); fb = f; grow = (fa == DAY && fb == MUSIC) || (fa == MUSIC && fb == DAY); if (grow) for (int i = 0; i < 4; i++) { part = 1 + i % 2; draw(i < 2 ? fa : fb, layer[i / 2][i % 2]); } part = 0; mixf = 0; }

// ---------- players over D-Bus (libsystemd ships without headers here, so declare what is used) ----------
typedef struct sd_bus sd_bus; typedef struct sd_bus_message sd_bus_message; typedef struct sd_bus_slot sd_bus_slot; typedef struct { const char *name, *message; int need; } sd_bus_error; typedef int (*sd_cb)(sd_bus_message *, void *, sd_bus_error *);
int sd_bus_open_user(sd_bus **); int sd_bus_get_fd(sd_bus *); int sd_bus_get_events(sd_bus *); int sd_bus_process(sd_bus *, sd_bus_message **); int sd_bus_flush(sd_bus *); int sd_bus_add_match(sd_bus *, sd_bus_slot **, const char *, sd_cb, void *);
int sd_bus_call_method(sd_bus *, const char *, const char *, const char *, const char *, sd_bus_error *, sd_bus_message **, const char *, ...); int sd_bus_get_property(sd_bus *, const char *, const char *, const char *, const char *, sd_bus_error *, sd_bus_message **, const char *); int sd_bus_get_property_string(sd_bus *, const char *, const char *, const char *, const char *, sd_bus_error *, char **);
int sd_bus_message_read_strv(sd_bus_message *, char ***); int sd_bus_message_enter_container(sd_bus_message *, char, const char *); int sd_bus_message_exit_container(sd_bus_message *); int sd_bus_message_read_basic(sd_bus_message *, char, void *); int sd_bus_message_skip(sd_bus_message *, const char *); int sd_bus_message_peek_type(sd_bus_message *, char *, const char **); sd_bus_message *sd_bus_message_unref(sd_bus_message *); int sd_bus_set_method_call_timeout(sd_bus *, uint64_t);
static sd_bus *bus; static double query_at; static const char *MP = "/org/mpris/MediaPlayer2", *PL = "org.mpris.MediaPlayer2.Player";
static int changed(sd_bus_message *m, void *u, sd_bus_error *e) { (void)m; (void)u; (void)e; if (!query_at) query_at = mono() + .06; return 0; }
static void metadata(sd_bus_message *m) {
    const char *k, *sig, *s; char ty;
    if (sd_bus_message_enter_container(m, 'a', "{sv}") <= 0) return;
    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        sd_bus_message_read_basic(m, 's', &k); sd_bus_message_peek_type(m, &ty, &sig);
        char *dst = !strcmp(k, "xesam:title") ? title : !strcmp(k, "xesam:artist") ? artist : NULL; size_t cap = 256;
        if (dst && !strcmp(sig, "s")) { sd_bus_message_enter_container(m, 'v', "s"); if (sd_bus_message_read_basic(m, 's', &s) > 0) snprintf(dst, cap, "%s", s); sd_bus_message_exit_container(m); }
        else if (dst && !strcmp(sig, "as")) { sd_bus_message_enter_container(m, 'v', "as"); sd_bus_message_enter_container(m, 'a', "s"); while (sd_bus_message_read_basic(m, 's', &s) > 0) if (!*dst) snprintf(dst, cap, "%s", s); sd_bus_message_exit_container(m); sd_bus_message_exit_container(m); }
        else if (!strcmp(k, "mpris:length") && sig && strchr("xtiud", *sig)) { union { int64_t x; int32_t i; uint32_t u; double d; } v = {0}; char t[2] = {*sig, 0}; sd_bus_message_enter_container(m, 'v', t); sd_bus_message_read_basic(m, *sig, &v); sd_bus_message_exit_container(m); songlen = (*sig == 'd' ? v.d : *sig == 'i' ? v.i : *sig == 'u' ? v.u : (double)v.x) / 1e6; if (songlen < 1 || songlen > 1e6) songlen = 0; }
        else sd_bus_message_skip(m, "v");
        sd_bus_message_exit_container(m);
    }
}
static bool query_players(void) {                 // true when what is shown has changed
    char ot[256], oa[256]; bool op = playing, paused = false; const char *os = state; double ol = songlen, was = song(); strcpy(ot, title); strcpy(oa, artist); sd_bus_message *m = NULL; char **names = NULL; playing = false;
    if (sd_bus_call_method(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames", NULL, &m, "") >= 0) sd_bus_message_read_strv(m, &names);
    sd_bus_message_unref(m); songpos = was; songat = mono();
    for (char **n = names; n && *n; n++) {
        char *st = NULL; if (!playing && !strncmp(*n, "org.mpris.MediaPlayer2.", 23) && !strstr(*n, "playerctld") && sd_bus_get_property_string(bus, *n, MP, PL, "PlaybackStatus", NULL, &st) >= 0 && st) {
            if (!strcmp(st, "Paused")) paused = true;
            else if (!strcmp(st, "Playing")) {
                playing = true; title[0] = artist[0] = 0; songlen = songpos = 0; m = NULL; if (sd_bus_get_property(bus, *n, MP, PL, "Metadata", NULL, &m, "a{sv}") >= 0) metadata(m);
                sd_bus_message_unref(m); m = NULL; int64_t us = 0; if (sd_bus_get_property(bus, *n, MP, PL, "Position", NULL, &m, "x") >= 0 && sd_bus_message_read_basic(m, 'x', &us) > 0) songpos = us / 1e6;
                sd_bus_message_unref(m); songat = mono(); if (!title[0]) strcpy(title, "Untitled");
            }
        } free(st); free(*n);
    } free(names); state = playing ? "PLAYING" : paused ? "PAUSED" : "STOPPED";
    return op != playing || state != os || ol != songlen || fabs(song() - was) > 1.5 || strcmp(ot, title) || strcmp(oa, artist);
}

// ---------- sound ----------
static pid_t cava; static int cavafd = -1; static char cavaconf[600];
static void cava_stop(void) { if (cava > 0) { kill(cava, SIGTERM); waitpid(cava, NULL, 0); } if (cavafd >= 0) close(cavafd); cava = 0; cavafd = -1; }
static void cava_start(void) {
    if (cava) return;
    FILE *f = fopen(cavaconf, "w"); if (!f) return;
    fprintf(f, "[general]\nframerate = 60\nbars = %d\nsleep_timer = 1\n[output]\nmethod = raw\nchannels = mono\nraw_target = /dev/stdout\ndata_format = binary\nbit_format = 8bit\n[smoothing]\nnoise_reduction = 72\n", HALF); const char *src = getenv("DIAL_SOURCE"); if (src) fprintf(f, "[input]\nmethod = pulse\nsource = %s\n", src); fclose(f);
    int p[2]; if (pipe2(p, O_CLOEXEC)) return;
    pid_t me = getpid(); cava = fork();
    if (!cava) { prctl(PR_SET_PDEATHSIG, SIGTERM); if (getppid() != me) _exit(0); sigset_t none; sigemptyset(&none); sigprocmask(SIG_SETMASK, &none, NULL); dup2(p[1], 1); int n = open("/dev/null", O_RDWR); dup2(n, 0); dup2(n, 2); execlp("cava", "cava", "-p", cavaconf, NULL); _exit(127); }
    close(p[1]); if (cava < 0) { cava = 0; close(p[0]); return; } cavafd = p[0]; fcntl(cavafd, F_SETFL, O_NONBLOCK);
}
static bool cava_read(void) {                     // keep only the newest complete frame
    static unsigned char b[HALF * 64]; static int have; bool got = false; ssize_t n;
    while ((n = read(cavafd, b + have, sizeof b - have)) > 0) { have += n; int full = have / HALF; if (full) { for (int i = 0; i < HALF; i++) level[i] = b[(full - 1) * HALF + i] / 255.f; memmove(b, b + full * HALF, have - full * HALF); have -= full * HALF; got = true; } }
    if (n == 0) { close(cavafd); cavafd = -1; have = 0; } return got;
}

// ---------- is the dial hidden behind windows? ----------
static char *hypr(const char *cmd) {
    static char buf[1 << 18]; const char *rt = getenv("XDG_RUNTIME_DIR"), *sg = getenv("HYPRLAND_INSTANCE_SIGNATURE"); if (!rt || !sg) return NULL;
    struct sockaddr_un a = {.sun_family = AF_UNIX}; if (snprintf(a.sun_path, sizeof a.sun_path, "%s/hypr/%s/.socket.sock", rt, sg) >= (int)sizeof a.sun_path) return NULL;
    int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0); struct timeval tv = {0, 200000}; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv); size_t n = 0; ssize_t r;
    if (!connect(s, (void *)&a, sizeof a) && write(s, cmd, strlen(cmd)) > 0) while (n < sizeof buf - 1 && (r = read(s, buf + n, sizeof buf - 1 - n)) > 0) n += r;
    close(s); buf[n] = 0; return n ? buf : NULL;
}
static bool covered(void) {                       // a see-through terminal does not count as covering
    char *s = hypr("j/activeworkspace"), *p; if (!s || !(p = strstr(s, "\"id\":"))) return false;
    int ws = atoi(p + 5); if (!(s = hypr("j/clients"))) return false;
    for (char *c = s; (c = strstr(c, "\"address\":")); c++) {
        char *end = strstr(c + 1, "\"address\":"), *at = strstr(c, "\"at\":"), *sz = strstr(c, "\"size\":"), *w = strstr(c, "\"workspace\":"), *cls = strstr(c, "\"class\":"), *hid = strstr(c, "\"hidden\":"); int x, y, ww, hh;
        if (!at || !sz || !w || !cls || (end && cls > end) || !(w = strstr(w, "\"id\":")) || atoi(w + 5) != ws || (hid && !strncmp(hid + 9, " true", 5))) continue;
        if (sscanf(at + 5, " [%d, %d", &x, &y) != 2 || sscanf(sz + 7, " [%d, %d", &ww, &hh) != 2 || !strncmp(cls + 8, " \"org.gnome.Terminal", 20) || !strncmp(cls + 8, " \"kitty", 7)) continue;
        if (x <= posx - 190 && y <= posy - 190 && x + ww >= posx + 190 && y + hh >= posy + 190) return true;
    }
    return false;
}

// ---------- wayland ----------
static struct wl_display *dpy; static struct wl_compositor *comp; static struct wl_shm *shm; static struct zwlr_layer_shell_v1 *shell; static struct wl_seat *seat; static struct wl_pointer *ptr; static struct ext_idle_notifier_v1 *idler; static struct wl_surface *surf;
static struct { struct wl_buffer *b; uint32_t *px; bool busy; } bufs[3]; static bool configured, waiting, dirty = true; static int manual = -1; static double manual_at = -100; static long frames; static double sent;
static void nop() {}
static void released(void *d, struct wl_buffer *b) { (void)b; *(bool *)d = false; } static const struct wl_buffer_listener buf_l = {released};
static void framed(void *d, struct wl_callback *c, uint32_t t) { (void)d; (void)t; wl_callback_destroy(c); waiting = false; } static const struct wl_callback_listener frame_l = {framed};
static void conf(void *d, struct zwlr_layer_surface_v1 *l, uint32_t s, uint32_t w, uint32_t h) { (void)d; (void)w; (void)h; zwlr_layer_surface_v1_ack_configure(l, s); configured = true; }
static bool quit; static void gone(void *d, struct zwlr_layer_surface_v1 *l) { (void)d; (void)l; quit = true; } static const struct zwlr_layer_surface_v1_listener ls_l = {conf, gone};
static bool playing; static double stopped_at = -100;
static bool music_on(void) { return playing || mono() - stopped_at < 5; }
static int face(void) { if (manual >= 0 && mono() - manual_at < 30 && (manual != MUSIC || music_on())) return manual; manual = -1; return music_on() ? MUSIC : DAY; }
static void step(int by) { int f = face(); do f = (f + by + FACES) % FACES; while (f == MUSIC && !music_on()); manual = f; manual_at = mono(); }
static struct { uint32_t source; int notch; float sum; bool done; double last; } sc = {.source = 99};       // one wheel notch or one touchpad swipe moves one face
static void src(void *d, struct wl_pointer *p, uint32_t s) { (void)d; (void)p; sc.source = s; }
static void notch(void *d, struct wl_pointer *p, uint32_t a, int32_t v) { (void)d; (void)p; if (!a) sc.notch += v; }
static void axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v) { (void)d; (void)p; (void)t; if (a) return; if (mono() - sc.last > .25) { sc.sum = 0; sc.done = false; } sc.last = mono(); sc.sum += wl_fixed_to_double(v); }
static void axstop(void *d, struct wl_pointer *p, uint32_t t, uint32_t a) { (void)d; (void)p; (void)t; if (!a) { sc.sum = 0; sc.done = false; } }
static void pframe(void *d, struct wl_pointer *p) {
    (void)d; (void)p; if (sc.notch) { step(sc.notch > 0 ? 1 : -1); sc.sum = 0; }
    else if (sc.source != WL_POINTER_AXIS_SOURCE_WHEEL && !sc.done && fabsf(sc.sum) > 12) { step(sc.sum > 0 ? 1 : -1); sc.done = true; }
    sc.notch = 0; sc.source = 99;
}
static const struct wl_pointer_listener ptr_l = {.enter = nop, .leave = nop, .motion = nop, .button = nop, .axis = axis, .frame = pframe, .axis_source = src, .axis_stop = axstop, .axis_discrete = notch, .axis_value120 = nop, .axis_relative_direction = nop};
static void idled(void *d, struct ext_idle_notification_v1 *n) { (void)d; (void)n; account(); away = true; }
static void resumed(void *d, struct ext_idle_notification_v1 *n) { (void)d; (void)n; account(); away = false; } static const struct ext_idle_notification_v1_listener idle_l = {idled, resumed};
static void caps(void *d, struct wl_seat *s, uint32_t c) { (void)d; if ((c & WL_SEAT_CAPABILITY_POINTER) && !ptr) { ptr = wl_seat_get_pointer(s); wl_pointer_add_listener(ptr, &ptr_l, NULL); } } static const struct wl_seat_listener seat_l = {caps, nop};
static void reg(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v) {
    (void)d; if (!strcmp(i, "wl_compositor")) comp = wl_registry_bind(r, n, &wl_compositor_interface, 4); else if (!strcmp(i, "ext_idle_notifier_v1")) idler = wl_registry_bind(r, n, &ext_idle_notifier_v1_interface, v < 2 ? v : 2); else if (!strcmp(i, "wl_shm")) shm = wl_registry_bind(r, n, &wl_shm_interface, 1);
    else if (!strcmp(i, "zwlr_layer_shell_v1")) shell = wl_registry_bind(r, n, &zwlr_layer_shell_v1_interface, v < 4 ? v : 4); else if (!strcmp(i, "wl_seat") && !seat) { seat = wl_registry_bind(r, n, &wl_seat_interface, v < 5 ? v : 5); wl_seat_add_listener(seat, &seat_l, NULL); }
}
static const struct wl_registry_listener reg_l = {reg, nop};
static void commit(void) {
    int i = 0; while (i < 3 && bufs[i].busy) i++;
    if (i == 3) return;
    compose(bufs[i].px); bufs[i].busy = true; wl_surface_attach(surf, bufs[i].b, 0, 0); wl_surface_damage_buffer(surf, 0, 0, N, N); wl_callback_add_listener(wl_surface_frame(surf), &frame_l, NULL); wl_surface_commit(surf); waiting = true; dirty = false; frames++; sent = mono();
}
static void die(const char *m) { fprintf(stderr, "magellan-dial: %s\n", m); exit(1); }

int main(int argc, char **argv) {
    ssize_t l = readlink("/proc/self/exe", dir, sizeof dir - 1); if (l > 0) { dir[l] = 0; *strrchr(dir, '/') = 0; }
    settings(); if (FT_Init_FreeType(&ft)) die("no freetype"); ring_init(); const char *rt = getenv("XDG_RUNTIME_DIR"); if (!rt) rt = "/tmp"; 
    data_paths(); const char *base = getenv("DIAL_DATA") ? datadir : rt; char p[500]; snprintf(cavaconf, sizeof cavaconf, "%s/magellan-dial-cava.conf", base); snprintf(p, sizeof p, "%s/magellan-dial.lock", base);
    if (argc > 1 && (!strcmp(argv[1], "next") || !strcmp(argv[1], "tracking") || !strcmp(argv[1], "delete-data"))) {      // small commands for the running dial
        int fd = open(p, O_RDWR | O_CLOEXEC), pid = 0; char b[16] = {0}; if (fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) && read(fd, b, 15) > 0) pid = atoi(b);
        if (*argv[1] == 'n') { if (pid < 2) die("the dial is not running"); return kill(pid, SIGUSR1) != 0; }
        if (*argv[1] == 'd') { unlink(timefile); char t[470]; snprintf(t, sizeof t, "%s.new", timefile); unlink(t); if (pid > 1) kill(pid, SIGHUP); puts("Screen time data deleted."); return 0; }
        if (argc < 3 || (strcmp(argv[2], "on") && strcmp(argv[2], "off"))) die("use: tracking on | tracking off");
        if (!strcmp(argv[2], "on")) unlink(offfile); else { int o = open(offfile, O_WRONLY | O_CREAT | O_CLOEXEC, 0600); if (o < 0) die("cannot write the switch file"); close(o); }
        if (pid > 1) kill(pid, SIGUSR2); printf("Screen time tracking is %s.\n", argv[2]); return 0;
    }
    use_load(); if (github[0]) code_parse(codefile, false);
    if (argc > 3 && !strcmp(argv[1], "--render")) {          // --render file face [hour title artist percent]: draws off screen
        int f = atoi(argv[3]); if (argc > 4) fakehour = atof(argv[4]); if (argc > 6) { snprintf(title, 256, "%s", argv[5]); snprintf(artist, 256, "%s", argv[6]); state = "PLAYING"; } if (argc > 7) { songlen = 100; songpos = atof(argv[7]); songat = mono(); }
        for (int i = 0; i < HALF; i++) shown[i] = argc > 5 && !getenv("DIAL_SILENT") ? cl((.9f - i * .014f) * (.45f + .55f * fabsf(sinf(i * 1.7f) * cosf(i * .6f))), 0, 1) : 0;
        build(DAY); if (getenv("DIAL_MIX")) { musicon = true; go(f); mixf = atof(getenv("DIAL_MIX")); } fb = f; hint = getenv("DIAL_HINT") != NULL; build(f); uint32_t *o = malloc(N * N * 4); double t = mono(); for (int i = 0; i < 100; i++) compose(o); printf("compose %.2f ms\n", (mono() - t) * 10); FILE *o2 = fopen(argv[2], "wb"); if (!o2) return 1; fwrite(o, 4, N * N, o2); fclose(o2); return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--selftest")) {        // feeds made-up scroll events to the real handlers
        #define WHEEL(v) (src(0, 0, 0), notch(0, 0, 0, v), axis(0, 0, 0, 0, wl_fixed_from_int(15 * (v))), pframe(0, 0))
        #define FINGER(v) (src(0, 0, 1), axis(0, 0, 0, 0, wl_fixed_from_int(v)), pframe(0, 0))
        printf("start %d;", face()); for (int i = 0; i < 4; i++) { WHEEL(1); printf(" %d", face()); } WHEEL(-1); printf("; back %d;", face()); manual = -1; for (int i = 0; i < 30; i++) FINGER(4); printf(" one long swipe %d;", face()); axstop(0, 0, 0, 0); FINGER(8); FINGER(8); printf(" second swipe %d;", face());
        manual = -1; playing = true; printf(" playing: %d", face()); for (int i = 0; i < 4; i++) { WHEEL(1); printf(" %d", face()); } WHEEL(1); manual_at -= 31; printf("; after 30 s %d", face()); playing = false; printf(", stopped %d\n", face());
        nuse = 0; tracking = true; strcpy(app, "test"); since = mono() - 30; sinceday = today() - 1; account(); printf("midnight: yesterday %.0f s, today %.0f s;", day_total(today() - 1), day_total(today())); since = mono() - 500; account(); printf(" after a gap %.0f s\n", day_total(today())); return 0;
    }
    double life = argc > 2 && !strcmp(argv[1], "--for") ? atof(argv[2]) : 0, born = mono();     // --for seconds: a short trial that removes itself
    int lock = open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600); if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB)) die("already running");
    if (ftruncate(lock, 0) || dprintf(lock, "%d", getpid()) < 0) die("cannot write the lock file");
    sigset_t ss; sigemptyset(&ss); sigaddset(&ss, SIGTERM); sigaddset(&ss, SIGINT); sigaddset(&ss, SIGUSR1); sigaddset(&ss, SIGUSR2); sigaddset(&ss, SIGCHLD); sigaddset(&ss, SIGHUP); sigprocmask(SIG_BLOCK, &ss, NULL); signal(SIGPIPE, SIG_IGN); int sfd = signalfd(-1, &ss, SFD_CLOEXEC | SFD_NONBLOCK);
    if (!(dpy = wl_display_connect(NULL))) die("no Wayland display");
    wl_registry_add_listener(wl_display_get_registry(dpy), &reg_l, NULL); wl_display_roundtrip(dpy); if (!comp || !shm || !shell) die("compositor lacks layer-shell");
    int fd = memfd_create("dial", MFD_CLOEXEC); size_t one = N * N * 4; if (ftruncate(fd, one * 3)) die("no memory"); uint32_t *map = mmap(NULL, one * 3, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); if (map == MAP_FAILED) die("no memory");
    struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, one * 3); for (int i = 0; i < 3; i++) { bufs[i].px = map + i * N * N; bufs[i].b = wl_shm_pool_create_buffer(pool, i * one, N, N, N * 4, WL_SHM_FORMAT_ARGB8888); wl_buffer_add_listener(bufs[i].b, &buf_l, &bufs[i].busy); }
    surf = wl_compositor_create_surface(comp); struct zwlr_layer_surface_v1 *ls = zwlr_layer_shell_v1_get_layer_surface(shell, surf, NULL, life && getenv("DIAL_TOP") ? 2 : 1, "magellan-dial");
    zwlr_layer_surface_v1_add_listener(ls, &ls_l, NULL); zwlr_layer_surface_v1_set_size(ls, N, N); zwlr_layer_surface_v1_set_anchor(ls, 1 | 4); zwlr_layer_surface_v1_set_exclusive_zone(ls, -1); zwlr_layer_surface_v1_set_margin(ls, posy - N / 2, 0, 0, posx - N / 2);
    struct wl_region *rg = wl_compositor_create_region(comp); for (int y = -190; y < 190; y += 10) { int h = (int)sqrtf(190 * 190 - (y + 5) * (y + 5)); wl_region_add(rg, N / 2 - h, N / 2 + y, 2 * h, 10); } wl_surface_set_input_region(surf, rg); wl_region_destroy(rg);   // only the circle reacts
    wl_surface_commit(surf); while (!configured) if (wl_display_dispatch(dpy) < 0) die("display closed");
    if (sd_bus_open_user(&bus) >= 0) { sd_bus_set_method_call_timeout(bus, 400000); sd_bus_add_match(bus, NULL, "type='signal',interface='org.freedesktop.DBus.Properties',member='PropertiesChanged',path='/org/mpris/MediaPlayer2'", changed, NULL); sd_bus_add_match(bus, NULL, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0namespace='org.mpris.MediaPlayer2'", changed, NULL); sd_bus_add_match(bus, NULL, "type='signal',interface='org.mpris.MediaPlayer2.Player',member='Seeked',path='/org/mpris/MediaPlayer2'", changed, NULL); query_players(); } else bus = NULL;
    int tfd = timerfd_create(CLOCK_REALTIME, TFD_CLOEXEC | TFD_NONBLOCK); struct itimerspec it = {{60, 0}, {time(NULL) / 60 * 60 + 60, 0}}; timerfd_settime(tfd, TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET, &it, NULL);   // on the minute, also right after resume
    if (idler && seat) ext_idle_notification_v1_add_listener((wl_proxy_get_version((struct wl_proxy *)idler) >= 2 ? ext_idle_notifier_v1_get_input_idle_notification : ext_idle_notifier_v1_get_idle_notification)(idler, getenv("DIAL_IDLE") ? atoi(getenv("DIAL_IDLE")) : 180000, seat), &idle_l, NULL);
    events_open(); account(); code_fetch(); fb = face(); build(fb); int codeday = today(); double hint_at = -100, arcat = 0, syncat = 0; double last = 0, look = 0, cavatry = 0; bool hidden = false;
    while (!quit) {
        double n = mono(); if (life && n - born > life) break;
        if (bus) { int r; while ((r = sd_bus_process(bus, NULL)) > 0) {} if (r < 0) bus = NULL; }   // before sleeping: calls may have queued signals
        if (query_at && n >= query_at) { query_at = 0; bool was = playing; if (query_players()) { if (fb == MUSIC) build(MUSIC); dirty = true; if (was && !playing) stopped_at = n; if (!was && playing) manual = -1; } }
        int f = face(); musicon = music_on(); if (f != fb) { go(f); if (manual >= 0) hint_at = n; }
        float hv = cl((1.2f - (float)(n - hint_at)) / .2f, 0, 1); bool fading = mixf < 1 || hv != hint, music = f == MUSIC && playing;
        if (music && n >= look) { hidden = (waiting && n - sent > 1) || (!(life && getenv("DIAL_TOP")) && covered()); look = n + 1.5; }
        if (!music) hidden = false;
        if (music && !hidden) { if (!cava && n >= cavatry) { cava_start(); cavatry = n + 5; } } else if (cava) { cava_stop(); memset(level, 0, sizeof level); }
        if (cava && cavafd < 0) cava_stop();
        if (music && !hidden && songlen > 0 && n >= arcat) { build(MUSIC); dirty = true; arcat = n + 1; if (n >= syncat) { syncat = n + 10; if (!query_at) query_at = n; } }      // progress moves once a second
        bool settling = false; for (int i = 0; i < HALF; i++) if (fabsf(shown[i] - level[i]) > .003f) settling = true;
        bool bars = settling && barsnow() > 0 && !hidden; double gate = sent + .0125 - n;       // bars at up to 72 fps, fades at full rate
        if ((dirty || fading || (bars && gate <= 0)) && !waiting) {
            float dt = last ? cl(n - last, 0, .05f) : .016f; last = n;
            if (mixf < 1) mixf = fminf(1, mixf + dt / .25f); hint = hv;
            for (int i = 0; i < HALF; i++) { shown[i] += (level[i] - shown[i]) * (1 - expf(-dt * 28)); if (fabsf(shown[i] - level[i]) <= .003f) shown[i] = level[i]; }
            commit(); continue;
        }
        if (!fading && !settling) last = 0;
        while (wl_display_prepare_read(dpy)) wl_display_dispatch_pending(dpy);
        wl_display_flush(dpy); if (bus) sd_bus_flush(bus);
        double to = 1e9; if (query_at) to = fmin(to, query_at - n); if (music) to = fmin(to, look - n); if (music && !hidden && songlen > 0) to = fmin(to, fmax(0, arcat - n)); if (bars && !waiting) to = fmin(to, fmax(gate, 0)); if (stopped_at > 0 && !playing && n - stopped_at < 5.1) to = fmin(to, 5.05 - (n - stopped_at)); if (manual >= 0) to = fmin(to, 30.05 - (n - manual_at)); if (hint > 0) to = fmin(to, fmax(0, 1.005 - (n - hint_at))); if (life) to = fmin(to, life - (n - born) + .01);
        struct pollfd pf[] = {{wl_display_get_fd(dpy), POLLIN, 0}, {sfd, POLLIN, 0}, {tfd, POLLIN, 0}, {bus ? sd_bus_get_fd(bus) : -1, bus ? sd_bus_get_events(bus) : 0, 0}, {cavafd, POLLIN, 0}, {evfd, POLLIN, 0}};
        poll(pf, 6, to > 1e8 ? -1 : to < 0 ? 0 : (int)(to * 1000) + 1);
        if (pf[0].revents & POLLIN) { if (wl_display_read_events(dpy) < 0) break; } else wl_display_cancel_read(dpy);
        if (pf[0].revents & (POLLERR | POLLHUP)) break;
        wl_display_dispatch_pending(dpy); if (pf[1].revents) {
            struct signalfd_siginfo si; while (read(sfd, &si, sizeof si) == sizeof si) {
                if (si.ssi_signo == SIGUSR1) step(1); else if (si.ssi_signo == SIGCHLD) { if (code_reap() && fb == CODE) { build(CODE); dirty = true; } }
                else if (si.ssi_signo == SIGUSR2) { account(); use_save(); tracking = access(offfile, F_OK) != 0; if (fb == SCREEN) { build(SCREEN); dirty = true; } } else if (si.ssi_signo == SIGHUP) { nuse = 0; usedirty = false; since = mono(); if (fb == SCREEN) { build(SCREEN); dirty = true; } }
                else quit = true;
            }
            if (quit) break;
        }
        if (pf[5].revents) events_read();
        if (pf[2].revents) { uint64_t v; if (read(tfd, &v, 8) < 0 && errno == ECANCELED) { it.it_value.tv_sec = time(NULL) / 60 * 60 + 60; timerfd_settime(tfd, TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET, &it, NULL); } tzset(); account(); use_save(); if (evfd < 0) events_open(); code_fetch(); if (fb == DAY || fb == SCREEN || (fb == CODE && codeday != today())) { build(fb); dirty = true; } codeday = today(); }
        if (pf[4].revents) cava_read();
    }
    account(); use_save(); if (fetcher > 0) { kill(fetcher, SIGTERM); waitpid(fetcher, NULL, 0); unlink(pagefile); } cava_stop(); unlink(cavaconf); if (life) printf("frames drawn: %ld\n", frames); fflush(stdout); return 0;
}
