// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chart.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROUND 40075016.686
#define DEEP 11                 /* the terrain's zoom */
#define HOLD (10u << 20)        /* unpacked tiles in memory */
#define UNPACKED (6u << 20)

static double world_x(double lon) { return (lon + 180) / 360; }
static double world_y(double lat) { return (1 - asinh(tan(lat * M_PI / 180)) / M_PI) / 2; }
static double per_world(const pa_view *v) { return ROUND * cos(v->lat * M_PI / 180) / v->mpp; }

/* ---- pixels: the picture is opaque ---------------------------------------- */

typedef struct { int x0, y0, x1, y1; } box;

static inline void mix(uint32_t *d, uint32_t rgb, unsigned a) {        /* a: 0..256 */
    const uint32_t s = *d, b = 256 - a;
    *d = 0xff000000u | ((((rgb & 0xff00ff) * a + (s & 0xff00ff) * b) >> 8) & 0xff00ff) | ((((rgb & 0xff00) * a + (s & 0xff00) * b) >> 8) & 0xff00);
}

static void stroke(canvas_t *c, box k, float ax, float ay, float bx, float by, float half, uint32_t rgb, float alpha) {
    if (half < 0.5f) { alpha *= half * 2; half = 0.5f; }
    const float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy, len = sqrtf(len2), out = half + 0.5f;
    const float top = fminf(ay, by) - out, low = fmaxf(ay, by) + out, left = fminf(ax, bx) - out, right = fmaxf(ax, bx) + out;
    if (right < k.x0 || left >= k.x1 || low < k.y0 || top >= k.y1) return;
    const int y0 = top > k.y0 ? (int)top : k.y0, y1 = low + 1 < k.y1 ? (int)low + 1 : k.y1;
    for (int y = y0; y < y1; y++) {
        const float py = (float)y + 0.5f - ay;
        float l = left, r = right;
        if (fabsf(dy) > 0.001f * len) {                 /* where the line's strip meets the row */
            const float m = ax + py * dx / dy, w = out * len / fabsf(dy);
            if (m - w > l) l = m - w;
            if (m + w < r) r = m + w;
        }
        const int x0 = l > k.x0 ? (int)l : k.x0, x1 = r + 1 < k.x1 ? (int)r + 1 : k.x1;
        uint32_t *row = c->px + (size_t)y * c->stride;
        for (int x = x0; x < x1; x++) {
            const float px = (float)x + 0.5f - ax;
            float t = len2 > 0 ? (px * dx + py * dy) / len2 : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            const float ex = px - t * dx, ey = py - t * dy, d2 = ex * ex + ey * ey;
            if (d2 >= out * out) continue;
            const float in = half - 0.5f, a = in > 0 && d2 <= in * in ? 1 : out - sqrtf(d2);
            mix(row + x, rgb, (unsigned)((a > 1 ? 1 : a) * alpha * 256));
        }
    }
}

/* Areas: how much of each pixel an edge has to its left is added up along the row, so holes come out by themselves */
static void edge(float *acc, int w, int h, float ax, float ay, float bx, float by) {
    if (ay == by) return;
    const float sign = ay < by ? 1 : -1;
    if (ay > by) { float t = ax; ax = bx; bx = t; t = ay; ay = by; by = t; }
    if (by <= 0 || ay >= (float)h) return;
    const float slope = (bx - ax) / (by - ay);
    if (ay < 0) { ax -= ay * slope; ay = 0; }
    if (by > (float)h) by = (float)h;
    float x = ax;
    for (int y = (int)ay; y < h && (float)y < by; y++) {
        const float y0 = ay > (float)y ? ay : (float)y, y1 = by < (float)(y + 1) ? by : (float)(y + 1), d = (y1 - y0) * sign;
        const float nx = x + (y1 - y0) * slope;
        float l = x < nx ? x : nx, r = x < nx ? nx : x;
        x = nx;
        l = l < 0 ? 0 : l > (float)w ? (float)w : l; r = r < 0 ? 0 : r > (float)w ? (float)w : r;
        float *row = acc + (size_t)y * (size_t)(w + 2);
        const int i0 = (int)l, i1 = (int)ceilf(r);
        if (i1 <= i0 + 1) {
            const float m = (l + r) / 2 - (float)i0;
            row[i0] += d * (1 - m); row[i0 + 1] += d * m;
        } else {
            const float s = 1 / (r - l), f = 1 - (l - (float)i0), first = 0.5f * s * f * f;
            const float e = r - (float)(i1 - 1), last = 0.5f * s * e * e;
            row[i0] += d * first;
            if (i1 == i0 + 2) row[i0 + 1] += d * (1 - first - last);
            else {
                const float second = s * (1.5f - (l - (float)i0));
                row[i0 + 1] += d * (second - first);
                for (int i = i0 + 2; i < i1 - 1; i++) row[i] += d * s;
                row[i1 - 1] += d * (1 - (second + (float)(i1 - i0 - 3) * s) - last);
            }
            row[i1] += d * last;
        }
    }
}

