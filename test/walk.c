/*
 * walk.c - reads antenna.csv from a walk with the drone (Settings, Antenna Guide, test) and tells which level suits the hint.
 * The hint itself is replayed with the mod's own code. SPDX-License-Identifier: AGPL-3.0-or-later
 *   sh test/run.sh walk antenna.csv      (the file lies in OUT)
 *   sh test/run.sh walk sim > x.csv      an invented walk, to test this program
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/core/antenna.h"
#include "../src/core/level.h"

typedef struct { long long ms; float yaw; int dbm[2], percent; float pitch; } row;        /* pitch: since 0.3.3 */
static row R[40000];
static int N;

static float wrap(float d) { return d - 360 * floorf((d + 180) / 360); }
static int best(const row *r) { return r->dbm[0] > r->dbm[1] ? r->dbm[0] : r->dbm[1]; }
static int upward(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

/* The drone lies at yaw 40; he goes away, a wall comes after two minutes, and he turns round twice at every stop */
static void sim(void) {
    unsigned seed = 7;
    for (int i = 0; i < 1100; i++) {
        const double t = i * 0.64;
        const float yaw = wrap((float)(40 + (fmod(t, 60) < 40 ? fmod(t, 60) * 18 : 20 * sin(t))));
        seed = seed * 1103515245u + 12345u;
        const double noise = (double)((seed >> 16) % 7) - 3, m = 3 + t * 0.35, front = cos((yaw - 40) * M_PI / 180);
        const int d = (int)lrint(-46 - 20 * log10(m / 3) + 7 * (front - 1) - (t > 120 ? 14 : 0) + noise);
        const int q = d > -78 ? 100 : d < -92 ? 0 : (d + 92) * 100 / 14;
        printf("%lld,%.0f,%d,%d,%d\n", 100000 + llrint(t * 1000), (double)yaw, d, d - 3, q);
    }
}

static void replay(int level) {
    static pa_antenna a;
    memset(&a, 0, sizeof a);
    long long shown = 0, weak = 0, all = 0;
    int hints = 0, right = 0, judged = 0, on = 0;
    for (int i = 0; i + 1 < N; i++) {
        pa_antenna_signal(&a, R[i].ms, (pa_gaze){ R[i].yaw, R[i].pitch }, pa_level_percent(R[i].dbm));
        long long to = R[i + 1].ms;
        if (to - R[i].ms > 5000) to = R[i].ms + 5000;
        for (long long t = R[i].ms; t < to; t += 50) {
            const float yaw = R[i].yaw + wrap(R[i + 1].yaw - R[i].yaw) * (float)(t - R[i].ms) / (float)(R[i + 1].ms - R[i].ms);
            pa_antenna_aim(&a, t, (pa_gaze){ yaw, R[i].pitch }, level, NULL, 0);
            all += 50; weak += a.weak ? 50 : 0; shown += a.show > 0.1f ? 50 : 0;
            if (a.show > 0.1f && !on) {
                /* was it right? the best reading within 15 seconds on that side against the one straight on */
                int there = -200;
                hints++;
                for (int j = i > 25 ? i - 25 : 0; j < N && R[j].ms < t + 15000; j++) {
                    const float off = wrap(R[j].yaw - yaw) * (float)a.side;
                    if (off > 20 && off < 170 && best(R + j) > there) there = best(R + j);
                }
                if (there > -200) { judged++; right += there >= best(R + i) + 3; }
            }
            on = a.show > (on ? 0.02f : 0.1f);
        }
    }
    printf("  %3d%% (%4.0f dBm)  weak %3.0f%% of the time, hint seen %3.0f%%, %2d hints, %d of %d to a better side\n", level, level * 0.6 - 110,
           all ? 100.0 * weak / all : 0, all ? 100.0 * shown / all : 0, hints, right, judged);
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "sim")) { sim(); return 0; }
    FILE *f = argc > 1 ? fopen(argv[1], "r") : NULL;
    char b[200];
    int bad = 0, gaps = 0;
    if (!f) { fprintf(stderr, "usage: walk file.csv | sim\n"); return 2; }
    while (N < 40000 && fgets(b, sizeof b, f)) {
        row r = { 0 };
        if (sscanf(b, "%lld,%f,%d,%d,%d,%f", &r.ms, &r.yaw, r.dbm, r.dbm + 1, &r.percent, &r.pitch) < 5) { bad++; continue; }
        if (N && r.ms <= R[N - 1].ms) { printf("the clock starts again at line %d: only what follows is used\n", N + bad + 1); N = 0; gaps = 0; }
        if (N && r.ms - R[N - 1].ms > 3000) gaps++;
        R[N++] = r;
    }
    fclose(f);
    if (N < 20) { printf("only %d readings\n", N); return 1; }
    static int d[40000];
    for (int i = 0; i < N; i++) d[i] = best(R + i);
    qsort(d, (size_t)N, sizeof *d, upward);
    printf("%d readings in %.1f minutes, %d unread lines, %d gaps over 3 s\n", N, (double)(R[N - 1].ms - R[0].ms) / 60000, bad, gaps);
    printf("better antenna: %d dBm at the weakest, %d in the middle, %d at the strongest\n\n", d[0], d[N / 2], d[N - 1]);

    printf("DJI's own percent against the antennas\n");
    for (int from = -50; from >= -110; from -= 5) {
        int n = 0, low = 100, broken = 0;
        double sum = 0;
        for (int i = 0; i < N; i++) if (best(R + i) <= from && best(R + i) > from - 5 && R[i].percent >= 0) {
            n++; sum += R[i].percent; broken += R[i].percent < 50;
            if (R[i].percent < low) low = R[i].percent;
        }
        if (n) printf("  %4d..%4d dBm  %4d readings, %3.0f%% on average, %3d%% at least, below 50%%: %d\n", from, from - 4, n, sum / n, low, broken);
    }

    printf("\nBy direction, against the mean of the 40 readings around it (that takes the distance out)\n");
    double s[12] = { 0 };
    int k[12] = { 0 };
    for (int i = 0; i < N; i++) {
        double m = 0;
        int n = 0;
        for (int j = i > 20 ? i - 20 : 0; j < N && j < i + 20; j++) { m += best(R + j); n++; }
        const int at = ((int)floorf((wrap(R[i].yaw) + 180) / 30) + 12) % 12;
        s[at] += best(R + i) - m / n; k[at]++;
    }
    for (int i = 0; i < 12; i++) if (k[i]) printf("  %4d..%4d  %4d readings, %+.1f dB\n", i * 30 - 180, i * 30 - 150, k[i], s[i] / k[i]);

    printf("\nThe hint at other levels\n");
    for (int level = 10; level <= 80; level += 5) replay(level);
    return 0;
}
