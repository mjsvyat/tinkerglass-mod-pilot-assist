/* north.c - a recorded walk (test/data/walk.txt) through the search for north. SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include "../src/core/find.h"
#include <math.h>
int main(int argc, char **argv) {
    FILE *f = fopen(argc > 1 ? argv[1] : "walk.txt", "r");
    char b[128];
    pa_north n = { 0 };
    pa_settle s = { 0 };
    pa_fix from;
    pa_vec by;
    long long next = 0;
    if (!f) return 1;
    while (fgets(b, sizeof b, f)) {
        long long ms; double e, o;
        if (sscanf(b, "L %lld %lf", &ms, &e) == 2) pa_north_look(&n, (float)e);
        else if (sscanf(b, "F %lld %lf %lf", &ms, &e, &o) == 3) {
            const double was = n.weight ? pa_north_at(&n, ms) : 0;
            const int32_t lat = 511280000 + (int32_t)lrint(o / 0.0111319491), lon = 714300000 + (int32_t)lrint(e / 0.0111319491 / cos(51.128 * M_PI / 180));
            if (pa_settle_fix(&s, lat, lon, &from, &by)) printf("%5.1f s  the GPS held a place that was off: by %.1f m east, %.1f m north\n", (double)ms / 1000, by.e, by.n);
            if (ms > 330000 && ms < 363000 && ms >= next) { printf("%5.1f s  drawn with %.0f\n", (double)ms / 1000, pa_north_shown(&n, ms)); next = ms + 4000; } else if (n.weight) pa_north_shown(&n, ms);
            if (pa_north_walk(&n, ms, lat, lon))
                printf("%5.1f s  walk %d: offset %4.0f (it was held for %4.0f), creep %+.1f degrees a minute\n", (double)ms / 1000, n.weight, n.offset, was, n.rate);
        }
    }
    for (int t = 420; t <= 600; t += 30) printf("%d s: %.0f\n", t, pa_north_at(&n, t * 1000));
    return 0;
}
