// SPDX-License-Identifier: AGPL-3.0-or-later
#include "marks.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "tgc.h"

const char *pa_marks_path(void) {
    static char path[PATH_MAX];
    const char *dir = getenv("TG_DATA_DIR");
    if (!dir || !*dir) return NULL;
    tgc_mkdirs(dir, 0755);
    return tgc_join(path, sizeof path, dir, PA_MARKS);
}

void pa_marks_load(pa_marks *m) {
    memset(m, 0, sizeof *m);
    const char *path = pa_marks_path();
    FILE *f = path ? fopen(path, "r") : NULL;
    if (!f) return;
    char line[256];
    while (m->n < PA_MARKS_MAX && fgets(line, sizeof line, f)) {
        pa_mark k = { 0 };
        long long wall;
        int shown;
        if (sscanf(line, "1 %d %d %lld %d %d %f %f %f %f %f %f %f", &shown, &k.kind, &wall, &k.lat, &k.lon, &k.height, &k.speed, &k.course, &k.climb, &k.zone_e, &k.zone_n, &k.zone_r) != 12) continue;
        if (k.kind < PA_LINK_LOST || k.kind > PA_SPOT || !(k.zone_r > 0 && k.zone_r < 100000)) continue;
        k.wall = wall;
        m->m[m->n] = k; m->shown[m->n++] = shown != 0;
    }
    fclose(f);
}

int pa_marks_save(const pa_marks *m) {
    const char *path = pa_marks_path();
    if (!path) { errno = ENOENT; return -1; }
    char b[PA_MARKS_MAX * 200];
    size_t at = 0;
    b[0] = 0;
    for (int i = 0; i < m->n; i++) {
        const pa_mark *k = &m->m[i];
        at += (size_t)snprintf(b + at, sizeof b - at, "1 %d %d %lld %d %d %.1f %.1f %.0f %.1f %.1f %.1f %.1f\n", m->shown[i], k->kind, (long long)k->wall, k->lat, k->lon,
                               k->height, k->speed, k->course, k->climb, k->zone_e, k->zone_n, k->zone_r);
        if (at >= sizeof b) { errno = EOVERFLOW; return -1; }
    }
    return tgc_write_atomic(path, b, at, 0644);
}

void pa_marks_drop(pa_marks *m, int i) {
    if (i < 0 || i >= m->n) return;
    memmove(&m->m[i], &m->m[i + 1], (size_t)(m->n - 1 - i) * sizeof *m->m);
    memmove(&m->shown[i], &m->shown[i + 1], (size_t)(m->n - 1 - i) * sizeof *m->shown);
    m->n--;
}

void pa_marks_add(pa_marks *m, const pa_mark *k) {
    if (m->n == PA_MARKS_MAX) m->n--;           /* the oldest goes */
    memmove(&m->m[1], &m->m[0], (size_t)m->n * sizeof *m->m);
    memmove(&m->shown[1], &m->shown[0], (size_t)m->n * sizeof *m->shown);
    m->m[0] = *k; m->shown[0] = 1; m->n++;
}
