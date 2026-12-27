// SPDX-License-Identifier: AGPL-3.0-or-later
#include "find.h"
#include "words.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RAD (M_PI / 180)
#define M_PER_1E7 0.0111319491
#define WALK_M 10.0                     /* so far straight on tells a direction; from fix to fix a GPS errs little */
#define WALK_MS 30000
#define WALK_SURE 10.0                  /* degrees: people do not look exactly where they go */
#define HAND_SURE 6.0                   /* and a phone's compass is not exact either */
#define RATE_SURE 10.0                  /* degrees a minute, before anything is known of the creep */
#define RATE_KEEPS 6.0                  /* minutes: older knowledge of the creep fades */
#define RATE_MAX 25.0
#define GLIDE 2.0                       /* degrees a second */
#define STILL_N 3                       /* fixes after standing that tell no direction */

static double wrap(double d) { return d - 360 * floor((d + 180) / 360); }

int pa_fix_parse(const char *log, size_t n, pa_fix *out) {
    pa_fix now = { 0 };
    int parts = 0, found = 0;
    for (const char *p = log, *end = log + n; p < end;) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        if (!nl) break;                         /* half a line */
        char b[256];
        const size_t len = (size_t)(nl - p) < sizeof b - 1 ? (size_t)(nl - p) : sizeof b - 1;
        const char *at = len > 6 ? memchr(p, 'G', len) : NULL;
        while (at && ((size_t)(p + len - at) < 6 || memcmp(at, "GNSS: ", 6))) at = (size_t)(p + len - at) > 1 ? memchr(at + 1, 'G', (size_t)(p + len - at - 1)) : NULL;
        if (at) {
            const size_t rest = (size_t)(p + len - at) - 6;
            memcpy(b, at + 6, rest); b[rest] = 0;
            char *stop;
            if (!strncmp(b, "latitude:", 9)) { const double v = strtod(b + 9, &stop); now = (pa_fix){ 0 }; parts = stop != b + 9 && fabs(v) <= 90 ? 1 : 0; now.lat = (int32_t)lrint((fabs(v) <= 90 ? v : 0) * 1e7); }
            else if (!strncmp(b, "longtitude:", 11) && parts == 1) { const double v = strtod(b + 11, &stop); if (stop != b + 11 && fabs(v) <= 180) { now.lon = (int32_t)lrint(v * 1e7); parts = 2; } }
            else if (!strncmp(b, "timestamp:", 10) && parts == 2) {
                now.stamp = strtoll(b + 10, &stop, 10);
                if (stop != b + 10 && (now.lat || now.lon)) { *out = now; found = 1; }
                parts = 0;
            }
        }
        p = nl + 1;
    }
    return found;
}

pa_vec pa_geo_way(int32_t lat, int32_t lon, int32_t to_lat, int32_t to_lon) {
    double d = (double)to_lon - lon;
    if (d > 1.8e9) d -= 3.6e9; else if (d < -1.8e9) d += 3.6e9;
    return (pa_vec){ d * M_PER_1E7 * cos(lat * 1e-7 * RAD), ((double)to_lat - lat) * M_PER_1E7, 0 };
}

double pa_north_at(const pa_north *n, int64_t ms) {
    const double min = fmin(fmax((double)(ms - n->ms) / 60000, 0), 10);
    return wrap(n->offset + n->rate * RATE_KEEPS * (1 - exp(-min / RATE_KEEPS)));
}

double pa_north_shown(pa_north *n, int64_t ms) {
    const double to = pa_north_at(n, ms), by = wrap(to - n->shown), most = GLIDE * fmax((double)(ms - n->shown_ms), 0) / 1000;
    n->shown = !n->shown_ms || fabs(by) <= most ? to : wrap(n->shown + copysign(most, by));
    n->shown_ms = ms;
    return n->shown;
}

static void north_to(pa_north *n, int64_t ms) {
    const double min = fmin(fmax((double)(ms - n->ms) / 60000, 0), 10), keep = exp(-min / RATE_KEEPS), t = RATE_KEEPS * (1 - keep);
    n->offset = pa_north_at(n, ms);
    n->rate *= keep;
    n->poo += 2 * t * n->por + t * t * n->prr + 9 * min;
    n->por = keep * (n->por + t * n->prr);
    n->prr = keep * keep * n->prr + (1 - keep * keep) * RATE_SURE * RATE_SURE;
    n->ms = ms;
}

/* hand: he said so, it is taken as it is; a walk is weighed */
static void north_is(pa_north *n, int64_t ms, double is, double sure, int hand) {
    if (!n->weight) { n->rate = n->por = 0; n->prr = RATE_SURE * RATE_SURE; n->shown_ms = 0; }
    else {
        north_to(n, ms);
        const double by = wrap(is - n->offset), s = n->poo + sure * sure, ko = n->poo / s, kr = n->por / s;
        if (!hand && fabs(by) > 2.5 * sqrt(s)) {        /* walked backwards, or sideways? Only twice the same is believed */
            const int same = n->off_n && fabs(wrap(is - n->off)) < 25;
            n->off = is; n->off_n = 1;
            if (!same) return;
            n->rate = n->por = 0; n->prr = RATE_SURE * RATE_SURE; hand = 1;
        } else {
            n->offset = wrap(n->offset + ko * by);
            n->rate = fmax(-RATE_MAX, fmin(RATE_MAX, n->rate + kr * by));
            n->prr -= kr * n->por; n->por *= 1 - ko; n->poo *= 1 - ko;
        }
    }
    if (hand || !n->weight) { n->offset = wrap(is); n->poo = sure * sure; }
    n->ms = ms; n->off_n = 0;
    n->weight++;
}

