// SPDX-License-Identifier: AGPL-3.0-or-later
#include "draw.h"

#include <math.h>
#include <string.h>

#define GLOW 3.0f               /* the glow ends at so many half widths */
#define STEPS 256
#define RUN 64

/* opacity and whiteness by the squared distance from the line's middle */
static uint8_t g_a[STEPS + 1], g_w[STEPS + 1];
static uint8_t g_la[STEPS + 1], g_lw[STEPS + 1];        /* by the distance itself */
static int g_made;

static void shape(float d, uint8_t *alpha, uint8_t *white) {
    float a, w = 0;
    if (d < 1) { a = 1; w = 0.5f * (1 - d * d); }
    else { const float t = (GLOW - d) / (GLOW - 1); a = 0.55f * t * t; if (d < 1.2f) a += (1 - a) * (1.2f - d) / 0.2f; }
    *alpha = (uint8_t)(a * 255 + 0.5f); *white = (uint8_t)(w * 255 + 0.5f);
}

static void make(void) {
    for (int i = 0; i < STEPS; i++) {
        shape(sqrtf((i + 0.5f) / STEPS) * GLOW, &g_a[i], &g_w[i]);
        shape((i + 0.5f) / STEPS * GLOW, &g_la[i], &g_lw[i]);
    }
    g_made = 1;
}

int pa_tiles_run(const uint8_t *a, const uint8_t *b, int *i, pa_box *out) {
    int k = *i;
    while (k < PA_TW * PA_TH && !(a[k] | b[k])) k++;
    if (k == PA_TW * PA_TH) return 0;
    const int first = k, row = k / PA_TW, end = (row + 1) * PA_TW;
    while (k < end && (a[k] | b[k])) k++;
    *i = k;
    out->x0 = (first - row * PA_TW) * PA_TILE; out->x1 = (k - row * PA_TW) * PA_TILE;
    out->y0 = row * PA_TILE; out->y1 = (row + 1) * PA_TILE < PA_H ? (row + 1) * PA_TILE : PA_H;
    return 1;
}

void pa_wipe(pa_canvas *c) {
    pa_box b;
    for (int i = 0; pa_tiles_run(c->tile, c->tile, &i, &b);)
        for (int y = b.y0; y < b.y1; y++) memset(c->px + (size_t)y * PA_W + b.x0, 0, (size_t)(b.x1 - b.x0) * 4);
    memset(c->tile, 0, sizeof c->tile);
    c->lit = 0;
}

static void touch(pa_canvas *c, int x0, int y0, int x1, int y1) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > PA_W) x1 = PA_W;
    if (y1 > PA_H) y1 = PA_H;
    if (x0 >= x1) return;
    for (int t = y0 / PA_TILE; t * PA_TILE < y1; t++) memset(c->tile + t * PA_TW + x0 / PA_TILE, 1, (size_t)((x1 - 1) / PA_TILE - x0 / PA_TILE + 1));
}

/* narrows *from..*to to where slope * x + start lies in low..high */
static void narrow(float slope, float start, float low, float high, float *from, float *to) {
    if (fabsf(slope) < 1e-6f) { if (start < low || start > high) *to = *from - 1; return; }
    const float a = (low - start) / slope, b = (high - start) / slope;
    *from = fmaxf(*from, fminf(a, b)); *to = fminf(*to, fmaxf(a, b));
}