typedef struct {
    pa_chart *c;
    canvas_t *to;
    const pa_view *v;
    box clip;
    float ox, oy, k;            /* tile units to pixels */
    int pass;
} pen;

static int seen(const pen *p, const pa_feature *f, float grow, box *out) {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int i = 0; i < f->part[f->parts]; i++) {
        const float x = f->xy[i * 2], y = f->xy[i * 2 + 1];
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
    }
    x0 = p->ox + x0 * p->k - grow; x1 = p->ox + x1 * p->k + grow; y0 = p->oy + y0 * p->k - grow; y1 = p->oy + y1 * p->k + grow;
    if (x1 <= (float)p->clip.x0 || x0 >= (float)p->clip.x1 || y1 <= (float)p->clip.y0 || y0 >= (float)p->clip.y1) return 0;
    *out = (box){ x0 > (float)p->clip.x0 ? (int)x0 : p->clip.x0, y0 > (float)p->clip.y0 ? (int)y0 : p->clip.y0,
                  x1 < (float)p->clip.x1 ? (int)ceilf(x1) : p->clip.x1, y1 < (float)p->clip.y1 ? (int)ceilf(y1) : p->clip.y1 };
    return 1;
}

static void area(pen *p, const pa_feature *f, uint32_t rgb, float alpha) {
    box b;
    if (f->type != PA_AREA || !seen(p, f, 0, &b)) return;
    const int w = b.x1 - b.x0, h = b.y1 - b.y0;
    const size_t need = (size_t)(w + 2) * (size_t)h;
    if (w <= 0 || h <= 0) return;
    if (need > p->c->acc_n) {
        float *a = realloc(p->c->acc, need * sizeof *a);
        if (!a) return;
        p->c->acc = a; p->c->acc_n = need;
    }
    float *acc = p->c->acc;
    memset(acc, 0, need * sizeof *acc);
    const float ox = p->ox - (float)b.x0, oy = p->oy - (float)b.y0;
    for (int r = 0; r < f->parts; r++) {
        const int from = f->part[r], to = f->part[r + 1];
        for (int i = from; i < to; i++) {
            const int j = i + 1 < to ? i + 1 : from;
            edge(acc, w, h, ox + f->xy[i * 2] * p->k, oy + f->xy[i * 2 + 1] * p->k, ox + f->xy[j * 2] * p->k, oy + f->xy[j * 2 + 1] * p->k);
        }
    }
    for (int y = 0; y < h; y++) {
        const float *a = acc + (size_t)y * (size_t)(w + 2);
        uint32_t *row = p->to->px + (size_t)(y + b.y0) * p->to->stride + b.x0;
        float sum = 0;
        for (int x = 0; x < w; x++) {
            sum += a[x];
            float v = fabsf(sum);
            if (v < 0.004f) continue;
            if (v > 1) v = 1;
            mix(row + x, rgb, (unsigned)(v * alpha * 256));
        }
    }
}

static void lines(pen *p, const pa_feature *f, float half, uint32_t rgb, float alpha) {
    box b;
    if (f->type == PA_POINT || !seen(p, f, half + 1, &b)) return;
    for (int r = 0; r < f->parts; r++) {
        const int from = f->part[r], to = f->part[r + 1];
        float ax = p->ox + f->xy[from * 2] * p->k, ay = p->oy + f->xy[from * 2 + 1] * p->k;
        for (int i = from + 1; i < to; i++) {
            const float x = p->ox + f->xy[i * 2] * p->k, y = p->oy + f->xy[i * 2 + 1] * p->k;
            if (i + 1 < to && fabsf(x - ax) + fabsf(y - ay) < 0.8f) continue;
            stroke(p->to, p->clip, ax, ay, x, y, half, rgb, alpha);
            ax = x; ay = y;
        }
    }
}

/* ---- what is drawn how ---------------------------------------------------- */

