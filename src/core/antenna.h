/*
 * antenna.h - where to turn the head when the signal is weak. Two ways: to where the drone is, when its place and north are known;
 * else to where the signal was clearly better a moment ago, which the head sensor and the signal alone tell. No clock, no I/O.
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef PA_ANTENNA_H
#define PA_ANTENNA_H
#include <stdint.h>
#define PA_BINS 24                      /* the circle around the head, 15 degrees each */
#define PA_ROWS 5                       /* down to up, 20 degrees each, the middle one is level */
typedef struct {
    float bin[PA_BINS];
    int64_t bin_ms[PA_BINS];            /* 0: nothing known there */
    float cell[PA_ROWS][PA_BINS];       /* the same by pitch as well */
    int64_t cell_ms[PA_ROWS][PA_BINS];
    float now;                          /* the signal, smoothed, percent */
    int64_t ms, aim_ms;
    int weak, side;                     /* side: -1 left, 1 right */
    float show;                         /* how much of the hint is seen, 0..1; it only ever changes slowly */
    int rise;                           /* 1 up, -1 down; only once the side is right */
    float lift;                         /* how much of that hint is seen, like show */
    float best;                         /* the best direction's signal; 0: none */
} pa_antenna;
typedef struct { float yaw, pitch; } pa_gaze;           /* where the head looks, degrees; pitch: up is above 0 */
void pa_antenna_signal(pa_antenna *a, int64_t ms, pa_gaze head, int percent);
/* level: weak below it, in percent. toward: where the drone is for the head sensor, NULL: not known. always: for the test, as if it were weak */
void pa_antenna_aim(pa_antenna *a, int64_t ms, pa_gaze head, int level, const pa_gaze *toward, int always);
#endif
