// SPDX-License-Identifier: AGPL-3.0-or-later
#include "scene.h"
#include "words.h"
#include "find.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define RAD (M_PI / 180)
#define NEAR 1.0                /* m: nothing closer to the camera is drawn */
#define BEAM_M 60.0             /* how high the column of light is */
#define BUDGET 2500000          /* pixels a picture may cost; then the rest of the trail is left out */

static double dot(pa_vec a, pa_vec b) { return a.e * b.e + a.n * b.n + a.u * b.u; }
static pa_vec mix(pa_vec a, double ka, pa_vec b, double kb) { return (pa_vec){ a.e * ka + b.e * kb, a.n * ka + b.n * kb, a.u * ka + b.u * kb }; }

void pa_camera_set(pa_camera *c, const pa_pose *p, const pa_look *l) {
    const double h = p->heading * RAD, t = p->pitch * RAD, r = p->roll * RAD, k = l->tilt * RAD;
    const pa_vec ahead = { sin(h) * cos(t), cos(h) * cos(t), sin(t) }, right = { cos(h), -sin(h), 0 }, up = { -sin(h) * sin(t), -cos(h) * sin(t), cos(t) };
    c->right = mix(right, cos(r), up, -sin(r));
    const pa_vec body_up = mix(up, cos(r), right, sin(r));
    c->ahead = mix(ahead, cos(k), body_up, sin(k));
    c->up = mix(body_up, cos(k), ahead, -sin(k));
    c->at = p->at;
    c->focal = (float)((l->four_three ? 720 : 960) / tan(110.4 / 2 * RAD));
}

#define WIDE_W 1392             /* 928 of 720 lines, over the panel's whole height */

void pa_camera_head(pa_camera *c, const pa_pose *head, int wide) {
    const pa_look level = { 0 };
    pa_camera_set(c, head, &level);
    c->focal = (float)(wide ? WIDE_W / 2 / tan(54.0 / 2 * RAD) : 960 / tan(39.0 / 2 * RAD));
}

static pa_vec see(const pa_camera *c, pa_vec p) {
    const pa_vec d = { p.e - c->at.e, p.n - c->at.n, p.u - c->at.u };
    return (pa_vec){ dot(d, c->right), dot(d, c->up), dot(d, c->ahead) };       /* e: right, n: up, u: depth */
}

static void onto(const pa_camera *c, pa_vec v, float *x, float *y) {
    *x = (float)(PA_W / 2 + c->focal * v.e / v.u); *y = (float)(PA_H / 2 - c->focal * v.n / v.u);
}

double pa_project(const pa_camera *c, pa_vec p, float *x, float *y) {
    const pa_vec v = see(c, p);
    if (v.u > 1e-3) onto(c, v, x, y);
    return v.u;
}

typedef struct { pa_vec v; float m, a; } pa_end;                /* in the camera's view; half width in m; opacity */

/* A line in space, cut off in front of the camera */
typedef void draw_fn(pa_canvas *, pa_bead, pa_bead, uint32_t, float);
static void space_with(draw_fn *draw, pa_canvas *c, const pa_camera *cam, pa_end a, pa_end b, float least, float most, uint32_t rgb, float dim) {
    if (a.v.u < NEAR && b.v.u < NEAR) return;
    if (a.v.u < NEAR || b.v.u < NEAR) {
        pa_end *cut = a.v.u < NEAR ? &a : &b, *keep = a.v.u < NEAR ? &b : &a;
        const double t = (NEAR - cut->v.u) / (keep->v.u - cut->v.u);
        cut->v = mix(cut->v, 1 - t, keep->v, t); cut->a = (float)(cut->a * (1 - t) + keep->a * t);
    }
    pa_bead p, q;
    onto(cam, a.v, &p.x, &p.y); onto(cam, b.v, &q.x, &q.y);
    /* far outside: a line through half the world tells nothing and costs much */
    if ((p.x < -4000 && q.x < -4000) || (p.x > 6000 && q.x > 6000) || (p.y < -4000 && q.y < -4000) || (p.y > 5000 && q.y > 5000)) return;
    p.r = fminf(fmaxf((float)(cam->focal * a.m / a.v.u), least), most); q.r = fminf(fmaxf((float)(cam->focal * b.m / b.v.u), least), most);
    p.a = a.a; q.a = b.a;
    draw(c, p, q, rgb, dim);
}
static void space_line(pa_canvas *c, const pa_camera *cam, pa_end a, pa_end b, float least, float most, uint32_t rgb, float dim) {
    space_with(pa_line, c, cam, a, b, least, most, rgb, dim);
}

