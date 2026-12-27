/*
 * scene.h - what the pilot sees: the trail and the crash markers from the drone's camera.
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef PA_SCENE_H
#define PA_SCENE_H

#include "draw.h"
#include "flight.h"

typedef struct {
    int crash_on, trail_on, room, gps, ant_on, ant_test;
    int quiet;                  /* a menu is open: no words */
    int ant_level;              /* percent: weak below it */
    uint32_t crash_rgb, trail_rgb, ant_rgb;
    float opacity;              /* 0..1 */
    float center_dim;           /* the trail in the middle of the screen: 0 as bright as elsewhere, 1 gone */
    float size;                 /* 1: medium */
    int corner;                 /* of the text: 0 top left, 1 top right, 2 bottom left, 3 bottom right */
    int trail_s;                /* how long the trail stays */
    float tilt;                 /* the camera's, degrees up */
    int four_three;             /* the picture is 4:3 */
    int wide;                   /* the Real View Wide mod is at work */
} pa_look;

typedef struct { pa_vec at, right, up, ahead; float focal; } pa_camera;

/* The live picture of the O4 and O4 Pro: 110.4 degrees wide (the HUD mod's measured table) */
void pa_camera_set(pa_camera *c, const pa_pose *p, const pa_look *l);
/* DJI's Real View: the goggles' own cameras, about 39 by 22 degrees over the whole panel (realview_wide's measurement, 2 degrees);
 * wide: that mod's own view, about 54 by 43 degrees in the middle 1392 columns */
void pa_camera_head(pa_camera *c, const pa_pose *head, int wide);
/* Metres to pixels of the panel; the depth in m, below 0: behind the camera, x and y are nothing then */
double pa_project(const pa_camera *c, pa_vec p, float *x, float *y);

/* Draws all of it on a wiped canvas. pose: NULL when it is not known where the drone is. flying: the drone is in the
 * air. marks: the newest first. Returns 1 if there is anything on the canvas. */
int pa_scene(pa_canvas *c, const tgf_font *font, const pa_flight *f, const pa_pose *pose, int64_t ms,
             const pa_mark *marks, int n, const pa_look *look);

/* Room Test, on top of pa_scene: a level horizon and posts to north, east, south and west, for which no GPS is needed. In the
 * picture they have to stand still in the room, however the drone is turned. pose: NULL when the OSD lacks something, missing. */
int pa_room(pa_canvas *c, const tgf_font *font, const pa_pose *pose, const char *missing, const pa_look *look);

/* A column over Real View. head: how the pilot looks, its place is his eyes; foot: where the column stands */
int pa_beacon(pa_canvas *c, const tgf_font *font, const pa_pose *head, pa_vec foot, double zone_r, const char *name, const pa_look *look);

/* The same in words, for as long as north is not known. way: metres to the place; NULL: the goggles have no position */
int pa_beacon_text(pa_canvas *c, const tgf_font *font, const pa_vec *way, const pa_mark *m, const pa_look *look);
const char *pa_kind_name(int kind);

/* Antenna Guide: a soft glow at the edge of the picture to turn to. side: -1 left, 1 right, rise: -1 down, 1 up; show, lift: how much, 0..1 */
int pa_antenna_draw(pa_canvas *c, int side, float show, int rise, float lift, const pa_look *look);
/* The signal in percent, small, right above DJI's Mbps; below 0: not known, nothing is drawn */
int pa_antenna_sign(pa_canvas *c, const tgf_font *font, int percent, const pa_look *look);

void pa_mark_text(const pa_mark *m, char *out, size_t n);

#endif
