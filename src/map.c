/*
 * map.c - the map on the goggles, for the joystick: moves, zooms, jumps to the pilot and to the markers. North is up.
 * It is a window of its own, never over the live video. SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "app.h"
#include "core/chart.h"
#include "core/find.h"
#include "core/words.h"
#include "dev/place.h"
#include "mapfile.h"
#include "marks.h"
#include "tongue.h"
#include "tg_ui.h"
#include "tgc.h"

#define X0 340                  /* the card of tg_ui_open_popup */
#define Y0 70
#define W 1240
#define H 940
#define FOOT 74
#define ROUND 40

#define YOU 0x4da3ffu
#define EDGE 0xff1e3f3du

typedef struct {
    pa_chart chart;
    pa_view v;
    pa_marks marks;
    tgf_font font;
    pa_fix here;
    int placed, zooming, at;    /* at: which of the places was jumped to last, 0 the pilot, then the markers, -1 none */
} map;

static double metres(double lat, double lon, double lat2, double lon2, double *side) {
    const pa_vec w = pa_geo_way((int32_t)lround(lat * 1e7), (int32_t)lround(lon * 1e7), (int32_t)lround(lat2 * 1e7), (int32_t)lround(lon2 * 1e7));
    *side = atan2(w.e, w.n) * 180 / M_PI;
    if (*side < 0) *side += 360;
    return hypot(w.e, w.n);
}

static void length(char *b, size_t n, double m) {
    if (m < 995) snprintf(b, n, pa_t("%.0f m"), m < 100 ? round(m) : round(m / 10) * 10);
    else snprintf(b, n, pa_t("%.*f km"), m < 9950 && fmod(round(m / 100), 10) != 0 ? 1 : 0, m / 1000);
}

static const char *kind_name(int k) { return pa_t(k == PA_IMPACT ? "Crash" : k == PA_DISARMED ? "Disarmed" : k == PA_SPOT ? "Spot" : "Link lost"); }

static void overlays(map *m, canvas_t *c) {
    float x, y;
    for (int i = m->marks.n - 1; i >= 0; i--) {
        const pa_mark *k = &m->marks.m[i];
        if (!m->marks.shown[i]) continue;
        pa_chart_xy(c, &m->v, k->lat / 1e7, k->lon / 1e7, &x, &y);
        const uint32_t rgb = k->kind == PA_SPOT ? 0xffd24d : 0xff4d4d;
        const float r = k->zone_r / (float)m->v.mpp;
        if (r > 14 && r < 4000) pa_ring(c, x + k->zone_e / (float)m->v.mpp, y - k->zone_n / (float)m->v.mpp, r, 1.5f, 0xb0000000u | rgb);
        pa_disc(c, x, y, 12, 0xff0b1012u); pa_disc(c, x, y, 9, 0xff000000u | rgb); pa_disc(c, x, y, 3.5f, 0xff0b1012u);
        char t[96], far[32] = "";
        double side;
        if (m->placed) { length(far, sizeof far, metres(m->here.lat / 1e7, m->here.lon / 1e7, k->lat / 1e7, k->lon / 1e7, &side)); }
        snprintf(t, sizeof t, "%s %s", kind_name(k->kind), far);
        if (x > -200 && x < W && y > 0 && y < c->h) pa_halo_text(c, &m->font, (int)x + 18, (int)y + 8, t, rgb);
    }
    if (m->placed) {
        pa_chart_xy(c, &m->v, m->here.lat / 1e7, m->here.lon / 1e7, &x, &y);
        pa_disc(c, x, y, 26, 0x40000000u | YOU); pa_disc(c, x, y, 13, 0xffffffffu); pa_disc(c, x, y, 9.5f, 0xff000000u | YOU);
        pa_halo_text(c, &m->font, (int)x + 20, (int)y - 12, pa_t("You"), 0x9fceff);
    }
    const int cx = c->w / 2, cy = c->h / 2;             /* the middle, what the line at the foot is about */
    canvas_rect(c, cx - 16, cy - 1, 11, 3, 0, 0xd0ffffffu); canvas_rect(c, cx + 6, cy - 1, 11, 3, 0, 0xd0ffffffu);
    canvas_rect(c, cx - 1, cy - 16, 3, 11, 0, 0xd0ffffffu); canvas_rect(c, cx - 1, cy + 6, 3, 11, 0, 0xd0ffffffu);
}