static float ramp(double v, double low, double high) { return (float)fmin(fmax((v - low) / (high - low), 0), 1); }

/* The i-th newest dot, evened out over its neighbours: a GPS jitters by some 0.1 m from one position to the next, and close to the
 * camera that is a zigzag. Not across a gap. */
static pa_vec smooth(const pa_flight *f, int i) {
#define DOT(k) (&f->dot[(f->next - 1 - (k) + 2 * PA_TRAIL) % PA_TRAIL])
    const pa_dot *d = DOT(i);
    pa_vec sum = { d->e * 5, d->n * 5, d->u * 5 };
    for (int k = 1; k <= 4; k++) {                              /* as many on both sides, so that the ends stay where they are */
        if (i - k < 0 || i + k >= f->dots || DOT(i - k)->gap || DOT(i + k - 1)->gap) { k--; return mix(sum, 1.0 / (5 + k * (9 - k)), sum, 0); }
        const pa_dot *a = DOT(i - k), *b = DOT(i + k);
        const pa_vec w = { a->e + b->e, a->n + b->n, a->u + b->u };
        sum = mix(sum, 1, w, 5 - k);
    }
    return mix(sum, 1.0 / 25, sum, 0);
#undef DOT
}

static void draw_trail(pa_canvas *c, const pa_camera *cam, const pa_flight *f, int64_t ms, float calm, const pa_look *l) {
    const float now = (float)(ms - f->first_ms) / 100, life = (float)l->trail_s * 10;
    pa_end last = { 0 };
    float lx = 0, ly = 0;
    int have = 0;
    for (int i = 0; i < f->dots && c->lit < BUDGET; i++) {      /* from the newest back */
        const pa_dot *d = &f->dot[(f->next - 1 - i + 2 * PA_TRAIL) % PA_TRAIL];
        const float age = now - (float)d->ds;
        if (age > life) break;
        pa_end e = { see(cam, smooth(f, i)), 0.10f * l->size, 0 };
        const double far = sqrt(dot(e.v, e.v));
        /* nothing right at the camera, and the oldest third fades out */
        e.a = l->opacity * calm * ramp(far, 3, 12) * (1 - ramp(age, life * 0.66, life)) * (1 - 0.6f * ramp(far, 150, 600));
        float x = 0, y = 0;
        if (e.v.u >= NEAR) onto(cam, e.v, &x, &y);
        /* dots closer than 3 pixels to the last one drawn are left out, unless the line ends here */
        if (have && !d->gap && e.v.u >= NEAR && last.v.u >= NEAR && hypotf(x - lx, y - ly) < 3) continue;
        if (have) space_line(c, cam, last, e, 1.3f * l->size, 9 * l->size, l->trail_rgb, l->center_dim);
        last = e; lx = x; ly = y;
        have = !d->gap;
    }
}

static const char *kind_name(int kind) { return kind == PA_LINK_LOST ? "LINK LOST" : kind == PA_DISARMED ? "DISARMED" : kind == PA_SPOT ? "SPOT" : "CRASH"; }
const char *pa_kind_name(int kind) { return pa_t(kind_name(kind)); }

static const char *metres(double m, char *b, size_t n) {
    if (m < 995) snprintf(b, n, pa_t("%d m"), (int)(m + 0.5)); else snprintf(b, n, pa_t("%.1f km"), m / 1000);
    return b;
}

/* From the take-off point: what is still true when the video is gone */
static void from_home(const pa_flight *f, const pa_mark *m, double *way, int *deg) {
    const pa_vec p = pa_from_geo(f, m->lat, m->lon, 0), h = f->have_home ? f->home : (pa_vec){ 0, 0, 0 };
    const double e = p.e + m->zone_e - h.e, n = p.n + m->zone_n - h.n;
    *way = hypot(e, n); *deg = ((int)lrint(atan2(e, n) / RAD) + 360) % 360;
}

