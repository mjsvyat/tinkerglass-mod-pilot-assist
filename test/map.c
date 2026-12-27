/* map.c - draws the map into pictures: map <file.pam> <font.tgf> <lat> <lon> [relief]. SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>
#include <sys/mman.h>
#include <string.h>
#include "../src/core/chart.h"
#include "../src/core/find.h"
static void look(void *ctx, const pa_feature *f) { *(double *)ctx += (double)f->xy[f->part[f->parts] * 2 - 1] + f->cls[0]; }
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
int main(int argc, char **argv) {
    if (argc < 5) return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END); const long n = ftell(f); rewind(f);
    uint8_t *b = malloc((size_t)n);
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) return 2;
    fclose(f);
    tgf_font font; static pa_chart c;
    if (tgf_load(&font, argv[2]) < 0) return 3;
    double t = ms();
    if (pa_chart_open(&c, b, (size_t)n, &font) < 0) { puts("broken"); return 1; }
    printf("open %.0f ms, %d tiles, terrain %d x %d\n", ms() - t, c.pack.n, c.hw, c.hh);
    canvas_t p = { 1240, 876, 1240, malloc(1240 * 876 * 4) };
    pa_view v = { atof(argv[3]), atof(argv[4]), 0.5, argc > 5, "name:ru" };
    for (int i = 0; i < 7; i++, v.mpp *= 2) {
        t = ms(); pa_chart_draw(&c, &p, &v); const double first = ms() - t;
        t = ms(); pa_chart_draw(&c, &p, &v);
        printf("%4.1f m a pixel: %.0f ms, again %.0f ms\n", v.mpp, first, ms() - t);
        char name[32]; snprintf(name, sizeof name, "map%d%d.ppm", argc > 5, i);
        f = fopen(name, "wb"); fprintf(f, "P6\n%d %d\n255\n", p.w, p.h);
        for (int k = 0; k < p.w * p.h; k++) { const uint8_t q[3] = { p.px[k] >> 16, p.px[k] >> 8, p.px[k] }; fwrite(q, 1, 3, f); }
        fclose(f);
    }
    /* against numbers that were worked out elsewhere: argv[6..]: lat lon metres */
    int bad = 0;
    for (int i = 6; i + 2 < argc; i += 3) {
        double h = -9999;
        pa_chart_height(&c, atof(argv[i]), atof(argv[i + 1]), &h);
        if (fabs(h - atof(argv[i + 2])) > 2) { bad++; printf("height %.1f, not %s\n", h, argv[i + 2]); }
    }
    v.mpp = 4;
    float x, y;
    const pa_vec w = pa_geo_way((int32_t)(v.lat * 1e7), (int32_t)(v.lon * 1e7), (int32_t)(v.lat * 1e7) + 90000, (int32_t)(v.lon * 1e7) + 140000);
    pa_chart_xy(&p, &v, v.lat + 0.009, v.lon + 0.014, &x, &y);
    if (fabs((x - 620) * 4 - w.e) > 5 || fabs((438 - y) * 4 - w.n) > 5) { bad++; printf("a place is off: %.1f %.1f, not %.1f %.1f\n", (x - 620) * 4, (438 - y) * 4, w.e, w.n); }
    pa_view u = v; pa_chart_move(&u, 300, -200); pa_chart_xy(&p, &v, u.lat, u.lon, &x, &y);
    if (fabs(x - 920) > 0.6 || fabs(y - 238) > 0.6) { bad++; puts("a move is off"); }
    pa_chart_close(&c);
    /* files that arrived broken: wrong bytes, too short */
    uint8_t *q = malloc((size_t)n);
    unsigned r = 1;
    int opened = 0;
    for (int k = 0; k < 150; k++) {
        memcpy(q, b, (size_t)n);
        for (int j = 0; j < 400; j++) { r = r * 1103515245 + 12345; q[(k % 3 ? 32 : 0) + (r >> 4) % (size_t)(n - 32)] = (uint8_t)(r >> 20); }
        const size_t size = k % 5 ? (size_t)n : (size_t)n / 2;
        if (pa_chart_open(&c, q, size, &font) < 0) continue;
        opened++;
        v.mpp = k % 2 ? 4 : 16; v.relief = k % 4 == 0;
        pa_chart_draw(&c, &p, &v);
        pa_chart_close(&c);
    }
    /* broken tiles, right before memory that must not be touched */
    size_t len = 0, un = 0;
    const uint8_t *pt = NULL;
    pa_pack pk;
    pa_pack_open(&pk, b, (size_t)n);
    for (int i = 0; i < pk.n && !pt; i++) { const uint8_t *e = b + 32 + i * 24; if (e[0] == PA_VECTOR && e[4] == 12) pt = pa_pack_find(&pk, PA_VECTOR, 12, e[8] | e[9] << 8, e[12] | e[13] << 8, &len); }
    uint8_t *raw = pt ? pa_unpack(pt, len, 6u << 20, &un) : NULL;
    const size_t page = 4096, room = (un + page - 1) / page * page;
    uint8_t *wall = mmap(NULL, room + page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0), *at = wall + room - un;
    mprotect(wall + room, page, PROT_NONE);
    double sum = 0;
    int good = 0;
    static const char *const L[] = { "transportation", "place", "landuse", "water" };
    for (int k = 0; raw && k < 4000; k++) {
        memcpy(at, raw, un);
        for (int j = 0; j < 1 + k % 9; j++) { r = r * 1103515245 + 12345; at[(r >> 4) % un] = (uint8_t)(r >> 20); }
        good += pa_mvt(at + k % 3, un - (size_t)(k % 3), L[k % 4], "name:ru", look, &sum) >= 0;
    }
    printf("4000 broken tiles of %zu bytes read, %d of them usable\n", un, good);
    printf("%d broken files drawn, %d checks failed\n", opened, bad);
    return bad != 0;
}