void pa_line(pa_canvas *c, pa_bead a, pa_bead b, uint32_t rgb, float dim) {
    if (!g_made) make();
    if (a.a <= 0.004f && b.a <= 0.004f) return;
    const float len = hypotf(b.x - a.x, b.y - a.y), ux = len > 1e-3f ? (b.x - a.x) / len : 1, uy = len > 1e-3f ? (b.y - a.y) / len : 0;
    const float wide = fmaxf(a.r, b.r) * GLOW, dr = len > 1e-3f ? (b.r - a.r) / len : 0, da = len > 1e-3f ? (b.a - a.a) / len : 0;
    const int y0 = (int)fmaxf(floorf(fminf(a.y, b.y) - wide), (float)c->clip.y0), y1 = (int)fminf(ceilf(fmaxf(a.y, b.y) + wide) + 1, (float)c->clip.y1);
    const float left = fmaxf(fminf(a.x, b.x) - wide, (float)c->clip.x0), right = fminf(fmaxf(a.x, b.x) + wide, (float)(c->clip.x1 - 1));
    const uint32_t cr = rgb >> 16 & 255, cg = rgb >> 8 & 255, cb = rgb & 255;
    const float out2 = (PA_CENTER_R + PA_CENTER_SOFT) * (PA_CENTER_R + PA_CENTER_SOFT);
    for (int y = y0; y < y1; y++) {
        const float py = (float)y + 0.5f - a.y, my = (float)y + 0.5f - PA_H / 2;
        float from = left, to = right;
        narrow(ux, (0.5f - a.x) * ux + py * uy, -wide, len + wide, &from, &to);
        narrow(-uy, py * ux - (0.5f - a.x) * uy, -wide, wide, &from, &to);
        if (from > to) continue;
        const int x0 = (int)ceilf(from), x1 = (int)to + 1 < c->clip.x1 ? (int)to + 1 : c->clip.x1;
        if (x0 >= x1) continue;
        uint32_t *row = c->px + (size_t)y * PA_W;
        memset(c->tile + (y / PA_TILE) * PA_TW + x0 / PA_TILE, 1, (size_t)((x1 - 1) / PA_TILE - x0 / PA_TILE + 1));
        c->lit += x1 - x0;
        for (int x = x0; x < x1; x += RUN) {
            const int n = x1 - x < RUN ? x1 - x : RUN;
            const float along0 = ((float)x + 0.5f - a.x) * ux + py * uy, side0 = py * ux - ((float)x + 0.5f - a.x) * uy;
            const float mx0 = (float)x + 0.5f - PA_W / 2;
            int at[RUN];
            float al[RUN];
            for (int i = 0; i < n; i++) {
                const float s = along0 + (float)i * ux, side = side0 - (float)i * uy, low = s > 0 ? s : 0, t = low < len ? low : len;
                const float past = s - t, r = a.r + t * dr, d = (past * past + side * side) * (STEPS / (GLOW * GLOW)) / (r * r);
                at[i] = (int)(d < STEPS ? d : STEPS);
                al[i] = a.a + t * da;
            }
            if (dim > 0 && my * my < out2)
                for (int i = 0; i < n; i++) {
                    const float mx = mx0 + (float)i, d2 = mx * mx + my * my;
                    if (d2 < out2) {
                        const float k = (sqrtf(d2) - PA_CENTER_R) * (1 / PA_CENTER_SOFT), m = k > 0 ? k : 0;
                        al[i] *= 1 - dim * (1 - m);
                    }
                }
            for (int i = 0; i < n; i++) {
                const uint32_t alpha = (uint32_t)(g_a[at[i]] * al[i] + 0.5f), w = g_w[at[i]];
                /* the brighter one stays: lines that overlap do not add up */
                if (alpha > row[x + i] >> 24)
                    row[x + i] = alpha << 24 | (cr + ((255 - cr) * w >> 8)) << 16 | (cg + ((255 - cg) * w >> 8)) << 8 | (cb + ((255 - cb) * w >> 8));
            }
        }
    }
}

static uint32_t tint(uint32_t rgb, uint32_t w) {
    const uint32_t r = rgb >> 16 & 255, g = rgb >> 8 & 255, b = rgb & 255;
    return (r + ((255 - r) * w >> 8)) << 16 | (g + ((255 - g) * w >> 8)) << 8 | (b + ((255 - b) * w >> 8));
}

#define MID2 ((int)((PA_CENTER_R + PA_CENTER_SOFT) * (PA_CENTER_R + PA_CENTER_SOFT)) >> 8)