#define HERE_M 8.0
/* dim: how much of the column is left out in the middle of the screen, as pa_line's */
static void column(pa_canvas *c, const tgf_font *font, const pa_camera *cam, pa_vec foot, double zone_r, const char *name, int newest, float dim, const pa_look *l) {
    const double far = hypot(foot.e - cam->at.e, foot.n - cam->at.n);
    if (!newest && far > 2000) return;
    /* on foot (dim < 1) both GPS together err by some 4 m: from nearby the direction means nothing, so the column goes softly and words stay */
    const int foot_on = dim < 1;
    const float op = l->opacity * (newest ? 1 : 0.5f), near = foot_on ? ramp(far, HERE_M - 3, HERE_M + 5) : ramp(far, 1.5, 6);
    pa_end was = { see(cam, foot), 0.30f * l->size, op * near };
    for (int i = 1; i <= 12; i++) {
        const double h = BEAM_M * i / 12;
        const pa_end now = { see(cam, (pa_vec){ foot.e, foot.n, foot.u + h }), 0.30f * l->size, op * near * (1 - (float)i / 12) };
        space_with(pa_column, c, cam, was, now, 2.0f * l->size, (dim < 1 ? 13 : 26) * l->size, l->crash_rgb, dim);
        was = now;
    }
    /* the search zone on the ground; short thick lines are nearly all ends, so over Real View, where it is seen from the side, it is thin */
    const int parts = dim < 1 ? 24 : 48;
    for (int i = 0; i <= parts; i++) {
        const double a = 2 * M_PI * i / parts;
        const pa_end now = { see(cam, (pa_vec){ foot.e + zone_r * sin(a), foot.n + zone_r * cos(a), foot.u }), 0.08f * l->size, op * 0.7f };
        if (i) space_line(c, cam, was, now, 1.2f * l->size, (dim < 1 ? 2 : 7) * l->size, l->crash_rgb, dim);
        was = now;
    }
    if (!newest || l->quiet) return;
    char t[96], b[24];
    if (foot_on && far < HERE_M) {
        snprintf(t, sizeof t, pa_t("%s: within %d m, look around"), name, (int)HERE_M);
        pa_label(c, font, PA_W / 2, PA_H - 190, 0, t, l->crash_rgb, op);
        return;
    }
    snprintf(t, sizeof t, "%s %s", name, metres(far, b, sizeof b));
    const pa_vec v = see(cam, foot);
    const float mx = (float)(c->clip.x1 - c->clip.x0) / 2 - 150, my = PA_H / 2 - 110;
    float x = 0, y = 0;
    if (v.u > NEAR) onto(cam, v, &x, &y);
    x -= PA_W / 2; y -= PA_H / 2;
    if (v.u > NEAR && fabsf(x) < mx && fabsf(y) < my) {         /* in the picture: the text below its foot, never in the middle */
        y += 40;
        const float out = PA_CENTER_R + PA_CENTER_SOFT + 40;
        if (fabsf(x) < out && fabsf(y) < out) y = y < 0 && y > -out ? -out : out;
        pa_label(c, font, (int)x + PA_W / 2, (int)y + PA_H / 2, 0, t, l->crash_rgb, op);
    } else {                                                    /* outside: an arrow at the edge */
        float dx = (float)v.e, dy = (float)-v.n;
        const float len = hypotf(dx, dy);
        if (len < 1e-3f) { dx = 0; dy = 1; } else { dx /= len; dy /= len; }
        const float half = (float)canvas_text_width(font, t) / 2 + 12, high = (float)pa_label_height(font) / 2, clear = 14 + 30 * l->size;
        const float k = fminf(mx / fmaxf(fabsf(dx), 1e-3f), my / fmaxf(fabsf(dy), 1e-3f)), ax = PA_W / 2 + dx * k, ay = PA_H / 2 + dy * k;
        /* the text stands inside of the arrow, clear of it */
        const float in = fminf((half + clear) / fmaxf(fabsf(dx), 1e-3f), (high + clear) / fmaxf(fabsf(dy), 1e-3f));
        pa_arrow(c, ax + dx * 60, ay + dy * 60, atan2f(dy, dx), 30 * l->size, l->crash_rgb, op);
        pa_label(c, font, (int)(ax + dx * (60 - in)), (int)(ay + dy * (60 - in)), 0, t, l->crash_rgb, op);
    }
}

