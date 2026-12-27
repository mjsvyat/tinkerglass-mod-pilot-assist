// SPDX-License-Identifier: AGPL-3.0-or-later
#include "radio.h"

#include "../core/level.h"
#include "tgc.h"

#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* /blackbox/flight0083/sdrs/SDRUART-0083-04.log: only read here. It grows by some 10 KB a second, in bursts, and a new one follows
 * after 20 MB. A burst comes one to three seconds late, so the time of a reading is the modem's own, moved to this clock by the
 * least delay seen. */
#ifndef ROOT
#define ROOT "/blackbox"
#endif

static int g_f = -1;
static off_t g_at;
static char g_name[PATH_MAX];
static int64_t g_offset = INT64_MAX;

static int newest(char *out, size_t n) {
    char dir[PATH_MAX], b[16], best[NAME_MAX + 1] = "";
    if (tgc_read(ROOT "/flight_latest", b, sizeof b) <= 0) return -1;
    snprintf(dir, sizeof dir, ROOT "/flight%04d/sdrs", atoi(b));
    DIR *d = opendir(dir);
    if (!d) return -1;
    for (struct dirent *e; (e = readdir(d));) if (!strncmp(e->d_name, "SDRUART-", 8) && strcmp(e->d_name, best) > 0) snprintf(best, sizeof best, "%s", e->d_name);
    closedir(d);
    return best[0] && (size_t)snprintf(out, n, "%s/%s", dir, best) < n ? 0 : -1;
}

void pa_radio_close(void) {
    if (g_f >= 0) close(g_f);
    g_f = -1;
    g_name[0] = 0;
    g_offset = INT64_MAX;
}

int pa_radio_read(int64_t now, pa_level *out, int max) {
    static int64_t again, look;
    static char b[65536];
    static size_t have;
    int n = 0;
    if (now < again) return 0;
    again = now + 500;
    if (now >= look) {                          /* is there a newer one? */
        char name[PATH_MAX];
        look = now + 5000;
        if (newest(name, sizeof name) == 0 && strcmp(name, g_name)) {
            const int f = open(name, O_RDONLY | O_CLOEXEC);
            struct stat s;
            if (f >= 0 && fstat(f, &s) == 0) {
                g_at = g_name[0] ? 0 : s.st_size;       /* the first one from its end */
                if (g_f >= 0) close(g_f);
                g_f = f; have = 0;
                snprintf(g_name, sizeof g_name, "%s", name);
            } else if (f >= 0) close(f);
        }
    }
    if (g_f < 0) return 0;
    struct stat s = { 0 };
    if (fstat(g_f, &s) < 0) return 0;
    if (s.st_size - g_at > (off_t)sizeof b) { g_at = s.st_size - (off_t)sizeof b / 2; have = 0; }
    if (s.st_size < g_at) { g_at = 0; have = 0; }
    const ssize_t got = pread(g_f, b + have, sizeof b - have, g_at);
    if (got <= 0) return 0;
    g_at += got; have += (size_t)got;
    size_t from = 0;
    for (char *nl; (nl = memchr(b + from, '\n', have - from)); from = (size_t)(nl - b) + 1) {
        pa_level l;
        int64_t stamp;
        if (!pa_level_parse(b + from, (size_t)(nl - b) - from, &stamp, l.dbm)) continue;
        if (g_offset == INT64_MAX || now - stamp < g_offset || now - stamp > g_offset + 15000) g_offset = now - stamp;
        l.ms = stamp + g_offset;
        if (now - l.ms > 4000) continue;
        if (n == max) { memmove(out, out + 1, (size_t)(max - 1) * sizeof *out); n--; }
        out[n++] = l;
    }
    have -= from;
    memmove(b, b + from, have);
    if (have == sizeof b) have = 0;
    return n;
}