void pa_column(pa_canvas *c, pa_bead a, pa_bead b, uint32_t rgb, float dim) {
    const float dx = b.x - a.x, dy = b.y - a.y, len = hypotf(dx, dy);
    if (fabsf(dy) < 1.5f * fabsf(dx) || len < 1) { pa_line(c, a, b, rgb, dim); return; }
    if (!g_made) make();
    if (a.a <= 0.004f && b.a <= 0.004f) return;
    uint32_t col[STEPS];
    uint16_t mid[MID2 + 1];
    for (int i = 0; i < STEPS; i++) col[i] = tint(rgb, g_lw[i]);
    for (int i = 0; i <= MID2; i++) {
        const float k = fminf(fmaxf((sqrtf((float)(i << 8)) - PA_CENTER_R) / PA_CENTER_SOFT, 0), 1);
        mid[i] = (uint16_t)(256 * (1 - dim * (1 - k)));
    }
    const float flat = len / fabsf(dy);                         /* a row cuts it aslant */
    const int y0 = (int)fmaxf(ceilf(fminf(a.y, b.y) - 0.5f), (float)c->clip.y0), y1 = (int)fminf(ceilf(fmaxf(a.y, b.y) - 0.5f), (float)c->clip.y1);
    for (int y = y0; y < y1; y++) {
        const float t = ((float)y + 0.5f - a.y) / dy, cx = a.x + t * dx, half = (a.r + t * (b.r - a.r)) * GLOW * flat;
        const int x0 = (int)fmaxf(ceilf(cx - half - 0.5f), (float)c->clip.x0), x1 = (int)fminf(ceilf(cx + half - 0.5f), (float)c->clip.x1);
        if (x0 >= x1) continue;
        const uint32_t al = (uint32_t)(fminf(fmaxf(a.a + t * (b.a - a.a), 0), 1) * 256);
        const int step = (int)(STEPS * 4096 / half), my = y - PA_H / 2, inner = dim > 0 && (my * my) >> 8 <= MID2;
        int at = (int)(((float)x0 + 0.5f - cx) * (STEPS * 4096 / half));
        uint32_t *row = c->px + (size_t)y * PA_W;
        memset(c->tile + (y / PA_TILE) * PA_TW + x0 / PA_TILE, 1, (size_t)((x1 - 1) / PA_TILE - x0 / PA_TILE + 1));
        c->lit += x1 - x0;
        for (int x = x0; x < x1; x++, at += step) {
            const int i = (at < 0 ? -at : at) >> 12;
            if (i >= STEPS) continue;
            uint32_t alpha = g_la[i] * al >> 8;
            if (inner) { const int mx = x - PA_W / 2, d2 = (mx * mx + my * my) >> 8; if (d2 <= MID2) alpha = alpha * mid[d2] >> 8; }
            if (alpha > row[x] >> 24) row[x] = alpha << 24 | col[i];
        }
    }
}

void pa_arrow(pa_canvas *c, float x, float y, float angle, float size, uint32_t rgb, float opacity) {
    const float w = size * 0.13f;
    const pa_bead tip = { x, y, w, opacity };
    for (int s = -1; s <= 1; s += 2) {
        const float b = angle + (float)M_PI + (float)s * 0.7f;
        pa_line(c, tip, (pa_bead){ x + size * cosf(b), y + size * sinf(b), w, opacity }, rgb, 0);
    }
}

void pa_glow(pa_canvas *c, int side, int w, int high, float opacity, uint32_t rgb) {
    const int flat = side == 2 || side == -2, first = side < 0;
    float fall[512];
    if (w > 512) w = 512;
    for (int i = 0; i < w; i++) { const float t = 1 - ((float)i + 0.5f) / (float)w; fall[i] = t * t * 255 * opacity; }
    const int x0 = flat ? PA_W / 2 - high : first ? 0 : PA_W - w, y0 = !flat ? PA_H / 2 - high : first ? 0 : PA_H - w;
    const int x1 = flat ? PA_W / 2 + high : x0 + w, y1 = !flat ? PA_H / 2 + high : y0 + w;
    for (int y = y0; y < y1; y++) {
        uint32_t *row = c->px + (size_t)y * PA_W;
        for (int x = x0; x < x1; x++) {
            const int deep = flat ? y - y0 : x - x0;
            const float t = ((float)(flat ? x - PA_W / 2 : y - PA_H / 2) + 0.5f) / (float)high, ends = (1 - t * t) * (1 - t * t);
            const uint32_t a = (uint32_t)(fall[first ? deep : w - 1 - deep] * ends);
            if (a > row[x] >> 24) row[x] = a << 24 | rgb;
        }
    }
    touch(c, x0, y0, x1, y1);
    c->lit += (long)w * high * 2;
}

