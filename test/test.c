#include "../src/core/antenna.h"
#include "../src/core/level.h"
#include "../src/core/plan.h"
/* test.c - the calculations against made-up flights. SPDX-License-Identifier: AGPL-3.0-or-later */
#include "sim.h"
#include "../src/core/scene.h"
#include "../src/core/find.h"

static int bad, checks;
#define CHECK(ok, ...) do { checks++; int ok_ = (ok); printf("%s ", ok_ ? "  ok  " : " FAIL "); printf(__VA_ARGS__); puts(""); bad += !ok_; } while (0)

static pa_flight F;
static sim_link L;
static pa_mark M[8];
static int n_marks, n_unmarks;
static const int64_t T0 = 1000000;

static void event(int e, const pa_mark *m) {
    if (e == PA_MARK) { if (n_marks < 8) M[n_marks] = *m; n_marks++; }
    if (e == PA_UNMARK) n_unmarks++;
}
static void begin(double noise) { pa_flight_init(&F); sim_open(&L, noise); n_marks = n_unmarks = 0; }
/* a step of 0.02 s; the OSD comes every 80 ms */
static void step(double t, const truth *w, int link) {
    const int64_t ms = T0 + (int64_t)lrint(t * 1000);
    pa_mark m;
    if (link && lrint(t * 50) % 4 == 0) { pa_sample s; if (sim_picture(&L, ms, w, &s)) event(pa_flight_sample(&F, &s, &m), &m); }
    event(pa_flight_tick(&F, ms, &m), &m);
}
static pa_vec mark_at(const pa_mark *m) {
    pa_vec o = { (F.lon0 * 1e-7 - LON0) * 111319.491 * cos(LAT0 * DEG), (F.lat0 * 1e-7 - LAT0) * 111319.491, 0 }, p = pa_from_geo(&F, m->lat, m->lon, 0);
    return (pa_vec){ p.e + o.e, p.n + o.n, m->height };
}

static void reading(void) {
    puts("\nReading the OSD");
    pa_osd o; pa_osd_init(&o);
    pa_sample s;
    const uint8_t draw = 4;
#define PUT(r, c, a, t) do { uint8_t d[80] = { 3, r, c, a }; memcpy(d + 4, t, sizeof t - 1); pa_osd_feed(&o, d, sizeof t + 3, 5, &s); } while (0)
    PUT(1, 1, 0, "\x89-33.8567844"); PUT(1, 20, 0, "\x98" "151.2152967"); PUT(2, 1, 0, "\x7f-1.5\x0c"); PUT(3, 1, 0, "\x70 60\x9d");
    PUT(4, 1, 0, "\x6f" "007"); PUT(5, 1, 0, "\x15-12.5"); PUT(6, 1, 0, "\x14-170.3"); PUT(7, 1, 0, "\x1e\x1f 9");
    CHECK(pa_osd_feed(&o, &draw, 1, 5, &s) == 1, "a finished picture gives a sample");
    CHECK(s.lat == -338567844 && s.lon == 1512152967, "southern latitude, eastern longitude: %d %d", s.lat, s.lon);
    CHECK(fabsf(s.alt + 1.5f) < 1e-3 && fabsf(s.speed - 26.8224f) < 1e-3 && s.heading == 7, "altitude %.1f m, 60 mph = %.2f m/s, heading %.0f", s.alt, s.speed, s.heading);
    CHECK(s.pitch == 12.5f && fabsf(s.roll + 170.3f) < 1e-3 && s.sats == 9 && s.armed == -1, "pitch %.1f nose up, roll %.1f, %d satellites", s.pitch, s.roll, s.sats);
    PUT(1, 1, 0x40, "\x89-33.8567844"); PUT(9, 1, 0, "DISARMED"); PUT(2, 1, 0, "\x7f 100\x0f");
    pa_osd_feed(&o, &draw, 1, 6, &s);
    CHECK(s.fix_lost && s.armed == 0 && fabsf(s.alt - 30.48f) < 1e-3, "blinking coordinates: no fix; DISARMED is not ARMED; 100 ft = %.2f m", s.alt);
    uint8_t junk[64];
    for (int i = 0; i < 200000; i++) { int n = 1 + (int)(rnd() * 63); for (int k = 0; k < n; k++) junk[k] = (uint8_t)(rnd() * 256); junk[0] %= 6; pa_osd_feed(&o, junk, (size_t)n, i, &s); }
    CHECK(1, "200000 random messages: no crash");
}

static void following(double noise) {
    printf("\nFollowing two laps, noise x%.0f\n", noise);
    begin(noise);
    truth w;
    double sum = 0, worst = 0, sum_h = 0, sum_u = 0, off = 0, off_worst = 0;
    int n = 0, n_off = 0;
    static float px_off[200000];
    pa_look look = { .tilt = 25 };
    for (int i = 0; i < 50 * 70; i++) {
        const double t = i * 0.02;
        circuit(t, &w); step(t, &w, 1);
        pa_pose p;
        if (t < 12 || !pa_flight_pose(&F, T0 + (int64_t)lrint(t * 1000), &p)) continue;
        const pa_vec o = { (F.lon0 * 1e-7 - LON0) * 111319.491 * cos(LAT0 * DEG), (F.lat0 * 1e-7 - LAT0) * 111319.491, 0 };
        const pa_pose q = { { w.p.e - o.e, w.p.n - o.n, w.p.u }, (float)w.heading, (float)w.pitch, (float)w.roll, 0 };
        const double d = hypot(p.at.e - q.at.e, p.at.n - q.at.n);
        double h = fabs(fmod(p.heading - q.heading + 540, 360) - 180);
        sum += d * d; worst = fmax(worst, d); sum_h += h * h; sum_u += pow(p.at.u - q.at.u, 2); n++;
        /* how far beside its place a point 40 m ahead is drawn */
        pa_camera a, b;
        pa_camera_set(&a, &p, &look); pa_camera_set(&b, &q, &look);
        const pa_vec x = { q.at.e + b.ahead.e * 40, q.at.n + b.ahead.n * 40, q.at.u + b.ahead.u * 40 };
        float x0, y0, x1, y1;
        if (pa_project(&a, x, &x0, &y0) > 0 && pa_project(&b, x, &x1, &y1) > 0) { const float k = hypotf(x0 - x1, y0 - y1); px_off[n_off++] = k; off += k; off_worst = fmax(off_worst, k); }
    }
    CHECK(sqrt(sum / n) < (noise ? 1.5 : 0.5), "position: %.2f m off (rms), %.2f at worst", sqrt(sum / n), worst);
    CHECK(sqrt(sum_h / n) < 2, "heading: %.2f degrees off (rms), height %.2f m", sqrt(sum_h / n), sqrt(sum_u / n));
    CHECK(off / n_off < 60, "a point 40 m ahead: %.0f pixels beside its place on average, %.0f at worst (of 1920)", off / n_off, off_worst);
    CHECK(n_marks == 0, "no crash marker in a normal flight (%d)", n_marks);
    CHECK(F.dots > 300, "%d trail dots", F.dots);
}

