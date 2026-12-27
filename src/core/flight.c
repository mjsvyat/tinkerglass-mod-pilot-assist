// SPDX-License-Identifier: AGPL-3.0-or-later
#include "flight.h"

#include <math.h>
#include <string.h>

#define RAD (M_PI / 180)
#define M_PER_1E7 0.0111319491          /* metres in 1e-7 degrees of latitude (WGS-84's equator) */

#define LOST_MS 1500                    /* no OSD for so long in flight: the link is lost */
#define STALE_MS 1000                   /* older than this, a position is not drawn from */
#define BACK_MS 20000                   /* the link is back: so long is watched whether it flies */
#define BACK_M 10.0                     /* and it does when it goes that far */
#define JUMP_M 60.0                     /* so far off what is expected, plus 100 m/s: a glitch, unless it stays */
#define TRAIL_STEP 1.0                  /* m between dots, more when fast */
#define TERMINAL 16.0                   /* m/s: how fast a tumbling 5-inch falls. An assumption */
#define GPS_ERROR 5.0                   /* m */
#define LIES_M 8.0                      /* a drone that lies there does not get so far from its mean, one that is carried does */

static double wrap(double d) { return d - 360 * floor((d + 180) / 360); }

void pa_flight_init(pa_flight *f) { memset(f, 0, sizeof *f); f->armed = -1; }

pa_vec pa_from_geo(const pa_flight *f, int32_t lat, int32_t lon, double u) {
    double dlon = (double)lon - f->lon0;
    if (dlon > 1.8e9) dlon -= 3.6e9; else if (dlon < -1.8e9) dlon += 3.6e9;
    return (pa_vec){ dlon * M_PER_1E7 * f->cos_lat, ((double)lat - f->lat0) * M_PER_1E7, u };
}

void pa_to_geo(const pa_flight *f, pa_vec p, int32_t *lat, int32_t *lon) {
    *lat = (int32_t)lrint(f->lat0 + p.n / M_PER_1E7);
    *lon = (int32_t)lrint(f->lon0 + p.e / M_PER_1E7 / f->cos_lat);
}

void pa_fall(double height, double speed, double climb, double *way, double *secs) {
    const double g = 9.81, k = g / (TERMINAL * TERMINAL), dt = 0.02;
    double x = 0, h = height > 0 ? height : 0, vx = speed, vz = climb, t = 0;
    while (h > 0 && t < 60) {
        double v = hypot(vx, vz);
        vx -= k * v * vx * dt;
        vz -= (g + k * v * vz) * dt;
        x += vx * dt; h += vz * dt; t += dt;
    }
    *way = x; *secs = t;
}

static void make_mark(const pa_flight *f, int kind, pa_vec p, pa_vec v, pa_mark *m) {
    memset(m, 0, sizeof *m);
    m->kind = kind;
    pa_to_geo(f, p, &m->lat, &m->lon);
    m->height = (float)p.u;
    m->speed = (float)hypot(v.e, v.n);
    m->course = (float)fmod(atan2(v.e, v.n) / RAD + 360, 360);
    m->climb = (float)v.u;
    double way = 0, secs = 0, r = GPS_ERROR;
    if (kind != PA_IMPACT) {                    /* it was still in the air */
        pa_fall(m->height, m->speed, m->climb, &way, &secs);
        /* wind, a tumbling body and the ground's own height: a third of the way, a quarter of the height */
        r += 0.35 * way + 0.25 * (m->height > 0 ? m->height : 0);
        /* after a lost link it may have flown on: one second of failsafe */
        if (kind == PA_LINK_LOST) r += m->speed * 1.0;
    }
    const double e = m->speed > 0.5 ? v.e / m->speed : 0, n = m->speed > 0.5 ? v.n / m->speed : 0;
    m->zone_e = (float)(e * way); m->zone_n = (float)(n * way); m->zone_r = (float)r;
}

#define RUN 4.0f                        /* m/s */
static void trail(pa_flight *f, int64_t ms) {
    const pa_dot *last = f->dots ? &f->dot[(f->next + PA_TRAIL - 1) % PA_TRAIL] : NULL;
    if (last && !f->gap) {
        double step = TRAIL_STEP + 0.05 * hypot(f->v.e, f->v.n);
        if (sqrt(pow(f->p.e - last->e, 2) + pow(f->p.n - last->n, 2) + pow(f->p.u - last->u, 2)) < step) return;
    }
    f->dot[f->next] = (pa_dot){ (float)f->p.e, (float)f->p.n, (float)f->p.u, (int32_t)((ms - f->first_ms) / 100), (uint8_t)(!last || f->gap) };
    f->next = (f->next + 1) % PA_TRAIL;
    if (f->dots < PA_TRAIL) f->dots++;
    f->gap = 0;
}