#define LAND 0x161e20u
#define NOTHING 0x0a0e0fu

static int is(const char *a, const char *b) { return !strcmp(a, b); }

static void on_ground(void *ctx, const pa_feature *f) {
    static const struct { const char *cls; uint32_t rgb; } G[] = {
        { "wood", 0x173c28 }, { "grass", 0x1b3125 }, { "farmland", 0x222a1e }, { "wetland", 0x18322f }, { "sand", 0x3b3626 }, { "rock", 0x2b2c2c }, { "ice", 0x9fb7c4 },
        { "residential", 0x1b2427 }, { "suburb", 0x1b2427 }, { "quarter", 0x1b2427 }, { "neighbourhood", 0x1b2427 }, { "industrial", 0x232529 }, { "commercial", 0x24262b },
        { "retail", 0x2a262b }, { "garages", 0x232529 }, { "railway", 0x202328 }, { "military", 0x33241f }, { "cemetery", 0x1c3026 }, { "pitch", 0x1f4030 },
        { "stadium", 0x1f4030 }, { "track", 0x1f4030 }, { "playground", 0x1f3a2c }, { "school", 0x262a26 }, { "kindergarten", 0x262a26 }, { "university", 0x262a26 },
        { "college", 0x262a26 }, { "hospital", 0x30262a }, { "quarry", 0x2c2a26 },
    };
    for (size_t i = 0; i < sizeof G / sizeof *G; i++) if (is(f->cls, G[i].cls)) { area(ctx, f, G[i].rgb, 1); return; }
}

static void on_water(void *ctx, const pa_feature *f) { if (!f->tunnel) area(ctx, f, 0x15506f, 1); }

static void on_stream(void *ctx, const pa_feature *f) {
    const pen *p = ctx;
    if (!f->tunnel) lines(ctx, f, fmaxf(0.7f, (is(f->cls, "river") ? 5 : is(f->cls, "canal") ? 3 : 1.2f) / (float)p->v->mpp), 0x1a6288, 1);
}

static void on_building(void *ctx, const pa_feature *f) {
    pen *p = ctx;
    area(p, f, 0x34434a, 1);
    if (p->v->mpp <= 2) lines(p, f, 0.5f, 0x55676e, 1);
}

typedef struct { const char *cls; float metres, least; uint32_t rgb; double until; int over; } road;
static const road ROAD[] = {            /* until: metres a pixel; over: the pass it is drawn in */
    { "path", 1.5f, 0.45f, 0x8a7350, 2, 0 }, { "track", 3, 0.5f, 0x8a7350, 8, 0 }, { "service", 4, 0.45f, 0x566368, 4, 0 }, { "raceway", 6, 0.6f, 0x9a6a9a, 8, 0 },
    { "minor", 7, 0.55f, 0x7d8a8e, 14, 1 }, { "busway", 7, 0.55f, 0x7d8a8e, 14, 1 }, { "rail", 2, 0.7f, 0x8c86b0, 99, 1 }, { "transit", 2, 0.6f, 0x8c86b0, 14, 1 },
    { "tertiary", 9, 0.7f, 0xa3aeb1, 20, 2 }, { "secondary", 12, 0.9f, 0xced5d6, 99, 2 },
    { "primary", 15, 1.2f, 0xe3bd5c, 99, 3 }, { "trunk", 17, 1.4f, 0xeba04c, 99, 3 }, { "motorway", 20, 1.6f, 0xeb8a4c, 99, 3 },
};

static void on_road(void *ctx, const pa_feature *f) {
    pen *p = ctx;
    char cls[24];
    snprintf(cls, sizeof cls, "%s", f->cls);
    char *still = strstr(cls, "_construction");
    if (still) *still = 0;
    for (size_t i = 0; i < sizeof ROAD / sizeof *ROAD; i++) {
        const road *r = &ROAD[i];
        if (!is(cls, r->cls)) continue;
        if (p->v->mpp > r->until || f->type != PA_LINE) return;
        const float half = fmaxf(r->least, r->metres / 2 / (float)p->v->mpp);
        if (p->pass < 0) { if (half > 1.2f) lines(p, f, half + 1.1f, 0x0b1012, 0.9f); }
        else if (r->over == p->pass) lines(p, f, half, r->rgb, f->tunnel || still ? 0.35f : 1);
        return;
    }
}

/* ---- hills ---------------------------------------------------------------- */