/* flies the circuit to t = 30, then what goes on does */
typedef void after(double t, const truth *start, truth *w, int *link);
static void crash(const char *name, after *go, double secs, int kind, double reach) {
    printf("\n%s\n", name);
    begin(1);
    truth w = { 0 }, s = { 0 };
    int link = 1;
    for (int i = 0; i < 1500; i++) { circuit(i * 0.02, &w); step(i * 0.02, &w, 1); }
    s = w;
    for (int i = 0; i < secs * 50; i++) { go(i * 0.02, &s, &w, &link); step(30 + i * 0.02, &w, link); }
    if (!kind) { CHECK(n_marks == n_unmarks, "no marker stays (%d set, %d taken back)", n_marks, n_unmarks); return; }
    CHECK(n_marks == 1 && M[0].kind == kind, "one marker of kind %d (%d, kind %d)", kind, n_marks, M[0].kind);
    if (!n_marks) return;
    const pa_vec at = mark_at(&M[0]);
    const double last = hypot(at.e - s.p.e, at.n - s.p.n), real = hypot(at.e + M[0].zone_e - w.p.e, at.n + M[0].zone_n - w.p.n);
    CHECK(last < reach, "the last point is %.1f m from the true one", last);
    if (kind != PA_IMPACT) CHECK(fabs(M[0].height - s.p.u) < 1.5, "its height is %.1f m, the true one %.1f", M[0].height, s.p.u);
    CHECK(real < M[0].zone_r, "it lies %.1f m from the middle of the zone, radius %.1f m (%.1f m/s, course %.0f; true %.1f m/s, %.0f)", real, M[0].zone_r, M[0].speed, M[0].course, hypot(s.v.e, s.v.n), s.heading);
}

/* falls without thrust, with another drag than the mod assumes, and stays where it hits the ground */
static double g_terminal = 16;
static void fall(double t, const truth *s, truth *w) {
    static double done; static pa_vec p, v;
    if (t == 0) { p = s->p; v = s->v; done = 0; }
    for (; done < t && p.u > 0; done += 0.002) {
        const double k = 9.81 / (g_terminal * g_terminal), a = sqrt(v.e * v.e + v.n * v.n + v.u * v.u);
        v.e -= k * a * v.e * 0.002; v.n -= k * a * v.n * 0.002; v.u -= (9.81 + k * a * v.u) * 0.002;
        p.e += v.e * 0.002; p.n += v.n * 0.002; p.u += v.u * 0.002;
    }
    if (p.u <= 0) { p.u = 0; v = (pa_vec){ 0, 0, 0 }; }
    w->p = p; w->v = v; w->text = 0;
    w->roll = p.u > 0 ? fmod(t * 200 + 180, 360) - 180 : 130; w->pitch = 10;
}
static void go_link(double t, const truth *s, truth *w, int *link) { fall(t, s, w); *link = 0; }
static void go_disarm(double t, const truth *s, truth *w, int *link) { fall(t, s, w); w->text = 2; *link = 1; }
static void tree(double t, const truth *s, truth *w, double lies) {
    w->p = s->p; w->v = (pa_vec){ 0, 0, 0 }; w->text = 0; w->heading = s->heading;
    const double f = fmax(0, t - 0.3);
    w->p.u = fmax(0, s->p.u - 4.9 * f * f);
    w->roll = lies; w->pitch = 5;
}
static void go_tree_side(double t, const truth *s, truth *w, int *link) { tree(t, s, w, 110); *link = 1; }
static void go_tree_flat(double t, const truth *s, truth *w, int *link) { tree(t, s, w, 8); if (t > 9) w->text = 2; *link = 1; }
static void go_tree_dead(double t, const truth *s, truth *w, int *link) { tree(t, s, w, 8); *link = t < 5; }
static void land(double t, const truth *s, truth *w) {           /* brakes in 2 s, comes down in 6, stands */
    const double b = fmin(t, 2), way = b - b * b / 4;
    w->p = (pa_vec){ s->p.e + s->v.e * way, s->p.n + s->v.n * way, s->p.u * (t < 2 ? 1 : t < 8 ? (8 - t) / 6 : 0) };
    w->v = (pa_vec){ s->v.e * (1 - b / 2), s->v.n * (1 - b / 2), 0 }; w->roll = 0; w->pitch = t < 2 ? 25 : 0; w->text = 0;
}
static void go_land(double t, const truth *s, truth *w, int *link) { land(t, s, w); if (t > 9) w->text = 2; *link = 1; }
static void go_land_unplug(double t, const truth *s, truth *w, int *link) { land(t, s, w); *link = t < 9; }
static void go_brake(double t, const truth *s, truth *w, int *link) {      /* stops within 0.6 s, hovers for 6 s, lands, disarms */
    const double b = fmin(t, 0.6), way = b - b * b / 1.2;
    w->p = (pa_vec){ s->p.e + s->v.e * way, s->p.n + s->v.n * way, s->p.u * (t < 6.6 ? 1 : t < 14 ? (14 - t) / 7.4 : 0) };
    w->v = (pa_vec){ s->v.e * (1 - b / 0.6), s->v.n * (1 - b / 0.6), 0 }; w->roll = 0; w->pitch = t < 0.6 ? 50 : 0; w->text = t > 16 ? 2 : 0; *link = 1;
}
static void go_gap(double t, const truth *s, truth *w, int *link) { (void)s; circuit(30 + t, w); *link = t > 4; }

