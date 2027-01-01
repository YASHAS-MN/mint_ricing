#ifndef MAGELLAN_RENDER_H
#define MAGELLAN_RENDER_H
#include <cairo.h>
#include "metrics.h"
enum { WIDTH=338, HEIGHT=630 };
cairo_surface_t *load_tux(void);
void render(cairo_t *cr, cairo_surface_t *tux, const Stats *s);
#endif