static void draw_mark(pa_canvas *c, const tgf_font *font, const pa_camera *cam, const pa_flight *f, const pa_mark *m, int newest, const pa_look *l) {
    pa_vec foot = pa_from_geo(f, m->lat, m->lon, 0);         /* the ground: as high as the take-off */
    foot.e += m->zone_e; foot.n += m->zone_n;
    column(c, font, cam, foot, m->zone_r, pa_kind_name(m->kind), newest, 1, l);        /* in flight nothing of it in the middle */
}

static pa_box cameras(const pa_look *l) { return l->wide ? (pa_box){ (PA_W - WIDE_W) / 2, 0, (PA_W + WIDE_W) / 2, PA_H } : (pa_box){ 0, 0, PA_W, PA_H }; }

int pa_beacon(pa_canvas *c, const tgf_font *font, const pa_pose *head, pa_vec foot, double zone_r, const char *name, const pa_look *l) {
    pa_camera cam;
    c->clip = cameras(l);
    pa_camera_head(&cam, head, l->wide);
    column(c, font, &cam, foot, zone_r, name, 1, l->center_dim, l);
    return c->lit > 0;
}

void pa_mark_text(const pa_mark *m, char *out, size_t n) {
    snprintf(out, n, "%s, %d m high, %d km/h", kind_name(m->kind), (int)lrintf(m->height), (int)lrintf(m->speed * 3.6f));
}

static pa_box picture(const pa_look *l) { return l->four_three ? (pa_box){ 240, 0, 1680, PA_H } : (pa_box){ 0, 0, PA_W, PA_H }; }

/* A line of text in the corner the pilot chose, n of them in all */
static void corner(pa_canvas *c, const tgf_font *font, int i, int n, const char *t, uint32_t rgb, const pa_look *l) {
    const int right = l->corner & 1, x = right ? c->clip.x1 - 90 : c->clip.x0 + 90, h = pa_label_height(font) + 6;
    pa_label(c, font, x, (l->corner & 2 ? PA_H - 120 - (n - 1) * h : 120) + i * h, right ? 1 : -1, t, rgb, l->opacity);
}

int pa_beacon_text(pa_canvas *c, const tgf_font *font, const pa_vec *way, const pa_mark *m, const pa_look *l) {
    char t[160], b[24];
    c->clip = cameras(l);
    if (way) snprintf(t, sizeof t, pa_t("%s %s to the %s"), pa_kind_name(m->kind), metres(hypot(way->e, way->n), b, sizeof b), pa_side(atan2(way->e, way->n) / RAD));
    else snprintf(t, sizeof t, pa_t("%s: no GPS in the goggles yet"), pa_kind_name(m->kind));
    corner(c, font, 0, 2, t, l->crash_rgb, l);
    corner(c, font, 1, 2, pa_t(way ? "Walk 15 m straight on, or Set North" : "Go outside and wait a minute"), 0xffffff, l);
    return c->lit > 0;
}

int pa_antenna_draw(pa_canvas *c, int side, float show, int rise, float lift, const pa_look *l) {
    c->clip = (pa_box){ 0, 0, PA_W, PA_H };
    if (side && show >= 0.02f) {
        const float op = show * l->opacity;
        pa_glow(c, side, (int)(170 * l->size), 300, op * 0.75f, l->ant_rgb);
        pa_arrow(c, side < 0 ? 44 : PA_W - 44, PA_H / 2, side < 0 ? (float)M_PI : 0, 34 * l->size, l->ant_rgb, op);
    }
    if (rise && lift >= 0.02f) {                /* at the very edge: the craft's name is below it, the battery above */
        const float op = lift * l->opacity;
        pa_glow(c, rise > 0 ? -2 : 2, (int)(110 * l->size), 300, op * 0.75f, l->ant_rgb);
        pa_arrow(c, PA_W / 2, rise > 0 ? 18 : PA_H - 18, (float)(rise > 0 ? -M_PI / 2 : M_PI / 2), 34 * l->size, l->ant_rgb, op);
    }
    return c->lit > 0;
}

/* DJI's bar: "Mbps" is 1562 to 1606 wide, its number begins at y 970; its warnings end at y 915 */
int pa_antenna_sign(pa_canvas *c, const tgf_font *font, int percent, const pa_look *l) {
    char t[16];
    if (percent < 0) return c->lit > 0;
    snprintf(t, sizeof t, "%d%%", percent);
    c->clip = (pa_box){ 0, 0, PA_W, PA_H };
    pa_sign(c, font, 1540, 943, 12, t, fminf(1, l->opacity + 0.3f));
    return c->lit > 0;
}