static int hills(pa_chart *c) {
    const double r = c->pack.far_m / (ROUND * cos(c->pack.lat / 1e7 * M_PI / 180) / (1 << DEEP));
    const double mx = world_x(c->pack.lon / 1e7) * (1 << DEEP), my = world_y(c->pack.lat / 1e7) * (1 << DEEP);
    const int x0 = (int)floor(mx - r), y0 = (int)floor(my - r), nx = (int)floor(mx + r) - x0 + 1, ny = (int)floor(my + r) - y0 + 1;
    if (nx < 1 || ny < 1 || nx > 24 || ny > 24) return -1;
    c->hw = nx * 256; c->hh = ny * 256; c->hx = x0; c->hy = y0;
    const size_t n = (size_t)c->hw * (size_t)c->hh;
    c->high = calloc(n, sizeof *c->high); c->light = malloc(n);
    int16_t *line = malloc((size_t)c->hw * 2 * sizeof *line);
    int have = 0;
    if (c->high && c->light && line) {
        for (int y = 0; y < ny; y++) for (int x = 0; x < nx; x++) {
            size_t len;
            const uint8_t *b = pa_pack_find(&c->pack, PA_HEIGHTS, DEEP, (x0 + x) & ((1 << DEEP) - 1), y0 + y, &len);
            have += b && pa_png_heights(b, len, c->high + (size_t)y * 256 * (size_t)c->hw + x * 256, c->hw) == 0;
        }
        const int w = c->hw, h = c->hh;
        for (int turn = 0; turn < 2; turn++) {          /* 1 2 1 both ways: the radar's noise */
            for (int y = 0; y < h; y++) {
                int16_t *a = c->high + (size_t)y * (size_t)w;
                int was = a[0];
                for (int x = 0; x < w; x++) { const int now = a[x], next = a[x + 1 < w ? x + 1 : x]; a[x] = (int16_t)((was + 2 * now + next + 2) >> 2); was = now; }
            }
            int16_t *was = line, *now = line + w;
            memcpy(was, c->high, (size_t)w * sizeof *was);
            for (int y = 0; y < h; y++) {
                int16_t *a = c->high + (size_t)y * (size_t)w;
                const int16_t *next = y + 1 < h ? a + w : a;
                memcpy(now, a, (size_t)w * sizeof *now);
                for (int x = 0; x < w; x++) a[x] = (int16_t)((was[x] + 2 * now[x] + next[x] + 2) >> 2);
                int16_t *t = was; was = now; now = t;
            }
        }
        int lo = 32767, hi = -32768;
        for (size_t i = 0; i < n; i += 7) { if (c->high[i] < lo) lo = c->high[i]; if (c->high[i] > hi) hi = c->high[i]; }
        const double span = (hi - lo) * PA_HEIGHT_UNIT, cell = c->pack.far_m / r / 256;
        const float up = (float)(PA_HEIGHT_UNIT / (2 * cell) * (span < 150 ? 8 : span < 600 ? 3 : 1.4));
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            const int16_t *a = c->high + (size_t)y * (size_t)w + x;
            const float gx = (float)(a[x + 1 < w] - a[x ? -1 : 0]) * up, gy = (float)(a[y + 1 < h ? w : 0] - a[y ? -w : 0]) * up;
            const float l = (0.5f * gx + 0.5f * gy + 0.7071f) / sqrtf(1 + gx * gx + gy * gy);      /* the sun stands in the north-west, 45 degrees up */
            c->light[(size_t)y * (size_t)w + (size_t)x] = (uint8_t)(l <= 0 ? 0 : l >= 1 ? 255 : l * 255);
        }
    }
    free(line);
    if (!have) { free(c->high); free(c->light); c->high = NULL; c->light = NULL; return -1; }
    return 0;
}

static float level(const pa_chart *c, float gx, float gy) {
    gx = gx < 0 ? 0 : gx > (float)(c->hw - 2) ? (float)(c->hw - 2) : gx; gy = gy < 0 ? 0 : gy > (float)(c->hh - 2) ? (float)(c->hh - 2) : gy;
    const int x = (int)gx, y = (int)gy;
    const float fx = gx - (float)x, fy = gy - (float)y;
    const int16_t *a = c->high + (size_t)y * (size_t)c->hw + x, *b = a + c->hw;
    return ((a[0] + (float)(a[1] - a[0]) * fx) * (1 - fy) + (b[0] + (float)(b[1] - b[0]) * fx) * fy) * (float)PA_HEIGHT_UNIT;
}

