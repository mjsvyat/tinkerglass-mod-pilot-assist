/* sim.h - a made-up flight as Betaflight's OSD would send it. The truth is known, so every number can be compared.
 * SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef SIM_H
#define SIM_H
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/core/flight.h"

#define LAT0 51.1283
#define LON0 71.4305
#define DEG (M_PI / 180)

typedef struct { pa_vec p, v; double heading, pitch, roll; int text; } truth;       /* text: 0 nothing, 1 ARMED, 2 DISARMED page */

static double g_seed = 1;
static double rnd(void) { static uint64_t s = 88172645463325252ULL; s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (double)(s >> 11) / 9007199254740992.0; }
static double gauss(void) { return sqrt(-2 * log(rnd() + 1e-12)) * cos(2 * M_PI * rnd()); }

typedef struct { double be, bn, bu; int64_t gps_ms, alt_ms; double lat, lon, alt, spd; pa_osd osd; double noise; } sim_link;

static void sim_open(sim_link *s, double noise) { memset(s, 0, sizeof *s); s->gps_ms = s->alt_ms = -100000; s->noise = noise; pa_osd_init(&s->osd); (void)g_seed; }

static int put(sim_link *s, int64_t ms, int row, int col, int attr, const char *t, pa_sample *out) {
    uint8_t d[80] = { 3, (uint8_t)row, (uint8_t)col, (uint8_t)attr };
    size_t n = strlen(t);
    memcpy(d + 4, t, n);
    return pa_osd_feed(&s->osd, d, n + 4, ms, out);
}

/* One OSD picture of the truth. GPS: 10 a second, white noise and a slow drift; altitude: twice a second, 0.1 m; the angles as Betaflight rounds them */
static int sim_picture(sim_link *s, int64_t ms, const truth *t, pa_sample *out) {
    if (ms - s->gps_ms >= 100) {
        s->be += gauss() * 0.03 * s->noise; s->bn += gauss() * 0.03 * s->noise;
        const double e = t->p.e + s->be + gauss() * 0.25 * s->noise, n = t->p.n + s->bn + gauss() * 0.25 * s->noise;
        s->lat = LAT0 + n / 111319.491; s->lon = LON0 + e / (111319.491 * cos(LAT0 * DEG));
        s->spd = hypot(t->v.e, t->v.n) + gauss() * 0.15 * s->noise; if (s->spd < 0) s->spd = 0;
        s->gps_ms = ms;
    }
    if (ms - s->alt_ms >= 500) { s->alt = t->p.u + gauss() * 0.15 * s->noise; s->alt_ms = ms; }
    uint8_t clear = 2, draw = 4;
    char b[64];
    pa_osd_feed(&s->osd, &clear, 1, ms, out);
    if (t->text == 2) { put(s, ms, 2, 14, 0, "--- STATS ---", out); return pa_osd_feed(&s->osd, &draw, 1, ms, out); }
    if (t->text == 1) put(s, ms, 8, 23, 0, "ARMED", out);
    snprintf(b, sizeof b, "\x89%.7f", s->lat); put(s, ms, 1, 1, 0, b, out);
    snprintf(b, sizeof b, "\x98%.7f", s->lon); put(s, ms, 1, 20, 0, b, out);
    snprintf(b, sizeof b, "\x7f%.1f\x0c", s->alt); put(s, ms, 10, 40, 0, b, out);
    snprintf(b, sizeof b, "\x70%3d\x9e", (int)lrint(s->spd * 3.6)); put(s, ms, 10, 2, 0, b, out);
    snprintf(b, sizeof b, "\x60%03d", ((int)floor(fmod(t->heading + 360, 360) + 0.5)) % 360); put(s, ms, 3, 26, 0, b, out);
    double pitch = -t->pitch;           /* Betaflight: nose down is positive */
    snprintf(b, sizeof b, "\x15%c%04.1f", pitch < 0 ? '-' : ' ', fabs(pitch)); put(s, ms, 5, 2, 0, b, out);
    snprintf(b, sizeof b, "\x14%c%04.1f", t->roll < 0 ? '-' : ' ', fabs(t->roll)); put(s, ms, 6, 2, 0, b, out);
    put(s, ms, 12, 2, 0, "\x1e\x1f" "17", out);
    return pa_osd_feed(&s->osd, &draw, 1, ms, out);
}

/* The circuit: 3 s on the ground, up to 12 m, then an oval of 90 x 50 m at 13 m/s; t in s */
#define T_UP 3.0
#define T_GO 7.0
static void place(double t, pa_vec *p) {
    double u = t < T_UP ? 0 : t < T_GO ? 12 * (0.5 - 0.5 * cos(M_PI * (t - T_UP) / (T_GO - T_UP))) : 12 + 4 * sin((t - T_GO) * 0.35);
    double s = t < T_GO ? 0 : t < T_GO + 3 ? 13.0 / 6 * (t - T_GO) * (t - T_GO) : 13 * (t - T_GO - 1.5);
    double a = s / 72;                  /* round the oval */
    *p = (pa_vec){ 45 * sin(a), 25 - 25 * cos(a), u };
    p->n = 45 - 45 * cos(a) * 1.0; p->e = 70 * sin(a);
}
static void circuit(double t, truth *o) {
    pa_vec a, b, c;
    const double d = 0.02;
    place(t - d, &a); place(t, &b); place(t + d, &c);
    o->p = b;
    o->v = (pa_vec){ (c.e - a.e) / (2 * d), (c.n - a.n) / (2 * d), (c.u - a.u) / (2 * d) };
    const double sp = hypot(o->v.e, o->v.n), ae = (c.e - 2 * b.e + a.e) / d / d, an = (c.n - 2 * b.n + a.n) / d / d;
    o->heading = sp > 0.3 ? fmod(atan2(o->v.e, o->v.n) / DEG + 360, 360) : 90;
    const double side = sp > 0.3 ? (ae * o->v.n - an * o->v.e) / sp : 0;         /* to the right */
    o->roll = atan(side / 9.81) / DEG;
    o->pitch = -fmin(sp * 1.4, 22);
    o->text = t > 1 && t < 1.6 ? 1 : t <= 1 ? 2 : 0;
}
#endif
