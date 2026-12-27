// SPDX-License-Identifier: AGPL-3.0-or-later
#include "mapfile.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "app.h"
#include "core/words.h"
#include "tgc.h"

#define LARGEST (60 << 20)

static const char *where(int kept) {
    static char p[2][PATH_MAX];
    const char *dir = kept ? getenv("TG_DATA_DIR") : PA_MAP_TMP;
    if (!dir || !*dir) return NULL;
    return tgc_join(p[kept], sizeof p[kept], dir, PA_MAP);
}

int pa_map_open(pa_mapfile *f) {
    struct stat s[2];
    int have[2];
    memset(f, 0, sizeof *f);
    for (int i = 0; i < 2; i++) have[i] = where(i) && stat(where(i), &s[i]) == 0 && s[i].st_size > 0 && s[i].st_size <= LARGEST;
    if (!have[0] && !have[1]) return -1;
    f->kept = !have[0] || (have[1] && s[1].st_mtime >= s[0].st_mtime);
    const int d = open(where(f->kept), O_RDONLY | O_CLOEXEC);
    if (d < 0) return -1;
    void *m = mmap(NULL, (size_t)s[f->kept].st_size, PROT_READ, MAP_PRIVATE, d, 0);
    close(d);
    if (m == MAP_FAILED) return -1;
    f->b = m; f->size = (size_t)s[f->kept].st_size;
    return 0;
}

void pa_map_close(pa_mapfile *f) {
    if (f->b) munmap(f->b, f->size);
    memset(f, 0, sizeof *f);
}

int pa_map_delete(void) {
    int bad = 0;
    for (int i = 0; i < 2; i++) if (where(i) && unlink(where(i)) < 0 && errno != ENOENT) bad = -1;
    return bad;
}

void pa_map_about(const pa_mapfile *f, const pa_pack *p, char *a, size_t na, char *b, size_t nb) {
    char day[24] = "?";
    const time_t t = (time_t)p->when;
    struct tm tm;
    if (localtime_r(&t, &tm)) strftime(day, sizeof day, "%d.%m.%Y", &tm);
    snprintf(a, na, pa_t("%.1f MB, from %s"), (double)f->size / 1e6, day);
    snprintf(b, nb, pa_t("Map %u km, terrain %u km, kept until %s"), p->near_m / 1000, p->far_m / 1000, pa_t(f->kept ? "deleted" : "the goggles are switched off"));
}
