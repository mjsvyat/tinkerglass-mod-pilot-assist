/*
 * find.h - for the way to the drone on foot: where the pilot stands and where north is for the head sensor, whose yaw has
 * no zero of its own. No clock, no I/O. SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef PA_FIND_H
#define PA_FIND_H

#include <stddef.h>

#include "flight.h"

/* The goggles' own GPS, as DJI's system service writes it to its log once a second */
typedef struct { int32_t lat, lon; int64_t stamp; } pa_fix;     /* 1e-7 degrees; stamp: the GPS's time in ms */
int pa_fix_parse(const char *log, size_t n, pa_fix *out);       /* the last complete one; 0: none */

pa_vec pa_geo_way(int32_t lat, int32_t lon, int32_t to_lat, int32_t to_lon);   /* metres east and north */

/* north = yaw + offset. Known when the pilot set it, or once he has walked straight on, looking about where he goes.
 * The yaw may creep, so how fast it does is learned as well */
typedef struct {
    int weight;                 /* how often it was measured, 0: not known */
    double offset, rate;        /* degrees, degrees a minute, both at the time ms: pa_north_at() has it for now */
    double poo, por, prr;       /* how sure they are (a Kalman filter's P) */
    int64_t ms;
    int off_n; double off;      /* a walk that did not fit at all: the next one like it is believed */
    double shown; int64_t shown_ms;                     /* what is drawn: it glides to a new offset */
    int still;                  /* fixes to wait after standing, while the GPS catches up */
    int have, fixes;            /* the walk so far */
    int32_t lat0, lon0, lat, lon;
    int64_t since;
    double way, s, c;
    int looks;
} pa_north;
void pa_north_set(pa_north *n, int64_t ms, float yaw, float bearing);
double pa_north_at(const pa_north *n, int64_t ms);             /* the offset now */
double pa_north_shown(pa_north *n, int64_t ms);                /* the same without a jump, for drawing */
void pa_north_look(pa_north *n, float yaw);                     /* often */
int pa_north_walk(pa_north *n, int64_t ms, int32_t lat, int32_t lon);          /* for every fix; 1: the offset is new */

/* The pilot between two fixes: they come once a second, and a column nearby would jump with each */
typedef struct { int have; int32_t lat0, lon0; pa_vec fix, v, at; int64_t fix_ms, at_ms; } pa_walker;
void pa_walker_fix(pa_walker *w, int64_t ms, int32_t lat, int32_t lon);
int pa_walker_at(pa_walker *w, int64_t ms, int32_t *lat, int32_t *lon);        /* 0: not known */

/* While he stands the goggles' GPS holds one fix, and that fix may be metres off: with his first steps it leaps to where he is.
 * A place marked there by hand has to come along. 1: the fix *was turned out to be off by *by metres */
typedef struct { int same, left; pa_fix last, was; pa_vec at[4]; } pa_settle;
int pa_settle_fix(pa_settle *s, int32_t lat, int32_t lon, pa_fix *was, pa_vec *by);

const char *pa_side(double bearing);                            /* "north-east" */

#endif