/* the link comes back for a while from where it lies: on the ground, or 8 m up in a tree */
static void go_back(double t, const truth *s, truth *w, int *link) { fall(t, s, w); *link = t > 7 && t < 20; }
static void go_tree_back(double t, const truth *s, truth *w, int *link) { tree(t, s, w, 40); w->p.u = fmax(8, w->p.u); *link = t > 3 && t < 20; }

/* As on 27.12.2026: not armed, so the altitude is the one over the sea and wanders; carried about, then switched off */
static void go_carry(double t, truth *w) { memset(w, 0, sizeof *w); w->p.u = 315 + 12 * sin(t * 0.7); w->v.e = t > 5 && t < 25 ? 1.2 : 0; w->p.e = t < 5 ? 0 : t < 25 ? 1.2 * (t - 5) : 24; w->text = 0; }

static void ground(void) {
    puts("\nNot armed, and lying there");
    truth w;
    pa_mark m;
    begin(1);
    double high = 0;
    for (double t = 0; t < 30; t += 0.02) { go_carry(t, &w); step(t, &w, 1); high = fmax(high, fabs(F.p.u)); }
    for (double t = 30; t < 35; t += 0.02) step(t, &w, 0);
    CHECK(!n_marks && !F.airborne && !F.dots, "carried at 1.2 m/s with 315 m over the sea in the OSD, then switched off: no marker, no trail (height %.0f)", high);
    begin(1);
    int flew = 0;
    for (double t = 0; t < 40; t += 0.02) {     /* carried in the hands, and the GPS says it climbs and sinks */
        memset(&w, 0, sizeof w);
        w.p.u = t < 5 ? 0 : 4 + 4 * sin(t); w.v.e = t < 5 ? 0 : 1.6; w.p.e = t < 5 ? 0 : 1.6 * (t - 5);
        step(t, &w, 1); flew |= F.airborne;
    }
    CHECK(flew && !F.dots, "carried with a height that wanders: it looks like a flight, but leaves no line");
    begin(1);
    for (double t = 0; t < 20; t += 0.02) {     /* armed: the altitude goes to zero; it takes off */
        memset(&w, 0, sizeof w);
        w.p.u = t < 5 ? 315 : t < 8 ? 0 : 3 * (t - 8); w.v.u = t < 8 ? 0 : 3; w.v.e = t < 8 ? 0 : 6; w.p.e = t < 8 ? 0 : 6 * (t - 8);
        step(t, &w, 1);
    }
    CHECK(F.airborne && fabs(F.p.u - 36) < 3, "armed and off: %.0f m high, 36 are right", F.p.u);

    /* a drone that lies there, its GPS wanders by some metres and is heard for two minutes */
    pa_sample s = { .ms = 1000, .has = PA_POS | PA_ALT | PA_SPEED | PA_PITCH | PA_ROLL | PA_HEADING, .armed = -1, .speed = 8, .alt = 30 };
    pa_flight f;
    pa_flight_init(&f);
    unsigned seed = 77;
    double je = 0, jn = 0, first = -1, last = 0;
    int moved = 0, marked = 0;
    for (int i = 0; i < 1500; i++, s.ms += 100) {
        const double e = i < 60 ? i * 0.8 : 48;
        seed = seed * 1103515245u + 12345u; je = 0.985 * je + ((seed >> 16 & 1023) / 511.5 - 1) * 0.75;
        seed = seed * 1103515245u + 12345u; jn = 0.985 * jn + ((seed >> 16 & 1023) / 511.5 - 1) * 0.75;
        s.lat = 511280000 + (int32_t)(jn / 0.0111319); s.lon = 714300000 + (int32_t)((e + je) / 0.0111319 / cos(51.128 * DEG));
        s.speed = i < 60 ? 8 : 0; s.alt = i < 60 ? 30 : 0; s.armed = i == 62 ? 0 : -1;
        const int ev = pa_flight_sample(&f, &s, &m);
        const pa_vec off = pa_geo_way(511280000, 714300000, m.lat, m.lon);
        if (ev == PA_MARK) { marked++; first = hypot(off.e - 48, off.n); }
        if (ev == PA_MOVED) { moved++; last = hypot(off.e - 48, off.n); }
    }
    CHECK(marked == 1 && moved == 4 && last < 3, "the marker moves to where it lies: %.1f m off at first, %.1f m after two minutes", first, last);
    for (int i = 0; i < 600; i++, s.ms += 100) { s.lon += 170; s.speed = 1.2f; if (pa_flight_sample(&f, &s, &m) == PA_MOVED) moved = 99; }
    for (int i = 0; i < 4000; i++, s.ms += 100) { s.speed = 0; if (pa_flight_sample(&f, &s, &m) == PA_MOVED) moved = 99; }
    CHECK(moved == 4, "carried home: the marker stays where it fell");
}