static float sun(const pa_chart *c, float gx, float gy) {
    gx = gx < 0 ? 0 : gx > (float)(c->hw - 2) ? (float)(c->hw - 2) : gx; gy = gy < 0 ? 0 : gy > (float)(c->hh - 2) ? (float)(c->hh - 2) : gy;
    const int x = (int)gx, y = (int)gy;
    const float fx = gx - (float)x, fy = gy - (float)y;
    const uint8_t *a = c->light + (size_t)y * (size_t)c->hw + x, *b = a + c->hw;
    return ((a[0] + (float)(a[1] - a[0]) * fx) * (1 - fy) + (b[0] + (float)(b[1] - b[0]) * fx) * fy) / 255;
}

typedef struct { double x, y, k; float lo, span, step; } ground;       /* a pixel's place in the grid; the heights in view */

static ground look_at(const pa_chart *c, const canvas_t *to, const pa_view *v) {
    const double w = per_world(v), k = (256 << DEEP) / w;
    ground g = { .x = world_x(v->lon) * (256 << DEEP) - c->hx * 256.0 - to->w / 2.0 * k, .y = world_y(v->lat) * (256 << DEEP) - c->hy * 256.0 - to->h / 2.0 * k, .k = k };
    float lo = 1e9f, hi = -1e9f;
    for (int y = 0; y <= 40; y++) for (int x = 0; x <= 40; x++) {
        const float gx = (float)(g.x + k * to->w * x / 40), gy = (float)(g.y + k * to->h * y / 40);
        if (gx < 0 || gy < 0 || gx > (float)c->hw || gy > (float)c->hh) continue;
        const float h = level(c, gx, gy);
        if (h < lo) lo = h;
        if (h > hi) hi = h;
    }
    if (hi < lo) lo = hi = 0;
    g.span = hi - lo < 60 ? 60 : hi - lo; g.lo = (lo + hi - g.span) / 2;
    static const float STEP[] = { 5, 10, 20, 50, 100, 200, 500 };
    g.step = 500;
    for (int i = 6; i >= 0; i--) if (g.span / STEP[i] < 14) g.step = STEP[i];
    return g;
}

static void relief(const pa_chart *c, canvas_t *to, box b, const ground *g) {
    static const float TINT[][4] = { { 0, 34, 62, 52 }, { 0.3f, 62, 84, 56 }, { 0.55f, 110, 104, 66 }, { 0.8f, 134, 108, 84 }, { 1, 190, 184, 176 } };
    const float k = (float)g->k;
    for (int y = b.y0; y < b.y1; y++) {
        uint32_t *row = to->px + (size_t)y * to->stride;
        const float gy = (float)(g->y + (y + 0.5) * g->k - 0.5);
        for (int x = b.x0; x < b.x1; x++) {
            const float gx = (float)(g->x + (x + 0.5) * g->k - 0.5);
            if (gx < 0 || gy < 0 || gx > (float)(c->hw - 1) || gy > (float)(c->hh - 1)) { row[x] = 0xff000000u | NOTHING; continue; }
            const float h = level(c, gx, gy), s = 0.35f + 0.9f * sun(c, gx, gy);
            float t = (h - g->lo) / g->span;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            int i = 0;
            while (i < 3 && t > TINT[i + 1][0]) i++;
            const float m = (t - TINT[i][0]) / (TINT[i + 1][0] - TINT[i][0]);
            float rgb[3];
            for (int q = 0; q < 3; q++) rgb[q] = fminf(255, (TINT[i][q + 1] + (TINT[i + 1][q + 1] - TINT[i][q + 1]) * m) * s);
            row[x] = 0xff000000u | (uint32_t)rgb[0] << 16 | (uint32_t)rgb[1] << 8 | (uint32_t)rgb[2];
            const float line = roundf(h / g->step), off = fabsf(h - line * g->step);
            if (off > g->step * 0.35f) continue;
            const float dx = level(c, gx + k, gy) - h, dy = level(c, gx, gy + k) - h, slope = sqrtf(dx * dx + dy * dy);
            if (slope < g->step * 0.004f) continue;
            const float a = (fmodf(line, 5) == 0 ? 1.3f : 0.9f) - off / slope;
            if (a > 0) mix(row + x, 0xe8d9b0, (unsigned)((a > 1 ? 1 : a) * 110));
        }
    }
}

/* ---- tiles ---------------------------------------------------------------- */

