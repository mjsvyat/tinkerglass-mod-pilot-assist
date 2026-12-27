/*
 * draw.h - glowing lines and text on a see-through picture, and which tiles of it are in use: only those
 * are wiped and sent to the display. The idea of the tiles is Whoop Gates' (src/draw/neon.h, Quintin),
 * the text is OverLap's canvas.c. Both AGPL-3.0-or-later, see NOTICE.
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef PA_DRAW_H
#define PA_DRAW_H

#include <stdint.h>

#include "canvas.h"

#define PA_W 1920
#define PA_H 1080
#define PA_TILE 16
#define PA_TW (PA_W / PA_TILE)
#define PA_TH ((PA_H + PA_TILE - 1) / PA_TILE)

typedef struct { int x0, y0, x1, y1; } pa_box;                  /* x1, y1: the first ones outside */

typedef struct {
    uint32_t *px;               /* PA_W x PA_H, straight alpha, 0xAARRGGBB */
    uint8_t tile[PA_TW * PA_TH];
    pa_box clip;                /* the camera's picture on the panel */
    long lit;                   /* pixels worked on since the last wipe: what the drawing costs */
} pa_canvas;

typedef struct { float x, y, r, a; } pa_bead;                   /* a point of a line, its half width in pixels, its opacity 0..1 */

/* The middle of the screen: inside PA_CENTER_R nothing is brighter than the rest leaves it, PA_CENTER_SOFT further out nothing is dimmed */
#define PA_CENTER_R 170.0f
#define PA_CENTER_SOFT 90.0f

void pa_wipe(pa_canvas *c);
/* dim: 0 as it is, 1 nothing at all in the middle of the screen */
void pa_line(pa_canvas *c, pa_bead a, pa_bead b, uint32_t rgb, float dim);
/* The same for a wide line that is rather upright, without round ends: some five times as fast. Any other goes to pa_line */
void pa_column(pa_canvas *c, pa_bead a, pa_bead b, uint32_t rgb, float dim);
/* A soft light at an edge, w deep, high to both sides from the middle. side: -1 left, 1 right, -2 top, 2 bottom */
void pa_glow(pa_canvas *c, int side, int w, int high, float opacity, uint32_t rgb);
/* An arrow head at x, y that points to the angle (radians, 0 right, clockwise) */
void pa_arrow(pa_canvas *c, float x, float y, float angle, float size, uint32_t rgb, float opacity);
/* A small mast that sends, r half its height, and white text right of it, both with a thin dark rim and no plate. x: the left edge, y: the middle */
void pa_sign(pa_canvas *c, const tgf_font *f, int x, int y, float r, const char *text, float opacity);
/* Text on a dark plate; returns its width. anchor: -1 x is its left edge, 0 its middle, 1 its right edge; y: its middle */
int pa_label(pa_canvas *c, const tgf_font *f, int x, int y, int anchor, const char *text, uint32_t rgb, float opacity);
int pa_label_height(const tgf_font *f);
/* The next tiles beside each other that a or b has. 0: no more */
int pa_tiles_run(const uint8_t *a, const uint8_t *b, int *i, pa_box *out);

#endif