static void position(pa_flight *f, const pa_sample *s) {
    if (!f->have_origin) {
        f->lat0 = s->lat; f->lon0 = s->lon; f->cos_lat = cos(s->lat * 1e-7 * RAD);
        f->have_origin = 1;
    }
    if (f->have_pos && s->lat == f->raw_lat && s->lon == f->raw_lon && s->ms - f->pos_ms < 250) return;   /* the GPS has nothing new yet */
    const pa_vec z = pa_from_geo(f, s->lat, s->lon, 0);
    const double dt = (s->ms - f->pos_ms) / 1000.0;
    f->raw_lat = s->lat; f->raw_lon = s->lon;
    if (!f->have_pos || dt > LOST_MS / 1000.0) {
        if (f->have_pos) f->gap = 1;
        f->p.e = z.e; f->p.n = z.n; f->v.e = f->v.n = 0;
        f->have_pos = 1; f->far_n = 0;
    } else if (dt > 0) {
        const double pe = f->p.e + f->v.e * dt, pn = f->p.n + f->v.n * dt, re = z.e - pe, rn = z.n - pn;
        if (hypot(re, rn) > JUMP_M + 100 * dt && ++f->far_n < 5) return;
        if (f->far_n >= 5) { f->p.e = z.e; f->p.n = z.n; f->v.e = f->v.n = 0; f->gap = 1; }
        else {
            /* alpha-beta, for a step of 0.1 s; a longer step trusts the new position more */
            const double a = 1 - pow(0.45, dt / 0.1), b = a * a / (2 - a);
            f->p.e = pe + a * re; f->p.n = pn + a * rn;
            f->v.e += b * re / dt; f->v.n += b * rn / dt;
        }
        f->far_n = 0;
    }
    f->pos_ms = s->ms;
}

static void altitude(pa_flight *f, const pa_sample *s) {
    const double dt = (s->ms - f->alt_ms) / 1000.0;
    if (f->have_alt && s->alt == f->raw_alt && dt < 0.45) return;
    f->raw_alt = s->alt;
    /* on the ground and not armed yet it is the height over the sea, and it wanders by 20 m: that is no height at all */
    if (!f->airborne && !f->fallen && !f->lost && (s->has & PA_SPEED ? s->speed : f->speed) < 3) {
        if (s->armed == 1 || fabsf(s->alt) < 15) { if (f->ground != 0) f->have_alt = 0; f->ground = 0; }
        else if (!f->have_alt || f->ground != 0 || fabs(s->alt - f->p.u) > 100) { f->ground = s->alt; f->have_alt = 0; }
    }
    const double up = s->alt - f->ground;
    /* in flight a jump has to last: disarming can bring the height over the sea back */
    if (f->airborne && f->have_alt && dt <= 3 && fabs(up - f->p.u) > 100 && ++f->high_n < 5) return;
    f->high_n = 0;
    /* arming sets Betaflight's altitude to zero: no climb, a new start */
    if (!f->have_alt || dt > 3 || fabs(up - (f->p.u + f->v.u * dt)) > 15 + 20 * dt) { f->p.u = up; f->v.u = 0; f->have_alt = 1; }
    else if (dt > 0) {
        const double a = 1 - pow(0.75, dt / 0.1), b = a * a / (2 - a), r = up - (f->p.u + f->v.u * dt);
        f->p.u += f->v.u * dt + a * r;
        f->v.u += b * r / dt;
    }
    f->alt_ms = s->ms;
}

static void attitude(pa_flight *f, const pa_sample *s) {
    const float dt = (float)(s->ms - f->att_ms) / 1000;
    if (f->have_att && dt > 0 && dt < 0.5f) {
        const float dh = (float)wrap(s->heading - f->heading), dr = (float)wrap(s->roll - f->roll), dp = s->pitch - f->pitch;
        const float k = 1 - powf(0.4f, dt / 0.08f);         /* a single step of one degree is mostly rounding */
        f->d_heading += k * (dh / dt - f->d_heading);
        f->d_pitch += k * (dp / dt - f->d_pitch);
        f->d_roll += k * (dr / dt - f->d_roll);
        f->heading = (float)fmod(f->heading + (fabsf(dh) <= 1.01f ? 0.4f : 0.9f) * dh + 360, 360);
    } else {
        f->heading = s->heading;
        f->d_heading = f->d_pitch = f->d_roll = 0;
    }
    f->pitch = s->pitch; f->roll = s->roll;
    f->have_att = 1; f->att_ms = s->ms;
}

/* The fastest it was within the last ms */
static float recent_speed(const pa_flight *f, int64_t now, int ms) {
    float top = 0;
    for (int i = 0; i < 16; i++) if (f->fast_ms[i] && now - f->fast_ms[i] <= ms && f->fast[i] > top) top = f->fast[i];
    return top;
}

