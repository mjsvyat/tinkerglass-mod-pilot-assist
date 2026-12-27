// SPDX-License-Identifier: AGPL-3.0-or-later
#include "osd.h"

#include <stdio.h>
#include <string.h>

#define BLINK 0x40

/* Betaflight's osd_symbols.h */
enum {
    SYM_THR = 0x04, SYM_M = 0x0C, SYM_FT = 0x0F, SYM_ROLL = 0x14, SYM_PITCH = 0x15, SYM_SAT_L = 0x1E, SYM_SAT_R = 0x1F,
    SYM_ARROW_FIRST = 0x60, SYM_ARROW_LAST = 0x6F, SYM_SPEED = 0x70, SYM_ALTITUDE = 0x7F, SYM_LAT = 0x89, SYM_LON = 0x98,
    SYM_FTPS = 0x99, SYM_MPH = 0x9D, SYM_KPH = 0x9E, SYM_MPS = 0x9F,
};

static int digit(uint8_t c) { return c >= '0' && c <= '9'; }

static void wipe(pa_osd *o) {
    memset(o->cell, ' ', sizeof o->cell);
    memset(o->attr, 0, sizeof o->attr);
}

void pa_osd_init(pa_osd *o) { o->dirty = 0; wipe(o); }

/* [spaces][-]digits[.digits] at t[0..n): how many cells, 0: no number */
static int number(const uint8_t *t, int n, float *out) {
    int i = 0, neg = 0, digits = 0;
    while (i < n && t[i] == ' ') i++;
    if (i < n && (t[i] == '-' || t[i] == '+')) neg = t[i++] == '-';
    double v = 0, place = 1;
    while (i < n && digit(t[i]) && digits < 7) { v = v * 10 + (t[i++] - '0'); digits++; }
    if (!digits) return 0;
    if (i + 1 < n && t[i] == '.' && digit(t[i + 1]))
        for (i++; i < n && digit(t[i]); i++) v += (t[i] - '0') * (place /= 10);
    *out = (float)(neg ? -v : v);
    return i;
}

/* One coordinate: "52.4205123", "-9.5981234", "52.4205" or 52<deg>25'13.8"N */
static int coordinate(const uint8_t *t, int n, int is_lat, int32_t *out) {
    int i = 0, neg = 0, digits = 0;
    int64_t whole = 0, frac = 0;
    while (i < n && t[i] == ' ') i++;
    if (i < n && t[i] == '-') { neg = 1; i++; }
    while (i < n && digit(t[i]) && digits < 4) { whole = whole * 10 + (t[i++] - '0'); digits++; }
    if (!digits || digits > 3) return 0;
    if (i < n && t[i] == '.') {
        int f = 0;
        for (i++; i < n && f < 7 && digit(t[i]); f++) frac = frac * 10 + (t[i++] - '0');
        if (f < 4) return 0;
        for (; f < 7; f++) frac *= 10;
    } else {
        if (i + 10 > n || !digit(t[i + 1]) || !digit(t[i + 2]) || t[i + 3] != '\'' || !digit(t[i + 4]) ||
            !digit(t[i + 5]) || t[i + 6] != '.' || !digit(t[i + 7]) || t[i + 8] != '"') return 0;
        int m = (t[i + 1] - '0') * 10 + t[i + 2] - '0', ds = ((t[i + 4] - '0') * 10 + t[i + 5] - '0') * 10 + t[i + 7] - '0';
        uint8_t h = t[i + 9];
        if (m > 59 || ds > 599 || (is_lat ? h != 'N' && h != 'S' : h != 'E' && h != 'W')) return 0;
        neg = h == 'S' || h == 'W';
        frac = ((int64_t)(m * 600 + ds) * 10000000 + 18000) / 36000;
    }
    int64_t v = whole * 10000000 + frac;
    if (v > (is_lat ? 900000000LL : 1800000000LL)) return 0;
    *out = (int32_t)(neg ? -v : v);
    return 1;
}

static int find(const uint8_t *row, const char *word) {
    int n = (int)strlen(word);
    for (int i = 0; i + n <= OSD_COLS; i++) if (!memcmp(row + i, word, (size_t)n)) return i;
    return -1;
}