int pa_room(pa_canvas *c, const tgf_font *font, const pa_pose *pose, const char *missing, const pa_look *l) {
    c->clip = picture(l);
    if (!pose) {
        corner(c, font, 0, 2, pa_t("Room Test: turn on in Betaflight's OSD"), l->trail_rgb, l);
        corner(c, font, 1, 2, missing, 0xffffff, l);
        return c->lit > 0;
    }
    pa_pose p = *pose;
    p.at = (pa_vec){ 0, 0, 0 };                                 /* it stands still, all of it is far away */
    pa_camera cam;
    pa_camera_set(&cam, &p, l);
    const double far = 1000;
    pa_end was = { { 0, 0, 0 }, 0, l->opacity };
    for (int i = 0; i <= 120; i++) {
        const double a = 2 * M_PI * i / 120;
        const pa_end now = { see(&cam, (pa_vec){ far * sin(a), far * cos(a), 0 }), 0, l->opacity };
        if (i) space_line(c, &cam, was, now, 1.6f * l->size, 9, l->trail_rgb, l->center_dim);
        was = now;
    }
    for (int i = 0; i < 4; i++) {
        const double a = M_PI / 2 * i, e = far * sin(a), n = far * cos(a);
        for (int k = -4; k <= 4; k++) {                         /* 20 degrees up and down */
            const pa_end now = { see(&cam, (pa_vec){ e, n, far * tan(k * 5 * RAD) }), 0, l->opacity };
            if (k > -4) space_line(c, &cam, was, now, 1.6f * l->size, 9, l->trail_rgb, l->center_dim);
            was = now;
        }
        float x, y;
        static const char *const name[4] = { "N", "E", "S", "W" };
        const pa_vec v = see(&cam, (pa_vec){ e, n, far * tan(23 * RAD) });
        if (v.u < NEAR) continue;
        onto(&cam, v, &x, &y);
        if (x > c->clip.x0 + 40 && x < c->clip.x1 - 40 && y > 40 && y < PA_H - 40 && hypotf(x - PA_W / 2, y - PA_H / 2) > PA_CENTER_R + 60) pa_label(c, font, (int)x, (int)y, 0, pa_t(name[i]), l->trail_rgb, l->opacity);
    }
    char t[128];
    snprintf(t, sizeof t, pa_t("Room Test  pitch %d  roll %d  heading %03d"), (int)lrintf(p.pitch), (int)lrintf(p.roll), ((int)lrintf(p.heading) + 360) % 360);
    corner(c, font, 0, 1, t, l->trail_rgb, l);
    return c->lit > 0;
}

int pa_scene(pa_canvas *c, const tgf_font *font, const pa_flight *f, const pa_pose *pose, int64_t ms,
             const pa_mark *marks, int n, const pa_look *l) {
    c->clip = picture(l);
    if (pose) {
        pa_camera cam;
        pa_camera_set(&cam, pose, l);
        /* the OSD comes about 10 times a second: in a fast flip the lines would swim, so they fade */
        const float calm = 1 - ramp(pose->turn, 150, 350);
        if (l->crash_on) for (int i = n - 1; i >= 0; i--) draw_mark(c, font, &cam, f, &marks[i], i == 0, l);
        if (l->trail_on) draw_trail(c, &cam, f, ms, calm, l);
    } else if (l->crash_on && n && f->have_origin) {            /* no video: where to walk to */
        char t[2][160], b[2][24];
        double way;
        int deg;
        from_home(f, &marks[0], &way, &deg);
        snprintf(t[0], sizeof t[0], pa_t("%s %s, heading %03d from takeoff"), pa_kind_name(marks[0].kind), metres(way, b[0], sizeof b[0]), deg);
        snprintf(t[1], sizeof t[1], pa_t("Search zone %s around it"), metres(marks[0].zone_r, b[1], sizeof b[1]));
        for (int i = 0; i < 2; i++) corner(c, font, i, 2, t[i], i ? 0xffffff : l->crash_rgb, l);
    }
    return c->lit > 0;
}
