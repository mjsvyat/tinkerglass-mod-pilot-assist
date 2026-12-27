/* frame.c - pictures of the overlay over a made-up flight (sim.h), and what drawing them costs. Each picture: NAME.rgba (1920x1080) and a
 * line in frames.json with the TRUE place and angles of the drone, for test/blender.py, which draws the world on its own.
 * SPDX-License-Identifier: AGPL-3.0-or-later */
#include <time.h>
#include "sim.h"
#include "../src/core/scene.h"

static pa_flight F;
static sim_link L;
static uint32_t PX[PA_W * PA_H];
static pa_canvas C = { .px = PX };
static const int64_t T0 = 1000000;
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1000 + t.tv_nsec / 1e6; }

int main(int argc, char **argv) {
    tgf_font font;
    if (tgf_load(&font, argc > 1 ? argv[1] : "stat.tgf") < 0) { puts("no font"); return 1; }
    const pa_look std = { .crash_on = 1, .trail_on = 1, .crash_rgb = 0xff4040, .trail_rgb = 0x22e6ff, .opacity = 0.7f, .center_dim = 0.6f, .size = 1, .trail_s = 120, .tilt = 25 };
    pa_mark m = { .kind = PA_IMPACT, .height = 9, .speed = 11, .zone_r = 6 };
    { const double e = 40, n = 104; m.lat = (int32_t)lrint((LAT0 + n / 111319.491) * 1e7); m.lon = (int32_t)lrint((LON0 + e / (111319.491 * cos(LAT0 * DEG))) * 1e7); }
    static const struct { const char *name; double t; int mark, video, wide; } shot[] = {
        { "trail", 50, 0, 1, 1 }, { "marker", 51.2, 1, 1, 1 }, { "narrow", 52.4, 1, 1, 0 }, { "arrow", 66, 1, 1, 1 }, { "novideo", 70, 1, 0, 1 },
    };
    pa_flight_init(&F); sim_open(&L, 1);
    FILE *j = fopen("frames.json", "w");
    fprintf(j, "{\"mark\": [40, 104, %g], \"shots\": [", (double)m.zone_r);
    int k = 0;
    double all = 0, most = 0; long lit = 0, most_lit = 0; int n = 0;
    for (int i = 0; k < 5; i++) {
        const double t = i * 0.02; const int64_t ms = T0 + i * 20;
        truth w; pa_sample s; pa_mark mm; pa_pose p;
        circuit(t, &w);
        if (i % 4 == 0 && sim_picture(&L, ms, &w, &s)) pa_flight_sample(&F, &s, &mm);
        if (i % 2 == 0 && t > 5 && pa_flight_pose(&F, ms, &p)) {       /* every picture of the flight, for the cost */
            const double a = now_ms();
            pa_wipe(&C); pa_scene(&C, &font, &F, &p, ms, &m, 1, &std);
            const double d = now_ms() - a;
            all += d; n++; lit += C.lit; if (d > most) most = d; if (C.lit > most_lit) most_lit = C.lit;
        }
        if (t < shot[k].t) continue;
        pa_look look = std; look.four_three = !shot[k].wide;
        const int ok = pa_flight_pose(&F, ms, &p);
        pa_wipe(&C);
        pa_scene(&C, &font, &F, shot[k].video && ok ? &p : NULL, ms, &m, shot[k].mark, &look);
        char name[64]; snprintf(name, sizeof name, "%s.rgba", shot[k].name);
        FILE *o = fopen(name, "wb"); fwrite(PX, 4, PA_W * PA_H, o); fclose(o);
        fprintf(j, "%s{\"name\": \"%s\", \"at\": [%.4f, %.4f, %.4f], \"heading\": %.4f, \"pitch\": %.4f, \"roll\": %.4f, \"tilt\": 25, \"wide\": %d, \"video\": %d, \"seen\": [", k ? ", " : "", shot[k].name,
                w.p.e, w.p.n, w.p.u, w.heading, w.pitch, w.roll, shot[k].wide, shot[k].video);
        {   /* true points through our projection from the true place: Blender's own must give the same pixels */
            const pa_pose q = { w.p, (float)w.heading, (float)w.pitch, (float)w.roll, 0 };
            pa_camera cam; int any = 0;
            pa_camera_set(&cam, &q, &look);
            for (int h = 0; h < 700; h += 7) {
                truth v; float x = 0, y = 0;
                circuit(h * 0.1, &v);
                if (pa_project(&cam, v.p, &x, &y) > 1) fprintf(j, "%s[%d, %.3f, %.3f]", any++ ? ", " : "", h, (double)x, (double)y);
            }
            fprintf(j, "]}");
        }
        printf("%-8s pose %d, off by %.2f m, heading %.2f, pitch %.2f, roll %.2f; %ld px\n", shot[k].name, ok, sqrt(pow(p.at.e - w.p.e, 2) + pow(p.at.n - w.p.n, 2) + pow(p.at.u - w.p.u, 2)), remainder(p.heading - w.heading, 360), p.pitch - w.pitch, p.roll - w.roll, C.lit);
        k++;
    }
    fprintf(j, "], \"path\": [");
    for (int i = 0; i < 1400; i++) { truth w; circuit(i * 0.05, &w); fprintf(j, "%s[%.3f, %.3f, %.3f]", i ? ", " : "", w.p.e, w.p.n, w.p.u); }
    fprintf(j, "]}\n"); fclose(j);
    printf("%d pictures: %.2f ms each on this PC, %.2f at most; %.0f thousand pixels each, %.0f at most\n", n, all / n, most, (double)lit / n / 1e3, most_lit / 1e3);
    return 0;
}