static void read_picture(const pa_osd *o, pa_sample *s) {
    int lat = 0, lon = 0;
    s->armed = -1;
    for (int r = 0; r < OSD_ROWS; r++) {
        const uint8_t *c = o->cell[r];
        if (find(c, "DISARMED") >= 0 || find(c, "- STATS -") >= 0) s->armed = 0;
        else if (s->armed < 0 && find(c, "ARMED") >= 0) s->armed = 1;
        for (int i = 0; i + 1 < OSD_COLS; i++) {
            const uint8_t *t = c + i + 1;
            const int n = OSD_COLS - i - 1;
            float v;
            int used;
            switch (c[i]) {
            case SYM_LAT: if (!lat && coordinate(t, n, 1, &s->lat)) { lat = 1; s->fix_lost |= !!(o->attr[r][i] & BLINK); } break;
            case SYM_LON: if (!lon && coordinate(t, n, 0, &s->lon)) { lon = 1; s->fix_lost |= !!(o->attr[r][i] & BLINK); } break;
            case SYM_PITCH: if (!(s->has & PA_PITCH) && number(t, n, &v) && v >= -90 && v <= 90) { s->pitch = -v; s->has |= PA_PITCH; } break;
            case SYM_ROLL: if (!(s->has & PA_ROLL) && number(t, n, &v) && v >= -180 && v <= 180) { s->roll = v; s->has |= PA_ROLL; } break;
            case SYM_SPEED:
                if ((s->has & PA_SPEED) || !(used = number(t, n, &v)) || v < 0 || used >= n) break;
                if (t[used] == SYM_KPH) v /= 3.6f;
                else if (t[used] == SYM_MPH) v *= 0.44704f;
                else if (t[used] == SYM_FTPS) v *= 0.3048f;
                else if (t[used] != SYM_MPS) break;             /* an unknown unit is no speed */
                s->speed = v; s->has |= PA_SPEED;
                break;
            case SYM_ALTITUDE:
                if ((s->has & PA_ALT) || !(used = number(t, n, &v)) || used >= n) break;
                if (t[used] == SYM_FT) v *= 0.3048f;
                else if (t[used] != SYM_M) break;
                s->alt = v; s->has |= PA_ALT;
                break;
            case SYM_SAT_L:
                if (!(s->has & PA_SATS) && t[0] == SYM_SAT_R && (used = number(t + 1, n - 1 < 3 ? n - 1 : 3, &v)) && v >= 0) { s->sats = (int)v; s->has |= PA_SATS; }
                break;
            default:
                if (!(s->has & PA_HEADING) && c[i] >= SYM_ARROW_FIRST && c[i] <= SYM_ARROW_LAST && n >= 3 && digit(t[0]) && digit(t[1]) && digit(t[2])) {
                    int h = (t[0] - '0') * 100 + (t[1] - '0') * 10 + t[2] - '0';
                    if (h < 360) { s->heading = (float)h; s->has |= PA_HEADING; }
                }
            }
        }
    }
    if (lat && lon && (s->lat || s->lon)) s->has |= PA_POS;     /* 0, 0: never had a fix */
}

int pa_osd_feed(pa_osd *o, const uint8_t *d, size_t len, int64_t ms, pa_sample *out) {
    if (len < 1) return 0;
    if (d[0] == 3) {
        if (len <= 4 || d[1] >= OSD_ROWS || d[2] >= OSD_COLS) return 0;
        size_t n = len - 4, room = (size_t)(OSD_COLS - d[2]);
        if (n > room) n = room;
        memcpy(&o->cell[d[1]][d[2]], d + 4, n);
        memset(&o->attr[d[1]][d[2]], d[3], n);
        o->dirty = 1;
        return 0;
    }
    if (d[0] != 2 && d[0] != 4) return 0;
    int done = o->dirty;
    if (done) {
        memset(out, 0, sizeof *out);
        out->ms = ms;
        read_picture(o, out);
        o->dirty = 0;
    }
    if (d[0] == 2) wipe(o);
    return done;
}

const char *pa_osd_missing(int has, int want, char *out, size_t n) {
    static const struct { int bit; const char *name; } all[] = {
        { PA_PITCH, "Pitch angle" }, { PA_ROLL, "Roll angle" }, { PA_HEADING, "Numerical heading" }, { PA_ALT, "Altitude" }, { PA_POS, "GPS latitude, GPS longitude" },
    };
    size_t at = 0;
    if (n) out[0] = 0;
    for (size_t i = 0; i < sizeof all / sizeof *all && at < n; i++)
        if (want & all[i].bit & ~has) at += (size_t)snprintf(out + at, n - at, "%s%s", at ? ", " : "", all[i].name);
    return out;
}
