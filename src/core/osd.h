/*
 * osd.h - Betaflight's OSD text into numbers. No clock, no I/O: pilotd feeds it, test/ runs it on the PC.
 *
 * The goggles get the OSD as DisplayPort messages: [2] clear, [3][row][col][attr][text] write, [4] draw.
 * A picture is read as a whole, when it is finished (draw, or the next clear), so that latitude and
 * longitude always belong together. An element counts only if it is in the picture: it has to be
 * switched on in Betaflight's OSD tab.
 *
 * The coordinate formats are as Model Finder's osd_gps.h has them (gerdluthe, AGPL-3.0-or-later),
 * the symbols as the HUD mod's pitch_ladder.c (evan-zubov, AGPL-3.0-or-later). See NOTICE.
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef PA_OSD_H
#define PA_OSD_H

#include <stddef.h>
#include <stdint.h>

#define OSD_ROWS 24
#define OSD_COLS 64

enum {
    PA_POS = 1, PA_ALT = 2, PA_SPEED = 4, PA_HEADING = 8, PA_PITCH = 16, PA_ROLL = 32, PA_SATS = 64,
};

typedef struct {
    int64_t ms;                 /* when the picture was finished */
    int has;                    /* PA_*: what the picture holds */
    int fix_lost;               /* the coordinates blink: they are frozen */
    int32_t lat, lon;           /* degrees * 1e7 */
    float alt;                  /* m, from where it was armed */
    float speed;                /* m/s over ground */
    float heading;              /* degrees, clockwise from north, whole ones */
    float pitch, roll;          /* degrees; nose up, right side down */
    int sats;
    int armed;                  /* 1 "ARMED", 0 "DISARMED" or the statistics page, -1 the picture does not say */
} pa_sample;

typedef struct {
    uint8_t cell[OSD_ROWS][OSD_COLS], attr[OSD_ROWS][OSD_COLS];
    int dirty;
} pa_osd;

/* The names in Betaflight's OSD tab of what is not in has, but in want: "Pitch angle, Roll angle". Returns out. */
const char *pa_osd_missing(int has, int want, char *out, size_t n);
void pa_osd_init(pa_osd *o);
/* One DisplayPort payload. 1: a picture is finished and *out is what it says. */
int pa_osd_feed(pa_osd *o, const uint8_t *d, size_t len, int64_t ms, pa_sample *out);

#endif