static void view(void) {
    puts("\nThe camera");
    pa_look l = { .tilt = 0 };
    pa_camera c;
    float x, y;
    pa_pose p = { { 0, 0, 10 }, 90, 0, 0, 0 };                  /* looks east */
    pa_camera_set(&c, &p, &l);
    pa_project(&c, (pa_vec){ 100, 0, 10 }, &x, &y); CHECK(fabsf(x - 960) < 0.01f && fabsf(y - 540) < 0.01f, "straight ahead is the middle");
    pa_project(&c, (pa_vec){ 100, -100 * tan(55.2 * DEG), 10 }, &x, &y); CHECK(fabsf(x - 1920) < 0.5f, "55.2 degrees to the right (south) is the right edge: %.1f", x);
    pa_project(&c, (pa_vec){ 100, 0, 10 + 100 * tan(39 * DEG) }, &x, &y); CHECK(fabsf(y) < 1.5f, "39 degrees up is the top edge: %.1f", y);
    CHECK(pa_project(&c, (pa_vec){ -5, 0, 10 }, &x, &y) < 0, "behind the camera is behind");
    p.roll = 90; pa_camera_set(&c, &p, &l);                     /* the right side down: up in the world is left in the picture */
    pa_project(&c, (pa_vec){ 100, 0, 20 }, &x, &y); CHECK(x < 900 && fabsf(y - 540) < 0.01f, "rolled right by 90: the sky is on the left");
    p.roll = 0; p.pitch = -25; l.tilt = 25; pa_camera_set(&c, &p, &l);
    pa_project(&c, (pa_vec){ 100, 0, 10 }, &x, &y); CHECK(fabsf(y - 540) < 0.01f, "25 nose down with the camera 25 up looks level");
}

static uint32_t PX[PA_W * PA_H];
static pa_canvas C = { .px = PX };

static void center(void) {
    puts("\nThe middle of the screen");
    const pa_box all = { 0, 0, PA_W, PA_H };
    C.clip = all;
    pa_line(&C, (pa_bead){ 100, 540, 8, 1 }, (pa_bead){ 1800, 540, 8, 1 }, 0xff0000, 1);
    int lit = 0;
    for (int y = 0; y < PA_H; y++) for (int x = 0; x < PA_W; x++) if (hypot(x - 960, y - 540) < PA_CENTER_R - 1 && PX[y * PA_W + x] >> 24) lit++;
    CHECK(!lit && PX[540 * PA_W + 300] >> 24 == 255, "a crash marker leaves the middle free (%d pixels)", lit);
    pa_wipe(&C);
    pa_line(&C, (pa_bead){ 100, 540, 8, 1 }, (pa_bead){ 1800, 540, 8, 1 }, 0x00ffff, 0.6f);
    CHECK(abs((int)(PX[540 * PA_W + 960] >> 24) - 102) < 3, "the trail there with Center Dim 60 %%: %d of 255", PX[540 * PA_W + 960] >> 24);
    pa_wipe(&C);
    lit = 0;
    for (int i = 0; i < PA_W * PA_H; i++) lit += PX[i] != 0;
    CHECK(!lit, "wiping leaves nothing");
    for (int i = 0; i < 20000; i++) pa_line(&C, (pa_bead){ (float)(rnd() * 9000 - 4000), (float)(rnd() * 9000 - 4000), (float)(rnd() * 26), 1 }, (pa_bead){ (float)(rnd() * 9000 - 4000), (float)(rnd() * 9000 - 4000), (float)(rnd() * 26), 1 }, 1, 0.5f);
    CHECK(1, "20000 random lines, most of them outside: no crash");
    pa_wipe(&C);
}

static int lit_box(int x0, int y0, int x1, int y1) { int n = 0; for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) n += PX[y * PA_W + x] >> 24 > 0; return n; }

