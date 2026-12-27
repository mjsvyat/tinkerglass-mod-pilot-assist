// SPDX-License-Identifier: AGPL-3.0-or-later
#include "plan.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HOST "https://tiles.openfreemap.org/"

int pa_plan(double lat, double lon, double near_m, double far_m, pa_piece *out, int max) {
    const struct { int kind, z; double r; } part[] = { { 1, 14, near_m }, { 1, 12, near_m }, { 1, 11, far_m }, { 2, 11, far_m } };
    int n = 0;
    if (!(fabs(lat) <= 85 && fabs(lon) <= 180)) return -1;
    for (size_t i = 0; i < sizeof part / sizeof *part; i++) {
        const int z = part[i].z, all = 1 << z;
        const double phi = lat * M_PI / 180, x = (lon + 180) / 360 * all, y = (1 - asinh(tan(phi)) / M_PI) / 2 * all;
        const double d = part[i].r / (40075016.686 * cos(phi) / all);
        for (int ty = (int)fmax(0, floor(y - d)); ty <= (int)fmin(all - 1, floor(y + d)); ty++)
            for (int tx = (int)floor(x - d); tx <= (int)floor(x + d); tx++) {
                if (n >= max) return -1;
                out[n++] = (pa_piece){ part[i].kind, z, (tx + all) % all, ty, NULL, 0 };
            }
    }
    return n;
}

int pa_plan_url(const pa_piece *p, const char *tiles, char *out, size_t n) {
    if (p->kind == 2) return snprintf(out, n, "https://s3.amazonaws.com/elevation-tiles-prod/terrarium/%d/%d/%d.png", p->z, p->x, p->y) < (int)n ? 0 : -1;
    size_t at = 0;
    for (const char *s = tiles; *s; ) {
        int v = -1;
        if (!strncmp(s, "{z}", 3)) v = p->z; else if (!strncmp(s, "{x}", 3)) v = p->x; else if (!strncmp(s, "{y}", 3)) v = p->y;
        const int w = v >= 0 ? snprintf(out + at, n - at, "%d", v) : snprintf(out + at, n - at, "%c", *s);
        if (w < 0 || at + (size_t)w >= n) return -1;
        at += (size_t)w; s += v >= 0 ? 3 : 1;
    }
    return 0;
}

int pa_plan_tiles(const char *json, char *out, size_t n) {
    const char *s = strstr(json, "\"tiles\"");
    if (!s || !(s = strstr(s, HOST))) return -1;
    const size_t len = strcspn(s, "\"\\ \r\n");
    if (s[len] != '"' || len >= n) return -1;
    memcpy(out, s, len); out[len] = 0;
    return strstr(out, "{z}") && strstr(out, "{x}") && strstr(out, "{y}") ? 0 : -1;
}

static void put(uint8_t *b, uint32_t v) { for (int i = 0; i < 4; i++) b[i] = (uint8_t)(v >> (8 * i)); }

uint8_t *pa_plan_file(const pa_piece *p, int n, double lat, double lon, double near_m, double far_m, uint32_t when, size_t *size) {
    size_t all = 0;
    uint32_t have = 0;
    for (int i = 0; i < n; i++) if (p[i].n) { all += p[i].n; have++; }
    size_t at = 32 + (size_t)have * 24;
    uint8_t *b = calloc(1, at + all), *row = b + 32;
    if (!b) return NULL;
    memcpy(b, "PAMAP1", 6);
    const uint32_t head[] = { (uint32_t)(int32_t)lrint(lat * 1e7), (uint32_t)(int32_t)lrint(lon * 1e7), (uint32_t)near_m, (uint32_t)far_m, when, have };
    for (int i = 0; i < 6; i++) put(b + 8 + i * 4, head[i]);
    for (int i = 0; i < n; i++) {
        if (!p[i].n) continue;
        const uint32_t v[] = { (uint32_t)p[i].kind, (uint32_t)p[i].z, (uint32_t)p[i].x, (uint32_t)p[i].y, (uint32_t)at, (uint32_t)p[i].n };
        for (int k = 0; k < 6; k++) put(row + k * 4, v[k]);
        row += 24;
        memcpy(b + at, p[i].b, p[i].n);
        at += p[i].n;
    }
    *size = at;
    return b;
}