void pa_north_set(pa_north *n, int64_t ms, float yaw, float bearing) { north_is(n, ms, wrap(bearing - yaw), HAND_SURE, 1); n->shown_ms = 0; }

void pa_north_look(pa_north *n, float yaw) { n->s += sin(yaw * RAD); n->c += cos(yaw * RAD); n->looks++; }

static void walk_from(pa_north *n, int64_t ms, int32_t lat, int32_t lon) {
    n->have = 1; n->fixes = 0; n->since = ms; n->way = n->s = n->c = 0; n->looks = 0;
    n->lat0 = n->lat = lat; n->lon0 = n->lon = lon;
}

int pa_north_walk(pa_north *n, int64_t ms, int32_t lat, int32_t lon) {
    if (!n->have) { walk_from(n, ms, lat, lon); return 0; }
    const pa_vec step = pa_geo_way(n->lat, n->lon, lat, lon), all = pa_geo_way(n->lat0, n->lon0, lat, lon);
    const double far = hypot(all.e, all.n);
    if (hypot(step.e, step.n) < 0.05) n->still = STILL_N;
    if (n->still) { n->still--; walk_from(n, ms, lat, lon); return 0; }
    n->way += hypot(step.e, step.n); n->lat = lat; n->lon = lon; n->fixes++;
    /* a position that wanders while he stands goes to and fro; a jump is no walk */
    if (ms - n->since > WALK_MS || hypot(step.e, step.n) > 8 || (n->way > 8 && far < 0.7 * n->way)) { walk_from(n, ms, lat, lon); return 0; }
    if (far < WALK_M || n->fixes < 5) return 0;
    const double steady = n->looks ? hypot(n->s, n->c) / n->looks : 0, seen = wrap(atan2(all.e, all.n) / RAD - atan2(n->s, n->c) / RAD);
    walk_from(n, ms, lat, lon);
    if (steady < 0.95) return 0;                /* he looked around too much */
    const int was = n->weight;
    north_is(n, ms, seen, WALK_SURE, 0);
    return n->weight > was;
}

int pa_settle_fix(pa_settle *s, int32_t lat, int32_t lon, pa_fix *was, pa_vec *by) {
    const int moved = lat != s->last.lat || lon != s->last.lon;
    if (!s->left) {
        if (!moved) { s->same++; return 0; }
        if (s->same >= 3) { s->was = s->last; s->left = 1; s->at[0] = pa_geo_way(s->was.lat, s->was.lon, lat, lon); }
        s->last = (pa_fix){ lat, lon, 0 }; s->same = 1;
        return 0;
    }
    s->last = (pa_fix){ lat, lon, 0 }; s->same = 1;
    if (!moved) { s->left = 0; return 0; }              /* only a step or two: he may have moved, or the GPS */
    s->at[s->left++] = pa_geo_way(s->was.lat, s->was.lon, lat, lon);
    if (s->left < 4) return 0;
    s->left = 0;
    /* he walks on like this now: what of the first leap was not walking? */
    const pa_vec v = { (s->at[3].e - s->at[0].e) / 3, (s->at[3].n - s->at[0].n) / 3, 0 }, leap = s->at[0];
    const double speed = hypot(v.e, v.n);
    if (speed < 0.5 || speed > 4) return 0;
    const double along = fmin(fmax((leap.e * v.e + leap.n * v.n) / speed, 0), 3 * speed);
    *by = (pa_vec){ leap.e - along * v.e / speed, leap.n - along * v.n / speed, 0 };
    *was = s->was;
    const double far = hypot(by->e, by->n);
    return far >= 1.5 && far <= 12;
}

void pa_walker_fix(pa_walker *w, int64_t ms, int32_t lat, int32_t lon) {
    if (!w->have) { memset(w, 0, sizeof *w); w->lat0 = lat; w->lon0 = lon; w->have = 1; w->fix_ms = w->at_ms = ms; return; }
    const pa_vec p = pa_geo_way(w->lat0, w->lon0, lat, lon);
    const double s = (double)(ms - w->fix_ms) / 1000, e = p.e - w->fix.e, n = p.n - w->fix.n;
    if (s > 4 || hypot(e, n) > 12) { w->v = (pa_vec){ 0, 0, 0 }; w->at = p; w->at_ms = ms; }     /* away for a while: there at once */
    else if (s > 0.2) { w->v.e += 0.6 * (e / s - w->v.e); w->v.n += 0.6 * (n / s - w->v.n); }
    if (hypot(e, n) < 0.05) w->v = (pa_vec){ 0, 0, 0 };         /* the goggles' GPS holds still when he does */
    w->fix = p; w->fix_ms = ms;
}

int pa_walker_at(pa_walker *w, int64_t ms, int32_t *lat, int32_t *lon) {
    if (!w->have) return 0;
    const double ahead = fmin(fmax((double)(ms - w->fix_ms) / 1000, 0), 1.2), s = (double)(ms - w->at_ms) / 1000;
    if (s > 0) {
        const double k = 1 - exp(-s / 0.5);
        w->at.e += k * (w->fix.e + w->v.e * ahead - w->at.e);
        w->at.n += k * (w->fix.n + w->v.n * ahead - w->at.n);
        w->at_ms = ms;
    }
    *lat = (int32_t)lrint(w->lat0 + w->at.n / M_PER_1E7);
    *lon = (int32_t)lrint(w->lon0 + w->at.e / M_PER_1E7 / cos(w->lat0 * 1e-7 * RAD));
    return 1;
}

const char *pa_side(double bearing) {
    static const char *const side[8] = { "north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west" };
    return pa_t(side[(int)floor(fmod(bearing + 382.5, 360) / 45) & 7]);
}