static void room(void) {
    puts("\nRoom Test, without a GPS");
    static pa_flight f;
    pa_mark m;
    pa_pose p;
    char t[160];
    pa_flight_init(&f);
    pa_sample s = { .ms = 1000, .has = PA_PITCH | PA_ROLL | PA_HEADING, .heading = 45, .pitch = -25, .armed = -1 };
    pa_flight_sample(&f, &s, &m);
    CHECK(!pa_flight_pose(&f, 1050, &p) && pa_flight_attitude(&f, 1050, &p) && p.pitch == -25, "no position, but how it is turned");
    CHECK(!pa_flight_attitude(&f, 1600, &p), "and not from an old picture");
    pa_flight_attitude(&f, 1050, &p);
    tgf_font font;
    if (tgf_load(&font, "stat.tgf") < 0) { CHECK(0, "stat.tgf is not beside the test"); return; }
    pa_look l = { .room = 1, .trail_rgb = 0x22e6ff, .opacity = 1, .center_dim = 0.6f, .size = 1, .tilt = 25, .corner = 0 };
    pa_wipe(&C);
    CHECK(pa_room(&C, &font, &p, "", &l), "something is drawn");
    CHECK(lit_box(1300, 530, 1310, 550) > 20 && !lit_box(1300, 300, 1310, 520) && !lit_box(1300, 560, 1310, 800), "25 nose down, camera 25 up: the horizon crosses the middle, level");
    p.pitch = 0; pa_wipe(&C); pa_room(&C, &font, &p, "", &l);
    const int y = 540 + (int)(960 / tan(55.2 * DEG) * tan(25 * DEG));
    CHECK(lit_box(955, y - 6, 965, y + 6) > 20 && !lit_box(955, 530, 965, 550), "nose level: it is %d pixels lower", y - 540);
    pa_wipe(&C); pa_room(&C, &font, NULL, pa_osd_missing(0, PA_PITCH | PA_ROLL, t, sizeof t), &l);
    CHECK(C.lit && !strcmp(t, "Pitch angle, Roll angle"), "what the OSD lacks is named: %s", t);
    pa_wipe(&C);

    puts("\nA column over Real View");
    l.crash_rgb = 0xff4040;
    const pa_vec foot = { 0, 15, -1.6 };
    pa_pose head = { 0 };
    pa_camera cam;
    float x, z;
    pa_camera_head(&cam, &head, 0);
    pa_project(&cam, foot, &x, &z);
    CHECK(fabsf(x - 960) < 1 && fabsf(z - 829) < 3, "15 m ahead: its foot is %.0f pixels below the middle", z - 540);
    pa_beacon(&C, &font, &head, foot, 2, "TEST", &l);
    CHECK(lit_box(950, 100, 970, 200) > 20 && lit_box(950, 530, 970, 550) > 20, "it stands in the picture, in the middle as well");
    head.heading = 10; pa_wipe(&C); pa_beacon(&C, &font, &head, foot, 2, "TEST", &l);
    const int to = 960 - (int)(960 / tan(19.5 * DEG) * tan(10 * DEG));
    CHECK(lit_box(to - 10, 100, to + 10, 200) > 20 && !lit_box(950, 100, 970, 200), "the head 10 degrees to the right: it is %d pixels to the left", 960 - to);
    head.heading = 0; head.pitch = 5; pa_camera_head(&cam, &head, 0); pa_project(&cam, foot, &x, &z);
    CHECK(z > 1060, "the head up: it goes down");
    head.pitch = 0; head.roll = 20; pa_camera_head(&cam, &head, 0);
    float x2, z2;
    pa_project(&cam, (pa_vec){ 0, 15, -1 }, &x, &z); pa_project(&cam, (pa_vec){ 0, 15, 1 }, &x2, &z2);
    CHECK(x2 < x && z2 < z, "the right ear down: its top leans to the left");
    head.roll = 0; head.heading = 90; pa_wipe(&C); pa_beacon(&C, &font, &head, foot, 2, "TEST", &l);
    CHECK(lit_box(0, 300, 300, 780) > 100 && !lit_box(1000, 0, 1900, 1080), "it is to the left, out of the picture: an arrow at the left edge");
    /* with the Real View Wide mod: 54 degrees over the middle 1392 columns */
    l.wide = 1; head.heading = 0; pa_camera_head(&cam, &head, 1); pa_project(&cam, foot, &x, &z);
    CHECK(fabsf(x - 960) < 1 && fabsf(z - 686) < 3, "the wide view: its foot is only %.0f pixels below the middle", z - 540);
    head.heading = 25; pa_wipe(&C); pa_beacon(&C, &font, &head, foot, 2, "TEST", &l);
    const int edge = 960 - (int)(696 / tan(27 * DEG) * tan(25 * DEG));
    CHECK(lit_box(edge - 12, 100, edge + 12, 200) > 20 && !lit_box(0, 0, 263, PA_H), "25 degrees to the side it is still seen, and nothing beside the picture");
    pa_wipe(&C);
}