static const uint8_t *unpacked(pa_chart *c, int z, int x, int y, size_t *n) {
    int old = 0;
    for (int i = 0; i < PA_CHART_CACHE; i++) {
        if (c->tile[i].b && c->tile[i].z == z && c->tile[i].x == x && c->tile[i].y == y) { c->tile[i].used = ++c->clock; *n = c->tile[i].n; return c->tile[i].b; }
        if (c->tile[i].used < c->tile[old].used) old = i;
    }
    size_t len, got;
    const uint8_t *p = pa_pack_find(&c->pack, PA_VECTOR, z, x, y, &len);
    uint8_t *b = p ? pa_unpack(p, len, UNPACKED, &got) : NULL;
    if (!b) return NULL;
    while (c->tile[old].b || c->held + got > HOLD) {
        if (!c->tile[old].b) break;
        c->held -= c->tile[old].n;
        free(c->tile[old].b);
        c->tile[old].b = NULL; c->tile[old].used = 0;
        if (c->held + got <= HOLD) break;
        int next = -1;
        for (int i = 0; i < PA_CHART_CACHE; i++) if (c->tile[i].b && (next < 0 || c->tile[i].used < c->tile[next].used)) next = i;
        if (next < 0) break;
        old = next;
    }
    c->tile[old].z = z; c->tile[old].x = x; c->tile[old].y = y; c->tile[old].n = got; c->tile[old].b = b; c->tile[old].used = ++c->clock;
    c->held += got;
    *n = got;
    return b;
}

typedef struct { float x, y; int first; uint32_t rgb; char text[64]; } name;
#define NAMES 300
typedef struct { pen p; name *list; int n; int roads; } names;

static void want(names *s, float x, float y, int first, uint32_t rgb, const pa_feature *f) {
    const box k = s->p.clip;                            /* each name once: its tile has it */
    if (s->n >= NAMES || x < (float)k.x0 || x >= (float)k.x1 || y < (float)k.y0 || y >= (float)k.y1) return;
    const char *t = f->own[0] && canvas_can(s->p.c->font, f->own) ? f->own : f->name[0] && canvas_can(s->p.c->font, f->name) ? f->name : f->latin[0] && canvas_can(s->p.c->font, f->latin) ? f->latin : NULL;
    if (!t) return;
    name *w = &s->list[s->n++];
    *w = (name){ .x = x, .y = y, .first = first, .rgb = rgb };
    snprintf(w->text, sizeof w->text, "%s", t);
}

static void on_place(void *ctx, const pa_feature *f) {
    static const struct { const char *cls; int first; double until; uint32_t rgb; } P[] = {
        { "city", 0, 999, 0xffffff }, { "town", 100, 999, 0xf4f7f7 }, { "village", 200, 40, 0xe4eaea }, { "suburb", 300, 17, 0xc9d3d5 }, { "hamlet", 400, 17, 0xc9d3d5 },
        { "quarter", 500, 5, 0xaebbbe }, { "neighbourhood", 600, 5, 0xaebbbe }, { "isolated_dwelling", 700, 5, 0xaebbbe },
    };
    names *s = ctx;
    for (size_t i = 0; i < sizeof P / sizeof *P; i++)
        if (is(f->cls, P[i].cls) && s->p.v->mpp <= P[i].until) want(s, s->p.ox + f->xy[0] * s->p.k, s->p.oy + f->xy[1] * s->p.k, P[i].first + (f->rank < 99 ? f->rank : 99), P[i].rgb, f);
}

static void on_water_name(void *ctx, const pa_feature *f) {
    names *s = ctx;
    const int i = f->part[f->parts] / 2;
    want(s, s->p.ox + f->xy[i * 2] * s->p.k, s->p.oy + f->xy[i * 2 + 1] * s->p.k, 350, 0x7cc4ea, f);
}

