#ifndef ATLAS_H
#define ATLAS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <cairo.h>
#define CAT_COUNT 8
#define QUERY_MAX 256
extern const char *categories[CAT_COUNT];
typedef struct {
    int mask, code;
    char *key, *display, *dispatcher, *arg, *submap, *label, *search;
    int category;
} Binding;
typedef struct {
    int category;
    char *label, *submap, *keys;
    size_t *members; size_t count;
} Group;
typedef struct {
    Binding *bindings; size_t count;
    Group *groups; size_t group_count;
} Model;
typedef struct {
    Model *model;
    char query[QUERY_MAX];
    int category; /* -1 = all */
    size_t scroll;
    int width, height;
    size_t visible, matches;
    int page;
} UI;
int model_load(Model *m, const char *file);
void model_free(Model *m);
bool group_matches(const Model *m, const Group *g, const char *query);
size_t group_indices(const UI *ui, size_t *out);
void ui_render(cairo_t *cr, UI *ui);
void ui_click(UI *ui, double x, double y, bool *close);
void ui_scroll(UI *ui, int delta);
void ui_category(UI *ui, int delta);
void ui_input(UI *ui, const char *utf8);
void ui_backspace(UI *ui);
void ui_clear(UI *ui);
#endif