static void finding(void) {
    puts("\nOn foot: the goggles' GPS and north");
    static const char *const log = "12-27 I : [ZV902] GNSS: num_svs 9\n12-27 I : [ZV902] GNSS: latitude:  51.128000\n12-27 I : [ZV902] GNSS: longtitude: 71.430000\n12-27 I : [ZV902] GNSS: altitude: 300.0\n"
        "12-27 I : [ZV902] GNSS: timestamp: 1798364199000\nG noise GNSS\n12-27 I : [ZV902] GNSS: latitude:  51.200000\n12-27 I : [ZV902] GNSS: longtitude: 71.4";
    pa_fix x = { 0 };
    CHECK(pa_fix_parse(log, strlen(log), &x) && x.lat == 511280000 && x.lon == 714300000 && x.stamp == 1798364199000, "the last complete fix is read, half a one is not");
    CHECK(!pa_fix_parse(log, 60, &x) && !pa_fix_parse("", 0, &x), "none in a log without one");
    const pa_vec w = pa_geo_way(511280000, 714300000, 511289000, 714300000);
    CHECK(fabs(w.n - 100.2) < 0.2 && fabs(w.e) < 0.01, "100 m to the north");
    CHECK(!strcmp(pa_side(0), "north") && !strcmp(pa_side(-45), "north-west") && !strcmp(pa_side(359), "north") && !strcmp(pa_side(181), "south"), "names of the directions");
    double worst = 0;
    int all = 1;
    for (int k = 0; k < 40; k++) {              /* 100 m at 1.4 m/s, the GPS wanders by 2 m, he looks 20 degrees to and fro */
        pa_north n = { 0 };
        const double course = k * 9 * DEG, off = 137 - k * 11;
        unsigned seed = (unsigned)k * 7919 + 1;
        double je = 0, jn = 0;
        for (int t = 0; t < 72; t++) {
            for (int i = 0; i < 20; i++) pa_north_look(&n, (float)(k * 9 + 20 * sin((t + i / 20.0) * 0.9) - off));
            seed = seed * 1103515245u + 12345u; je = 0.9 * je + ((seed >> 16 & 1023) / 511.5 - 1) * 1.2;
            seed = seed * 1103515245u + 12345u; jn = 0.9 * jn + ((seed >> 16 & 1023) / 511.5 - 1) * 1.2;
            pa_north_walk(&n, t * 1000, 511280000 + (int32_t)((1.4 * t * cos(course) + jn) / 0.0111319), 714300000 + (int32_t)((1.4 * t * sin(course) + je) / 0.0111319 / cos(51.128 * DEG)));
        }
        const double d = remainder(pa_north_at(&n, 72000) - off, 360);
        all &= n.weight > 1;
        if (fabs(d) > worst) worst = fabs(d);
    }
    CHECK(all && worst < 15, "north from a walk of 100 m: %.0f degrees off at most in 40 walks", worst);
    pa_north still = { 0 };
    unsigned seed = 5;
    for (int t = 0; t < 600; t++) {
        pa_north_look(&still, 10);
        seed = seed * 1103515245u + 12345u;
        pa_north_walk(&still, t * 1000, 511280000 + (int32_t)(((seed >> 16 & 1023) / 511.5 - 1) * 4 / 0.0111319), 714300000);
    }
    CHECK(!still.weight, "nothing from standing for ten minutes with a restless GPS");
    pa_north_set(&still, 600000, 50, 0);
    CHECK(still.weight && still.offset == -50, "set by hand");

    /* the yaw creeps by 14 degrees a minute, as it did on 27.12.2026: he walks to and fro, 25 m each, with 20 s of standing between */
    double off_new = 0, off_mean = 0;
    for (int k = 0; k < 20; k++) {
        pa_north n = { 0 };
        const double creep = k & 1 ? 14 : -14, dir = k * 18;
        double at = 0, last = 0;
        unsigned s = (unsigned)k + 3;
        for (int t = 0; t < 300; t++) {
            const int leg = t % 80, back = leg >= 40, go = leg % 40 < 20;
            if (go) at += back ? -1.3 : 1.3;
            s = s * 1103515245u + 12345u;
            const double look = dir + (back ? 180 : 0) + ((s >> 16 & 1023) / 511.5 - 1) * 9;
            for (int i = 0; i < 5; i++) pa_north_look(&n, (float)remainder(look - creep * t / 60.0, 360));
            pa_north_walk(&n, t * 1000 + 1000, 511280000 + (int32_t)(at * cos(dir * DEG) / 0.0111319), 714300000 + (int32_t)(at * sin(dir * DEG) / 0.0111319 / cos(51.128 * DEG)));
            last = creep * t / 60.0;
        }
        off_new = fmax(off_new, fabs(remainder(pa_north_at(&n, 300000) - last, 360)));
        off_mean += fabs(last) / 20;
    }
    CHECK(off_new < 20, "the yaw creeps, %.0f degrees in five minutes: north is %.0f off at most", off_mean, off_new);
    pa_north turn = { 0 };
    pa_north_set(&turn, 0, 0, 0);
    for (int t = 0; t < 12; t++) { pa_north_look(&turn, 180); pa_north_walk(&turn, t * 1000, 511280000 + (int32_t)(1.3 * t / 0.0111319), 714300000); }
    CHECK(fabs(turn.offset) < 1, "a few steps backwards do not turn north round");

    pa_north glide = { 0 };
    pa_north_set(&glide, 1000, 0, 10);
    double before = pa_north_shown(&glide, 1000), most = 0;
    CHECK(before == 10, "set by hand: there at once");
    glide.offset = -170;
    for (int t = 1020; t < 200000; t += 20) { const double is = pa_north_shown(&glide, t); most = fmax(most, fabs(remainder(is - before, 360))); before = is; }
    CHECK(most < 0.05 && before == -170, "a new north from a walk: the column glides, %.2f degrees a picture at most", most);

    /* he stands, his GPS holds a place 3.2 m off, he walks away to dir, and it leaps to where he is */
    for (int k = 0; k < 8; k++) {
        const double dir = k * 45 * DEG, e0 = -3.2, n0 = 0;
        pa_settle s = { 0 };
        pa_fix off = { 0 };
        pa_vec by = { 0 };
        int told = 0;
        for (int t = 0; t < 20; t++) {
            const double far = t < 8 ? 0 : 1.4 * (t - 7), e = t < 8 ? 0 : e0 + far * sin(dir), n = t < 8 ? 0 : n0 + far * cos(dir);
            told += pa_settle_fix(&s, 511280000 + (int32_t)lrint(n / 0.0111319491), 714300000 + (int32_t)lrint(e / 0.0111319491 / cos(51.128 * DEG)), &off, &by);
        }
        const double left = hypot(by.e - e0, by.n - n0), across = fabs((by.e - e0) * cos(dir) - (by.n - n0) * sin(dir));
        if (k == 6) { CHECK(!told, "a leap just where he goes cannot be told from his steps: nothing moves"); continue; }
        CHECK(told == 1 && off.lat == 511280000 && across < 0.1 && left < 4.3, "the GPS held a wrong place, he leaves to the %s: %.1f m remain, %.1f across", pa_side(k * 45), left, across);
    }
    pa_settle calm = { 0 };
    pa_fix off = { 0 };
    pa_vec by = { 0 };
    int told = 0;
    for (int t = 0; t < 60; t++) told += pa_settle_fix(&calm, 511280000 + (t < 8 ? 0 : (int32_t)(1.4 * (t - 7) / 0.0111319)), 714300000, &off, &by);
    for (int t = 0; t < 60; t++) told += pa_settle_fix(&calm, 511290000 + (t / 10) * 200, 714300000, &off, &by);      /* leaps while he stands */
    CHECK(!told, "a GPS that held the right place, or one that leaps while he stands: nothing moves");

    pa_walker p = { 0 };
    int32_t la = 0, lo = 0, was = 0;
    double jump = 0, lag = 0;
    for (int ms = 0; ms <= 20000; ms += 50) {   /* 1.5 m/s to the north, a fix a second */
        const double true_n = 1.5 * ms / 1000;
        if (ms % 1000 == 0) pa_walker_fix(&p, ms, 511280000 + (int32_t)(true_n / 0.0111319), 714300000);
        pa_walker_at(&p, ms, &la, &lo);
        if (ms > 5000) { jump = fmax(jump, abs(la - was) * 0.0111319); lag = fmax(lag, fabs((la - 511280000) * 0.0111319 - true_n)); }
        was = la;
    }
    CHECK(jump < 0.15 && lag < 1.0, "the pilot walks on between two fixes: %.2f m a picture at most, %.1f m behind", jump, lag);
}