static void on_road_name(void *ctx, const pa_feature *f) {
    names *s = ctx;
    const int big = is(f->cls, "primary") || is(f->cls, "trunk") || is(f->cls, "motorway") ? 0 : is(f->cls, "secondary") ? 1 : is(f->cls, "tertiary") ? 2 : 3;
    if (f->type != PA_LINE || (big > 1 && s->p.v->mpp > 2)) return;
    for (int r = 0; r < f->parts; r++) {
        float way = 0;
        for (int i = f->part[r] + 1; i < f->part[r + 1]; i++) way += hypotf(f->xy[i * 2] - f->xy[i * 2 - 2], f->xy[i * 2 + 1] - f->xy[i * 2 - 1]) * s->p.k;
        if (way < 90) continue;
        float to = way / 2;
        for (int i = f->part[r] + 1; i < f->part[r + 1]; i++) {
            const float dx = (f->xy[i * 2] - f->xy[i * 2 - 2]) * s->p.k, dy = (f->xy[i * 2 + 1] - f->xy[i * 2 - 1]) * s->p.k, d = hypotf(dx, dy);
            if (d < to || d <= 0) { to -= d; continue; }
            want(s, s->p.ox + f->xy[i * 2 - 2] * s->p.k + dx * to / d, s->p.oy + f->xy[i * 2 - 1] * s->p.k + dy * to / d, 800 + big * 100, 0xb9c4c6, f);
            break;
        }
    }
}

static int by_rank(const void *a, const void *b) {
    const name *x = a, *y = b;
    return x->first != y->first ? x->first - y->first : x->y < y->y ? -1 : x->y > y->y;
}

void pa_halo_text(canvas_t *to, const tgf_font *f, int x, int y, const char *s, uint32_t rgb) {
    for (int dy = -2; dy <= 2; dy += 2) for (int dx = -2; dx <= 2; dx += 2) if (dx || dy) canvas_text(to, f, x + dx, y + dy, s, 0xb00b1012u);
    canvas_text(to, f, x, y, s, 0xff000000u | rgb);
}

static void write_names(names *s, canvas_t *to) {
    box used[80];
    int shown[80], n = 0;
    const tgf_font *f = s->p.c->font;
    qsort(s->list, (size_t)s->n, sizeof *s->list, by_rank);
    for (int i = 0; i < s->n && n < 80; i++) {
        const name *w = &s->list[i];
        const int width = canvas_text_width(f, w->text), x = (int)w->x - width / 2, y = (int)w->y - f->line_h / 2;
        const box b = { x - 14, y - 6, x + width + 14, y + f->line_h + 6 };
        int ok = x >= 8 && y >= 4 && x + width <= to->w - 8 && y + f->line_h <= to->h - 4;
        for (int k = 0; k < s->p.c->keeps && ok; k++) { const float *q = s->p.c->keep[k]; if ((float)b.x0 < q[2] && (float)b.x1 > q[0] && (float)b.y0 < q[3] && (float)b.y1 > q[1]) ok = 0; }
        for (int k = 0; k < n && ok; k++) {
            if (b.x0 < used[k].x1 && b.x1 > used[k].x0 && b.y0 < used[k].y1 && b.y1 > used[k].y0) ok = 0;
            else if (is(s->list[shown[k]].text, w->text) && hypotf(s->list[shown[k]].x - w->x, s->list[shown[k]].y - w->y) < 600) ok = 0;
        }
        if (!ok) continue;
        used[n] = b; shown[n++] = i;
        pa_halo_text(to, f, x, y + f->ascent, w->text, w->rgb);
    }
}

/* ---- all of it ------------------------------------------------------------ */

int pa_chart_open(pa_chart *c, const uint8_t *file, size_t size, const tgf_font *font) {
    memset(c, 0, sizeof *c);
    if (pa_pack_open(&c->pack, file, size) < 0) return -1;
    c->font = font;
    hills(c);
    return 0;
}

void pa_chart_close(pa_chart *c) {
    for (int i = 0; i < PA_CHART_CACHE; i++) free(c->tile[i].b);
    free(c->high); free(c->light); free(c->acc);
    memset(c, 0, sizeof *c);
}

void pa_chart_xy(const canvas_t *to, const pa_view *v, double lat, double lon, float *x, float *y) {
    const double w = per_world(v);
    *x = (float)(to->w / 2.0 + (world_x(lon) - world_x(v->lon)) * w); *y = (float)(to->h / 2.0 + (world_y(lat) - world_y(v->lat)) * w);
}

void pa_chart_move(pa_view *v, double right, double down) {
    const double w = per_world(v), y = world_y(v->lat) + down / w;
    v->lon += right / w * 360;
    v->lat = atan(sinh(M_PI * (1 - 2 * y))) * 180 / M_PI;
}

int pa_chart_height(const pa_chart *c, double lat, double lon, double *m) {
    if (!c->high) return 0;
    const double x = world_x(lon) * (256 << DEEP) - c->hx * 256.0 - 0.5, y = world_y(lat) * (256 << DEEP) - c->hy * 256.0 - 0.5;
    if (x < 0 || y < 0 || x > c->hw - 1 || y > c->hh - 1) return 0;
    *m = (double)level(c, (float)x, (float)y);
    return 1;
}