static void draw(tg_ui *ui, map *m) {
    uint32_t *px = tg_ui_pixels(ui);
    canvas_t c = { W, H - FOOT, TG_UI_W, px + (size_t)Y0 * TG_UI_W + X0 };
    m->chart.keeps = 0;                                 /* the street names leave room for the marks' */
    for (int i = -1; i < m->marks.n; i++) {
        if (i < 0 ? !m->placed : !m->marks.shown[i]) continue;
        float x, y;
        pa_chart_xy(&c, &m->v, (i < 0 ? m->here.lat : m->marks.m[i].lat) / 1e7, (i < 0 ? m->here.lon : m->marks.m[i].lon) / 1e7, &x, &y);
        float *q = m->chart.keep[m->chart.keeps++];
        q[0] = x - 18; q[1] = y - (i < 0 ? 34 : 16); q[2] = x + (i < 0 ? 66 : 190); q[3] = y + 16;
    }
    pa_chart_draw(&m->chart, &c, &m->v);
    overlays(m, &c);
    const int by = Y0 + H - FOOT;
    /* the scale and the sources */
    static const int BAR[] = { 50, 100, 200, 500, 1000, 2000, 5000, 10000 };
    int bar = 50;
    char t[240], far[32];
    for (size_t i = 0; i < sizeof BAR / sizeof *BAR; i++) if (BAR[i] / m->v.mpp <= 220) bar = BAR[i];
    canvas_rect(&c, 28, c.h - 30, (int)(bar / m->v.mpp) + 4, 8, 2, 0xc00b1012u);
    canvas_rect(&c, 30, c.h - 28, (int)(bar / m->v.mpp), 4, 0, 0xffffffffu);
    length(far, sizeof far, bar);
    pa_halo_text(&c, &m->font, 30, c.h - 40, far, 0xffffff);
    const char *src = m->v.relief ? "© OpenMapTiles © OpenStreetMap  Terrain: Mapzen, USGS" : "© OpenMapTiles © OpenStreetMap contributors";
    const int sh = tg_ui_line_height(ui, TG_FONT_SMALL);
    pa_halo_text(&c, &m->font, W - 16 - canvas_text_width(&m->font, src), c.h - 14, src, 0xa9b8bb);
    /* the foot */
    tg_ui_rect(ui, X0, by, W, FOOT, 0, 0xff0c1415u);
    double h, h0, side;
    t[0] = 0;
    if (m->placed) {
        const double d = metres(m->here.lat / 1e7, m->here.lon / 1e7, m->v.lat, m->v.lon, &side);
        length(far, sizeof far, d);
        if (d < 5) snprintf(t, sizeof t, "%s", pa_t("You are here")); else snprintf(t, sizeof t, pa_t("%s %s of you"), far, pa_side(side));
    }
    if (pa_chart_height(&m->chart, m->v.lat, m->v.lon, &h)) {
        const size_t n = strlen(t);
        snprintf(t + n, sizeof t - n, pa_t("%sHeight %.0f m"), n ? ",  " : "", h);
        if (m->placed && pa_chart_height(&m->chart, m->here.lat / 1e7, m->here.lon / 1e7, &h0) && fabs(h - h0) >= 1) { const size_t k = strlen(t); snprintf(t + k, sizeof t - k, " (%+.0f)", h - h0); }
    }
    if (!m->placed && !t[0]) snprintf(t, sizeof t, "%s", pa_t("The goggles have no GPS yet"));
    const int ty = by + (FOOT - tg_ui_line_height(ui, TG_FONT_BODY)) / 2;
    tg_ui_text(ui, TG_FONT_BODY, X0 + 32, ty, t, 0xffe6eeefu);
    const char *hint = pa_t(m->zooming ? "Up, down: zoom   Left, right: You, marks   OK: move" : "Arrows: move   OK: zoom");
    tg_ui_text(ui, TG_FONT_SMALL, X0 + W - 32 - tg_ui_text_width(ui, TG_FONT_SMALL, hint), by + (FOOT - sh) / 2, hint, m->zooming ? 0xff5fd6c4u : 0xffa9b8bbu);
    /* the card's round corners */
    for (int y = 0; y < ROUND; y++) for (int x = 0; x < ROUND; x++) {
        const float dx = ROUND - x - 0.5f, dy = ROUND - y - 0.5f, a = ROUND + 0.5f - sqrtf(dx * dx + dy * dy);
        if (a >= 1) continue;
        const uint32_t al = a <= 0 ? 0 : (uint32_t)(a * 255) << 24;
        uint32_t *const q[] = { px + (size_t)(Y0 + y) * TG_UI_W + X0 + x, px + (size_t)(Y0 + y) * TG_UI_W + X0 + W - 1 - x, px + (size_t)(Y0 + H - 1 - y) * TG_UI_W + X0 + x, px + (size_t)(Y0 + H - 1 - y) * TG_UI_W + X0 + W - 1 - x };
        for (int i = 0; i < 4; i++) *q[i] = (*q[i] & 0xffffff) | al;
    }
    tg_ui_outline(ui, X0, Y0, W, H, ROUND, 2, EDGE);
    tg_ui_present(ui);
}

static void jump(map *m, int dir) {
    for (int i = 0; i <= m->marks.n; i++) {
        m->at = (m->at + dir + m->marks.n + 1) % (m->marks.n + 1);
        if (m->at == 0 ? !m->placed : !m->marks.shown[m->at - 1]) continue;
        m->v.lat = (m->at ? m->marks.m[m->at - 1].lat : m->here.lat) / 1e7; m->v.lon = (m->at ? m->marks.m[m->at - 1].lon : m->here.lon) / 1e7;
        return;
    }
}