/* Betaflight counts the altitude from where it was armed */
static double height(const pa_flight *f) { return f->have_alt ? f->p.u : 0; }

/* A hard stop, and what speaks for an impact after it */
static int impact(pa_flight *f, const pa_sample *s) {
    if (!f->hit) {
        if (recent_speed(f, s->ms, 1200) - f->speed > 5 && f->speed < 1.5f) {
            f->hit = 1; f->hit_ms = s->ms; f->tilt_ms = 0; f->hit_p = f->p; f->hit_v = f->v; f->hit_settled = NAN;
        }
        return 0;
    }
    const int64_t since = s->ms - f->hit_ms;
    if (since < 4000) { f->hit_p.u = fmin(f->hit_p.u, f->p.u); f->hit_p.e = f->p.e; f->hit_p.n = f->p.n; }
    else if (isnan(f->hit_settled)) f->hit_settled = f->p.u;
    else if (fabs(f->p.u - f->hit_settled) > 1.5) f->hit = 0;           /* it climbs or comes down: it flies */
    if ((f->speed > 3 && since > 500) || since > 30000) f->hit = 0;
    const int tilted = (s->has & PA_ROLL) && (s->has & PA_PITCH) && (fabsf(s->roll) > 60 || fabsf(s->pitch) > 60);
    if (!f->hit || !tilted || f->speed > 1.5f) f->tilt_ms = 0;
    else if (!f->tilt_ms) f->tilt_ms = s->ms;
    return f->hit && f->tilt_ms && s->ms - f->tilt_ms > 1500;           /* it lies on its side and does not move */
}

/* The marker's drone lies still and is heard: 5, 15, 45... seconds of its GPS are the better place */
static int lies(pa_flight *f, const pa_sample *s, pa_mark *mark) {
    if (f->lie != 1 || !(s->has & PA_POS) || s->fix_lost) return PA_NOTHING;
    const double off = f->lie_n ? hypot(f->p.e - f->lie_p.e, f->p.n - f->lie_p.n) : 0;
    if (f->airborne || (f->lie_n >= 20 && (off > LIES_M || f->speed > 3))) { f->lie = 2; return PA_NOTHING; }
    if (f->speed > 1) { if (!f->lie_told) f->lie_n = 0; return PA_NOTHING; }     /* it still tumbles */
    if (f->lie_n && s->ms - f->lie_at < 200) return PA_NOTHING;
    if (!f->lie_n) { f->lie_ms = s->ms; f->lie_told = 0; f->lie_p = (pa_vec){ 0, 0, 0 }; }
    f->lie_at = s->ms; f->lie_n++;
    f->lie_p.e += (f->p.e - f->lie_p.e) / f->lie_n; f->lie_p.n += (f->p.n - f->lie_p.n) / f->lie_n;
    static const int after[5] = { 5000, 15000, 45000, 120000, 300000 };
    if (f->lie_told >= 5 || s->ms - f->lie_ms < after[f->lie_told] || f->lie_n < 20) return PA_NOTHING;
    f->lie_told++;
    memset(mark, 0, sizeof *mark);
    pa_to_geo(f, f->lie_p, &mark->lat, &mark->lon);
    mark->zone_r = GPS_ERROR;
    return PA_MOVED;
}