void pa_chart_draw(pa_chart *c, canvas_t *to, const pa_view *v) {
    const int fine = v->mpp <= 5 ? 14 : v->mpp <= 12 ? 12 : 11, n = 1 << fine, hill = v->relief && c->high;
    const double w = per_world(v), side = w / n, left = world_x(v->lon) * w - to->w / 2.0, top = world_y(v->lat) * w - to->h / 2.0;
    const ground g = hill ? look_at(c, to, v) : (ground){ 0 };
    names s = { .list = malloc(NAMES * sizeof *s.list) };
    for (int ty = (int)floor(top / side); ty * side < top + to->h; ty++) for (int tx = (int)floor(left / side); tx * side < left + to->w; tx++) {
        const double x0 = tx * side - left, y0 = ty * side - top;
        box k = { (int)lround(x0), (int)lround(y0), (int)lround(x0 + side), (int)lround(y0 + side) };
        if (k.x0 < 0) k.x0 = 0;
        if (k.y0 < 0) k.y0 = 0;
        if (k.x1 > to->w) k.x1 = to->w;
        if (k.y1 > to->h) k.y1 = to->h;
        if (k.x0 >= k.x1 || k.y0 >= k.y1) continue;
        const uint8_t *b = NULL;
        size_t len = 0;
        int z = fine;
        for (; z >= 11 && !b; z--) {                    /* where the fine map ends the coarse one goes on */
            if (z == 13) continue;
            const int up = fine - z;
            if (ty >= 0 && ty < n) b = unpacked(c, z, ((tx % n + n) % n) >> up, ty >> up, &len);
            if (b) break;
        }
        for (int y = k.y0; y < k.y1; y++) { uint32_t *row = to->px + (size_t)y * to->stride; for (int x = k.x0; x < k.x1; x++) row[x] = 0xff000000u | (b ? LAND : NOTHING); }
        if (hill) relief(c, to, k, &g);
        if (!b) continue;
        const int up = fine - z;
        const double big = side * (1 << up);
        pen p = { .c = c, .to = to, .v = v, .clip = k, .ox = (float)((tx >> up) * big - left), .oy = (float)((ty >> up) * big - top), .k = (float)(big / 4096) };
        if (!hill) { pa_mvt(b, len, "landuse", NULL, on_ground, &p); pa_mvt(b, len, "landcover", NULL, on_ground, &p); }
        pa_mvt(b, len, "water", NULL, on_water, &p);
        pa_mvt(b, len, "waterway", NULL, on_stream, &p);
        if (v->mpp <= 5) pa_mvt(b, len, "building", NULL, on_building, &p);
        for (p.pass = v->mpp <= 5 ? -1 : 0; p.pass <= 3; p.pass++) pa_mvt(b, len, "transportation", NULL, on_road, &p);
        if (s.list && c->font) {
            s.p = p;
            pa_mvt(b, len, "place", v->lang, on_place, &s);
            pa_mvt(b, len, "water_name", v->lang, on_water_name, &s);
            if (v->mpp <= 5) pa_mvt(b, len, "transportation_name", v->lang, on_road_name, &s);
        }
    }
    if (s.list && c->font && s.n) write_names(&s, to);
    free(s.list);
}

void pa_disc(canvas_t *to, float x, float y, float r, uint32_t argb) {
    stroke(to, (box){ 0, 0, to->w, to->h }, x, y, x, y, r, argb & 0xffffff, (float)(argb >> 24) / 255);
}

void pa_ring(canvas_t *to, float x, float y, float r, float half, uint32_t argb) {
    const float out = r + half + 1, in = r - half - 1;
    for (int py = y - out < 0 ? 0 : (int)(y - out); py < to->h && (float)py <= y + out; py++)
        for (int px = x - out < 0 ? 0 : (int)(x - out); px < to->w && (float)px <= x + out; px++) {
            const float dx = (float)px + 0.5f - x, dy = (float)py + 0.5f - y, d2 = dx * dx + dy * dy;
            if (d2 > out * out || (in > 0 && d2 < in * in)) continue;
            const float a = half + 0.5f - fabsf(sqrtf(d2) - r);
            if (a > 0) mix(to->px + (size_t)py * to->stride + px, argb & 0xffffff, (unsigned)((a > 1 ? 1 : a) * (float)(argb >> 24) / 255 * 256));
        }
}