/* A head that turns, a signal that is best at best_yaw. Returns the most the hint jumped in one picture */
static float heads(pa_antenna *a, int64_t *ms, int secs, float from, float to, float best_yaw, float top, float bottom, const pa_gaze *toward, float *seen, int *side) {
    float jump = 0;
    *seen = 0; *side = 0;
    for (int i = 0; i < secs * 25; i++, *ms += 40) {
        const float yaw = from + (to - from) * (float)i / (float)(secs * 25), off = (float)fabs(remainder(yaw - best_yaw, 360)), was = a->show;
        if (i % 5 == 0) pa_antenna_signal(a, *ms, (pa_gaze){ yaw, 0 }, (int)(top - (top - bottom) * off / 180));
        pa_antenna_aim(a, *ms, (pa_gaze){ yaw, 0 }, 50, toward, 0);
        jump = fmaxf(jump, fabsf(a->show - was));
        if (a->show > *seen) { *seen = a->show; *side = a->side; }
    }
    return jump;
}

/* The same for a nod: the side is right all the time. Returns the most the hint jumped */
static float nods(pa_antenna *a, int64_t *ms, int secs, float from, float to, float best_pitch, float top, float slope, const pa_gaze *toward) {
    float jump = 0;
    for (int i = 0; i < secs * 25; i++, *ms += 40) {
        const float pitch = from + (to - from) * (float)i / (float)(secs * 25), was = a->lift;
        if (i % 5 == 0) pa_antenna_signal(a, *ms, (pa_gaze){ 5, pitch }, (int)(top - slope * fabsf(pitch - best_pitch)));
        pa_antenna_aim(a, *ms, (pa_gaze){ 5, pitch }, 50, toward, 0);
        jump = fmaxf(jump, fabsf(a->lift - was));
    }
    return jump;
}

static void level(void) {
    const char *l = " <7492.123>{local_cmd}INFO:<SDRAP>[T=EVENT]CPLOG=\"phy_arg_1 0 0 78d ce1d 7cb 9c4 307 403 2 1\" ";
    const char *off = " <4265.883>{local_cmd}INFO:<SDRAP>[T=EVENT]CPLOG=\"phy_arg_1 0 0 0 8cea 2ba3 9c4 307 103 2 1\" ";
    int64_t t = 0;
    int d[2] = { 0, 0 };
    CHECK(pa_level_parse(l, strlen(l), &t, d) && t == 7492123 && d[0] == -50 && d[1] == -53, "the modem's levels are read");
    CHECK(pa_level_percent(d) == 100, "beside the goggles the level is full");
    CHECK(!pa_level_parse(off, strlen(off), &t, d), "no levels without a link");
    char z[200];
    const size_t zn = strlen(l);
    memcpy(z, l, zn);
    z[0] = 0;
    CHECK(pa_level_parse(z, zn, &t, d), "a zero byte before the line does not matter");
    CHECK(!pa_level_parse(l, 60, &t, d), "half a line is no level");
    d[0] = -80; d[1] = -95;
    CHECK(pa_level_percent(d) == 50, "the better antenna counts");
}

static void antenna(void) {
    pa_antenna a;
    int64_t ms = 1000;
    float seen;
    int side;
    puts("\nAntenna Guide");
    memset(&a, 0, sizeof a);
    heads(&a, &ms, 10, 0, 170, 90, 100, 60, NULL, &seen, &side);
    CHECK(seen == 0, "a good signal: nothing is shown (%.2f)", seen);
    memset(&a, 0, sizeof a); ms = 1000;
    heads(&a, &ms, 6, 0, 0, 90, 60, 20, NULL, &seen, &side);
    CHECK(seen == 0 && a.weak, "weak, but no better direction is known: nothing is made up (%.2f)", seen);
    float jump = heads(&a, &ms, 4, 0, 100, 90, 60, 20, NULL, &seen, &side);
    jump = fmaxf(jump, heads(&a, &ms, 4, 100, -20, 90, 60, 20, NULL, &seen, &side));
    CHECK(seen > 0.4f && side == 1 && a.show > 0.4f, "he looked around and turned away: to the right (%.2f, side %d)", a.show, side);
    jump = fmaxf(jump, heads(&a, &ms, 3, -20, 90, 90, 60, 20, NULL, &seen, &side));
    jump = fmaxf(jump, heads(&a, &ms, 2, 90, 90, 90, 60, 20, NULL, &seen, &side));
    CHECK(a.show < 0.02f, "he looks there: it is gone (%.2f)", a.show);
    jump = fmaxf(jump, heads(&a, &ms, 3, 90, 200, 90, 60, 20, NULL, &seen, &side));
    CHECK(side == -1, "too far: back to the left");
    CHECK(jump <= 0.05f, "it never blinks or jumps (at most %.3f a picture)", jump);
    heads(&a, &ms, 25, 200, 200, 90, 60, 20, NULL, &seen, &side);
    CHECK(a.show < 0.02f, "after 20 s the old direction is forgotten (%.2f)", a.show);
    const pa_gaze toward = { -100, 0 };
    memset(&a, 0, sizeof a); ms = 1000;
    heads(&a, &ms, 3, 0, 0, 90, 30, 20, &toward, &seen, &side);
    CHECK(seen > 0.4f && side == -1, "the drone's place is known: there, without looking around");
    for (int i = 0; i < 200; i++, ms += 40) pa_antenna_aim(&a, ms, (pa_gaze){ 0, 0 }, 50, &toward, 0);
    CHECK(a.show < 0.02f, "no reading any more: it goes");

    memset(&a, 0, sizeof a); ms = 1000;
    jump = nods(&a, &ms, 3, 0, 40, 40, 45, 0.6f, NULL);
    jump = fmaxf(jump, nods(&a, &ms, 3, 40, -10, 40, 45, 0.6f, NULL));
    jump = fmaxf(jump, nods(&a, &ms, 2, -10, -10, 40, 45, 0.6f, NULL));
    CHECK(a.lift > 0.4f && a.rise == 1 && a.show < 0.02f, "he looked up, it was better there: up (%.2f), no side", a.lift);
    jump = fmaxf(jump, nods(&a, &ms, 2, -10, 40, 40, 45, 0.6f, NULL));
    jump = fmaxf(jump, nods(&a, &ms, 2, 40, 40, 40, 45, 0.6f, NULL));
    CHECK(a.lift < 0.02f, "he looks up there: it is gone (%.2f)", a.lift);
    CHECK(jump <= 0.05f, "it never jumps either (at most %.3f a picture)", jump);
    memset(&a, 0, sizeof a); ms = 1000;
    nods(&a, &ms, 3, 0, -40, -40, 45, 0.6f, NULL); nods(&a, &ms, 3, -40, 10, -40, 45, 0.6f, NULL); nods(&a, &ms, 2, 10, 10, -40, 45, 0.6f, NULL);
    CHECK(a.lift > 0.4f && a.rise == -1, "better below: down (%.2f)", a.lift);
    memset(&a, 0, sizeof a); ms = 1000;
    nods(&a, &ms, 3, 0, 40, 40, 40, 0.05f, NULL); nods(&a, &ms, 3, 40, -10, 40, 40, 0.05f, NULL); nods(&a, &ms, 2, -10, -10, 40, 40, 0.05f, NULL);
    CHECK(a.lift < 0.02f, "hardly any difference: nothing is made up (%.2f)", a.lift);
    memset(&a, 0, sizeof a); ms = 1000;
    nods(&a, &ms, 3, 0, 40, 40, 100, 0.6f, NULL); nods(&a, &ms, 3, 40, -10, 40, 100, 0.6f, NULL);
    CHECK(a.lift < 0.02f, "a good signal: nothing up or down");
    const pa_gaze above = { 5, 45 }, aside = { 95, 45 };
    memset(&a, 0, sizeof a); ms = 1000;
    nods(&a, &ms, 3, 0, 0, 0, 30, 0, &above);
    CHECK(a.lift > 0.4f && a.rise == 1, "the drone is known to be above him: up");
    memset(&a, 0, sizeof a); ms = 1000;
    nods(&a, &ms, 3, 0, 0, 0, 30, 0, &aside);
    CHECK(a.show > 0.4f && a.lift < 0.02f, "aside and above: first the side alone");
}