int pa_flight_sample(pa_flight *f, const pa_sample *s, pa_mark *mark) {
    int event = PA_NOTHING;
    if (!f->first_ms) f->first_ms = s->ms;
    const int came_back = f->lost;
    if (f->seen_ms && s->ms - f->seen_ms > LOST_MS) f->gap = 1;
    f->seen_ms = s->ms;
    f->lost = 0;
    if (came_back) { f->airborne = 0; f->hit = 0; f->moving_ms = 0; f->back_ms = s->ms; }      /* it has to show anew that it flies */
    if (s->armed == 1) f->fallen = f->doubt = 0;                /* a new flight */
    if (s->armed == 0 || s->ms - f->back_ms > BACK_MS) f->doubt = 0;
    if ((s->has & PA_POS) && !s->fix_lost) position(f, s);
    if (s->has & PA_ALT) altitude(f, s);
    if ((s->has & (PA_PITCH | PA_ROLL | PA_HEADING)) == (PA_PITCH | PA_ROLL | PA_HEADING)) attitude(f, s);
    f->speed = s->has & PA_SPEED ? s->speed : (float)hypot(f->v.e, f->v.n);
    f->fast[f->fast_at] = f->speed; f->fast_ms[f->fast_at] = s->ms; f->fast_at = (f->fast_at + 1) % 16;
    if (!f->have_pos) return event;

    const double h = height(f);
    if (s->armed == 0) {
        if (f->airborne) {
            if (f->hit) { make_mark(f, PA_IMPACT, f->hit_p, f->hit_v, mark); event = PA_MARK; }
            else if (h > 3 || recent_speed(f, s->ms, 1500) > 4) { make_mark(f, PA_DISARMED, f->p, f->v, mark); event = PA_MARK; }
        }
        f->airborne = 0; f->hit = 0; f->moving_ms = 0;
    } else if (!f->airborne) {
        if ((h > 2 && (f->speed > 1 || f->v.u > 0.4)) || f->speed > 3) {
            if (!f->moving_ms) f->moving_ms = s->ms;
            if (s->ms - f->moving_ms >= 500) { f->airborne = 1; f->still_ms = 0; f->hit = 0; }
        } else f->moving_ms = 0;
    } else {
        if (impact(f, s)) { make_mark(f, PA_IMPACT, f->hit_p, f->hit_v, mark); event = PA_MARK; f->airborne = 0; f->hit = 0; f->moving_ms = 0; }
        else if (h < 1.5 && f->speed < 1 && !f->hit) {
            if (!f->still_ms) f->still_ms = s->ms;
            if (s->ms - f->still_ms >= 3000) { f->airborne = 0; f->moving_ms = 0; }     /* landed */
        } else f->still_ms = 0;
    }
    if (s->armed >= 0) f->armed = s->armed;
    if (!f->airborne && !f->moving_ms && !event && !f->fallen && f->speed < 1 && (!f->have_home || s->armed == 0 || fabs(h) < 1.5)) {
        f->home = (pa_vec){ f->p.e, f->p.n, 0 }; f->have_home = 1;
    }
    if (event == PA_MARK) { f->fallen = 1; f->mark_p = f->p; f->doubt = 0; f->lie = 1; f->lie_n = f->lie_told = 0; }
    if (s->armed == 1) f->lie = 0;
    if (f->doubt == 1 && s->ms - f->back_ms >= 1000) { f->doubt = 2; f->back_p = f->p; }
    /* a drone that hangs in a tree is high up as well: only one that goes somewhere takes its marker back */
    if (f->doubt == 2 && f->airborne && f->speed > 3 && hypot(f->p.e - f->back_p.e, f->p.n - f->back_p.n) > BACK_M) {
        event = PA_UNMARK; f->doubt = f->fallen = 0;
    }
    if (!f->airborne) f->went = 0; else if (f->speed > RUN) f->went = 1;
    if (f->airborne && f->went) trail(f, s->ms); else f->gap = 1;
    return event ? event : lies(f, s, mark);
}

int pa_flight_tick(pa_flight *f, int64_t ms, pa_mark *mark) {
    if (f->lost || !f->seen_ms || ms - f->seen_ms < LOST_MS || !f->airborne || !f->have_pos) return PA_NOTHING;
    f->lost = 1;
    /* it hangs where its marker stands, and the link came back for a while: one marker is enough */
    if (f->fallen && !f->hit && hypot(f->p.e - f->mark_p.e, f->p.n - f->mark_p.n) < 5) { f->airborne = 0; f->lost = 0; return PA_NOTHING; }
    if (f->hit) make_mark(f, PA_IMPACT, f->hit_p, f->hit_v, mark);
    else if (height(f) > 2 || recent_speed(f, f->seen_ms, 1500) > 2) make_mark(f, PA_LINK_LOST, f->p, f->v, mark);
    else { f->airborne = 0; f->lost = 0; return PA_NOTHING; }           /* landed and switched off */
    f->fallen = 1; f->mark_p = f->p; f->doubt = mark->kind == PA_LINK_LOST;
    f->lie = 1; f->lie_n = f->lie_told = 0;
    return PA_MARK;
}

int pa_flight_attitude(const pa_flight *f, int64_t ms, pa_pose *out) {
    if (!f->have_att || ms - f->att_ms > 500) return 0;
    const float ta = fminf((float)(ms - f->att_ms) / 1000, 0.1f);
    out->at = (pa_vec){ 0, 0, 0 };
    out->heading = f->heading + f->d_heading * ta;
    out->pitch = f->pitch + f->d_pitch * ta;
    out->roll = f->roll + f->d_roll * ta;
    out->turn = fmaxf(fabsf(f->d_heading), fmaxf(fabsf(f->d_pitch), fabsf(f->d_roll)));
    return 1;
}

int pa_flight_pose(const pa_flight *f, int64_t ms, pa_pose *out) {
    if (!f->have_pos || !f->have_alt || ms - f->pos_ms > STALE_MS || ms - f->alt_ms > 3000 || !pa_flight_attitude(f, ms, out)) return 0;
    const double tp = fmin((ms - f->pos_ms) / 1000.0, 0.4), tu = fmin((ms - f->alt_ms) / 1000.0, 0.7);
    out->at = (pa_vec){ f->p.e + f->v.e * tp, f->p.n + f->v.n * tp, f->p.u + f->v.u * tu };
    return 1;
}