/* How far a point is from the mast: a foot, a head, two waves to either side. Its height is 2, the middle 0 */
static float mast(float x, float y) {
    x = fabsf(x);
    const float hy = y + 0.25f, d = hypotf(x, hy);
    float m = fmaxf(d - 0.17f, 0);                                              /* the head */
    m = fminf(m, hypotf(x, y - fminf(fmaxf(y, -0.25f), 0.9f)) - 0.02f);         /* the foot */
    for (int i = 0; i < 2 && d > 1e-3f; i++) {
        const float r = i ? 1.0f : 0.58f, a = fmaxf(-0.8f, fminf(0.8f, atan2f(hy, x)));
        m = fminf(m, hypotf(x - r * cosf(a), hy - r * sinf(a)));
    }
    return m;
}

void pa_sign(pa_canvas *c, const tgf_font *f, int x, int y, float r, const char *text, float opacity) {
    if (!f->blob) return;
    const int w = (int)(2.2f * r) + 6, tw = canvas_text_width(f, text), base = y - f->line_h / 2 + f->ascent;
    const uint32_t ink = (uint32_t)(255 * opacity) << 24 | 0xffffff, rim = (uint32_t)(110 * opacity) << 24;
    if (x < 2 || y - f->line_h < 0 || x + w + tw + 8 > PA_W || y + f->line_h > PA_H) return;
    canvas_t t = { PA_W, PA_H, PA_W, c->px };
    for (int py = y - (int)r - 4; py <= y + (int)r + 4; py++) for (int px = x - 1; px < x + w; px++) {
        const float d = mast(((float)px + 0.5f - (float)x - 1.1f * r) / r, ((float)py + 0.5f - (float)y) / r) * r;
        const float in = fmaxf(0, fminf(1, 1.9f - d)), around = fmaxf(0, fminf(1, 3.6f - d));
        const uint32_t a = (uint32_t)(255 * opacity * in + 110 * opacity * around * (1 - in));
        const uint32_t v = a ? (uint32_t)(255 * 255 * opacity * in / (float)a) : 0, g = v > 255 ? 255 : v;
        if (a) c->px[(size_t)py * PA_W + (size_t)px] = a << 24 | g << 16 | g << 8 | g;
    }
    static const int8_t at[4][2] = { { -2, 0 }, { 2, 0 }, { 0, -2 }, { 0, 2 } };
    for (int i = 0; i < 4; i++) canvas_text(&t, f, x + w + at[i][0], base + at[i][1], text, rim);
    canvas_text(&t, f, x + w, base, text, ink);
    touch(c, x - 1, y - f->line_h, x + w + tw + 4, y + f->line_h);
    c->lit += (long)(w + tw) * 40;
}

int pa_label_height(const tgf_font *f) { return f->line_h + 10; }

int pa_label(pa_canvas *c, const tgf_font *f, int x, int y, int anchor, const char *text, uint32_t rgb, float opacity) {
    if (!f->blob) return 0;
    const int w = canvas_text_width(f, text) + 24, h = pa_label_height(f);
    x -= anchor < 0 ? 0 : anchor ? w : w / 2;
    y -= h / 2;
    if (x < c->clip.x0) x = c->clip.x0;
    if (x + w > c->clip.x1) x = c->clip.x1 - w;
    if (y < c->clip.y0) y = c->clip.y0;
    if (y + h > c->clip.y1) y = c->clip.y1 - h;
    canvas_t t = { PA_W, PA_H, PA_W, c->px };
    canvas_rect(&t, x, y, w, h, 10, (uint32_t)(150 * opacity) << 24 | 0x0a0e12);
    rgb = (rgb >> 1 & 0x7f7f7f) + 0x7f7f7f;    /* halfway to white: readable on the plate */
    canvas_text(&t, f, x + 12, y + 5 + f->ascent, text, (uint32_t)(255 * fminf(1, opacity + 0.2f)) << 24 | rgb);
    touch(c, x, y, x + w, y + h);
    c->lit += (long)w * h;
    return w;
}
