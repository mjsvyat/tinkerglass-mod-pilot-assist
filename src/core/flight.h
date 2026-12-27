/*
 * flight.h - from OSD samples to where the drone is, where it flew and where it fell.
 * Metres east, north and up from the origin, the first position of the session. No clock, no I/O.
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef PA_FLIGHT_H
#define PA_FLIGHT_H

#include "osd.h"

typedef struct { double e, n, u; } pa_vec;

#define PA_TRAIL 4096
typedef struct { float e, n, u; int32_t ds; uint8_t gap; } pa_dot;      /* ds: 0.1 s since the session began; gap: nothing between it and the one before */

enum { PA_LINK_LOST = 1, PA_DISARMED = 2, PA_IMPACT = 3, PA_SPOT = 4 };      /* SPOT: set by hand, on foot */

typedef struct {
    int kind;                   /* PA_LINK_LOST...; 0: none */
    int64_t wall;               /* seconds since 1970, the caller's */
    int32_t lat, lon;           /* the last point */
    float height;               /* m over where it was armed */
    float speed, course, climb; /* m/s, degrees, m/s */
    float zone_e, zone_n;       /* the middle of the search zone, m from the last point */
    float zone_r;               /* its radius, m */
} pa_mark;

typedef struct { pa_vec at; float heading, pitch, roll; float turn; } pa_pose;       /* turn: degrees a second */

typedef struct {
    /* the origin and the filtered state */
    int have_origin, have_pos, have_alt, have_att;
    int32_t lat0, lon0;
    double cos_lat;
    pa_vec p, v;
    int64_t pos_ms, alt_ms, att_ms, seen_ms, first_ms;
    float raw_alt, ground;      /* ground: what the altitude says down here. Before it is armed Betaflight shows the GPS's, over the sea */
    int high_n;
    int32_t raw_lat, raw_lon;
    int far_n;
    float heading, pitch, roll, d_heading, d_pitch, d_roll;
    float speed;
    /* the take-off point: where it last stood; its height is 0 */
    int have_home;
    pa_vec home;
    /* flying */
    int airborne, armed, lost;
    int fallen;                 /* a marker was set and it was not armed since: where it stands is not the take-off point */
    int doubt;                  /* the link is back after a "link lost": 1 just now, 2 back_p is known. Does it fly, or lie there? */
    int64_t back_ms;
    pa_vec back_p, mark_p;      /* mark_p: where the drone was for the last marker */
    int64_t moving_ms, still_ms;
    /* it lies there and its GPS goes on: the mean of that is better than the last point */
    int lie, lie_n, lie_told;   /* lie: 0 no marker, 1 may be measured, 2 picked up or flown on: over */
    int64_t lie_ms, lie_at;
    pa_vec lie_p;
    /* a hard stop that may have been an impact */
    float fast[16]; int64_t fast_ms[16]; int fast_at;
    int hit;
    int64_t hit_ms, tilt_ms;
    pa_vec hit_p, hit_v;
    double hit_settled;
    /* the trail, a ring */
    pa_dot dot[PA_TRAIL];
    int went;                   /* faster than anybody walks since it took off: it is flown, not carried */
    int dots, next, gap;
} pa_flight;

enum { PA_NOTHING = 0, PA_MARK = 1, PA_UNMARK = 2, PA_MOVED = 3 };
/* UNMARK: the link came back in flight, the last mark was none. MOVED: the drone lies there and is heard, *mark has the better place: lat, lon, zone_* */

void pa_flight_init(pa_flight *f);
/* What a sample brings; mark: filled for PA_MARK */
int pa_flight_sample(pa_flight *f, const pa_sample *s, pa_mark *mark);
/* To be called a few times a second, also without samples */
int pa_flight_tick(pa_flight *f, int64_t ms, pa_mark *mark);
/* Where the drone is now. 0: not known (well enough) */
int pa_flight_pose(const pa_flight *f, int64_t ms, pa_pose *out);
/* Only how it is turned, its place is 0, 0, 0: known without a GPS as well */
int pa_flight_attitude(const pa_flight *f, int64_t ms, pa_pose *out);

pa_vec pa_from_geo(const pa_flight *f, int32_t lat, int32_t lon, double u);
void pa_to_geo(const pa_flight *f, pa_vec p, int32_t *lat, int32_t *lon);

/* Where something falls that loses its thrust at a height with a speed: its way over ground and the seconds */
void pa_fall(double height, double speed, double climb, double *way, double *secs);

#endif