static void planning(void) {
    static pa_piece p[PA_PLAN_MAX];
    char u[300], t[200];
    puts("\nDownload");
    int n = pa_plan(51.128, 71.43, 5000, 20000, p, PA_PLAN_MAX), twice = 0, out = 0;
    for (int i = 0; i < n; i++) { out += p[i].x < 0 || p[i].y < 0 || p[i].x >= 1 << p[i].z || p[i].y >= 1 << p[i].z; for (int k = 0; k < i; k++) twice += !memcmp(&p[i], &p[k], 4 * sizeof(int)); }
    CHECK(n > 60 && n < 200 && !twice && !out, "%d pieces, none twice", n);
    n = pa_plan(-17, 179.99, 10000, 40000, p, PA_PLAN_MAX);
    for (int i = out = 0; i < n; i++) out += p[i].x < 0 || p[i].x >= 1 << p[i].z;
    CHECK(n > 0 && !out, "over the date line as well");
    CHECK(pa_plan(89, 0, 5000, 20000, p, PA_PLAN_MAX) == -1 && pa_plan(51, 71, 5000, 20000, p, 10) == -1, "no pole, and not too many");
    CHECK(pa_plan_tiles("{\"tiles\":[\"https://tiles.openfreemap.org/planet/2026_pt/{z}/{x}/{y}.pbf\"]}", t, sizeof t) == 0 && pa_plan_url(&(pa_piece){ 1, 14, 11442, 5478, NULL, 0 }, t, u, sizeof u) == 0 &&
          !strcmp(u, "https://tiles.openfreemap.org/planet/2026_pt/14/11442/5478.pbf"), "the address of a piece");
    CHECK(pa_plan_tiles("{\"tiles\":[\"https://elsewhere.example/{z}/{x}/{y}\"]}", t, sizeof t) == -1 && pa_plan_tiles("", t, sizeof t) == -1, "another server is not taken");
}

int main(void) {
    ground();
    finding();
    level();
    antenna();
    planning();
    reading();
    view();
    room();
    center();
    following(0);
    following(1);
    crash("Link lost at speed, it falls", go_link, 8, PA_LINK_LOST, 4);
    g_terminal = 24; crash("The same, with less drag than assumed", go_link, 8, PA_LINK_LOST, 4);
    g_terminal = 11; crash("The same, with more drag", go_link, 8, PA_LINK_LOST, 4);
    g_terminal = 16;
    crash("Disarmed in the air", go_disarm, 8, PA_DISARMED, 4);
    crash("Hits a tree, lies on its side", go_tree_side, 12, PA_IMPACT, 5);
    crash("Hits a tree, lies flat, disarmed after 9 s", go_tree_flat, 12, PA_IMPACT, 5);
    crash("Hits a tree, lies flat, the battery comes off after 5 s", go_tree_dead, 12, PA_IMPACT, 5);
    crash("Normal landing, disarmed", go_land, 14, 0, 0);
    crash("Normal landing, unplugged one second later", go_land_unplug, 14, 0, 0);
    crash("Hard stop, hovering, landing", go_brake, 20, 0, 0);
    crash("It falls, the picture is back from the ground for a while", go_back, 24, PA_LINK_LOST, 4);
    CHECK(n_unmarks == 0 && hypot(F.home.e, F.home.n) < 3, "the marker is not taken back, the take-off point stays (%d, %.1f m)", n_unmarks, hypot(F.home.e, F.home.n));
    crash("It hangs in a tree, the picture comes back and goes", go_tree_back, 24, PA_LINK_LOST, 6);
    CHECK(n_unmarks == 0, "the marker is not taken back (%d)", n_unmarks);
    crash("No picture for 4 s, then it flies on", go_gap, 15, 0, 0);
    printf("\n%d checks, %d failed\n", checks, bad);
    return bad != 0;
}
