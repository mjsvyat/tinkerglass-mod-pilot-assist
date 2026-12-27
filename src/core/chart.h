/* chart.h - draws the downloaded map. No clock, no I/O. SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef PA_CHART_H
#define PA_CHART_H

#include "canvas.h"
#include "pack.h"

typedef struct { double lat, lon, mpp; int relief; const char *lang; } pa_view;        /* the middle, degrees; metres a pixel; relief: hills, else land use; lang: "name:ru" or NULL */

#define PA_CHART_CACHE 32
typedef struct {
    pa_pack pack;
    const tgf_font *font;
    int16_t *high;              /* the terrain, PA_HEIGHT_UNIT, hw x hh from the tile hx, hy; smoothed. NULL: none */
    uint8_t *light;             /* how much sun each of its points gets */
    int hx, hy, hw, hh;
    struct { int z, x, y; size_t n; uint8_t *b; unsigned used; } tile[PA_CHART_CACHE];
    size_t held;
    unsigned clock;
    float keep[24][4]; int keeps;       /* x0 y0 x1 y1 in the picture: no names there, the caller writes its own */
    float *acc; size_t acc_n;
} pa_chart;

int pa_chart_open(pa_chart *c, const uint8_t *file, size_t size, const tgf_font *font);           /* 0 or -1; the bytes stay the caller's, in use */
void pa_chart_close(pa_chart *c);
void pa_chart_draw(pa_chart *c, canvas_t *to, const pa_view *v);

void pa_chart_xy(const canvas_t *to, const pa_view *v, double lat, double lon, float *x, float *y);
void pa_chart_move(pa_view *v, double right, double down);              /* pixels */
int pa_chart_height(const pa_chart *c, double lat, double lon, double *m);                        /* 0: not known */

void pa_disc(canvas_t *to, float x, float y, float r, uint32_t argb);
void pa_ring(canvas_t *to, float x, float y, float r, float half, uint32_t argb);
void pa_halo_text(canvas_t *to, const tgf_font *f, int x, int baseline, const char *s, uint32_t rgb);

#endif