/* Not further away than there is something to see */
static void hold(map *m) {
    const double lat = m->chart.pack.lat / 1e7, lon = m->chart.pack.lon / 1e7, r = m->chart.pack.far_m;
    const double up = r / 111195, side = up / cos(lat * M_PI / 180);
    m->v.lat = fmin(fmax(m->v.lat, lat - up), lat + up); m->v.lon = fmin(fmax(m->v.lon, lon - side), lon + side);
}

static int none(tg_ui *ui, const char *title, const char *text) {
    tg_ui_message(ui, pa_t(title), pa_t(text));
    tg_ui_present(ui);
    for (int k; (k = tg_ui_key(ui, -1)) != TG_UI_BACK && k != TG_UI_EXIT && k != TG_UI_OK;) { }
    tg_ui_close(ui);
    return 0;
}

int main(int argc, char **argv) {
    static map m;
    const int back = argc > 1 && !strcmp(argv[1], "menu");
    pa_mapfile f;
    char s[64], path[512];
    pa_tongue();
    pa_tongue_fonts();
    tg_ui *ui = tg_ui_open_popup(PA_ID);
    for (int i = 0; back && !ui && i < 10; i++) { tgc_sleep_ms(100); ui = tg_ui_open_popup(PA_ID); }      /* the menu's window may still be going */
    if (!ui) return 1;
    tg_ui_key_sounds(ui);
    if (pa_map_open(&f) < 0) return none(ui, "No map yet", "Download it before the flight, then it works without internet");
    const ssize_t n = readlink("/proc/self/exe", path, sizeof path - 32);           /* .../bin/map */
    path[n > 0 ? n : 0] = 0;
    for (int i = 0; i < 2; i++) { char *q = strrchr(path, '/'); if (q) *q = 0; }
    strcat(path, "/assets/map.tgf");
    const int font = tgf_load(&m.font, path);
    if (pa_chart_open(&m.chart, f.b, f.size, font == 0 ? &m.font : NULL) < 0) return none(ui, "The map file is broken", "Download it again");
    const pa_pack *p = &m.chart.pack;
    m.v = (pa_view){ .lat = p->lat / 1e7, .lon = p->lon / 1e7, .mpp = 4 };
    if (tgc_cfg_get(PA_ID, "map_type", s, sizeof s)) m.v.relief = !strcmp(s, "Terrain");
    if (tgc_cfg_get(PA_ID, "map_names", s, sizeof s)) m.v.lang = !strcmp(s, "Russian") || (pa_russian && !strcmp(s, "Auto")) ? "name:ru" : !strcmp(s, "Local") ? NULL : "name:en";
    pa_marks_load(&m.marks);
    int fresh;
    m.placed = pa_place_read(tgc_mono_ms(), &m.here, &fresh);
    if (m.placed) {
        double side;
        if (metres(p->lat / 1e7, p->lon / 1e7, m.here.lat / 1e7, m.here.lon / 1e7, &side) < p->far_m) { m.v.lat = m.here.lat / 1e7; m.v.lon = m.here.lon / 1e7; }
    }
    int to_menu = 0;
    for (int dirty = 1;;) {
        if (dirty) {
            const int64_t t = tgc_mono_ms();
            draw(ui, &m);
            static int told;
            if (!told++) tgc_log('I', PA_ID, "map: the first picture took %lld ms", (long long)(tgc_mono_ms() - t));
        }
        dirty = 1;
        const int k = tg_ui_key(ui, 1000);
        if (k == TG_UI_EXIT || k == TG_UI_BACK) { to_menu = back && k == TG_UI_BACK; break; }
        const int dx = (k == TG_UI_RIGHT) - (k == TG_UI_LEFT), dy = (k == TG_UI_DOWN) - (k == TG_UI_UP);
        if (k == TG_UI_OK) m.zooming = !m.zooming;
        else if (dx && m.zooming) jump(&m, dx);
        else if (dy && m.zooming) { m.v.mpp *= dy > 0 ? 2 : 0.5; m.v.mpp = fmin(fmax(m.v.mpp, 0.5), 64); }
        else if (dx || dy) { pa_chart_move(&m.v, dx * W / 5.0, dy * W / 5.0); hold(&m); m.at = -1; }
        else {                                          /* a second went by: the pilot may have moved */
            pa_fix now;
            const int was = m.placed;
            dirty = 0;
            if (!pa_place_read(tgc_mono_ms(), &now, &fresh)) continue;
            double side;
            if (was && metres(m.here.lat / 1e7, m.here.lon / 1e7, now.lat / 1e7, now.lon / 1e7, &side) < fmax(2, 2 * m.v.mpp)) continue;
            m.here = now; m.placed = 1; dirty = 1;
        }
    }
    tg_ui_close(ui);
    pa_chart_close(&m.chart);
    pa_map_close(&f);
    char *q = to_menu ? strstr(path, "/assets/map.tgf") : NULL;
    if (q) { strcpy(q, "/bin/menu"); execl(path, path, "map", (char *)NULL); }
    return 0;
}
