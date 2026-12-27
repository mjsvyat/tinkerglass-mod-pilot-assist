/*
 * pane.h - the display's GFX1 layer, over the video and under DJI's menus and OSD. After Whoop Gates' pane.c, hal.c and
 * ar.c (Quintin) and OverLap's pane.c (juliensnz), both AGPL-3.0-or-later: see NOTICE.
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef PA_PANE_H
#define PA_PANE_H

#include "../core/draw.h"

/* DJI's AR service owns the layer while it runs. Other mods stop it too. stop: 1 it was running, so whoever called has to start it
 * again; 0 it was off already, because of another mod; -1 (the log says why). on: 1, 0 */
int pa_ar_stop(void);
int pa_ar_on(void);
void pa_ar_start(void);
int pa_pane_others(void);                       /* another mod shows something on the layer */

int pa_pane_open(void);                         /* 0, or -1: the log says why */
void pa_pane_place(void);                       /* stays under DJI's menus, wherever those are; now and then */
int pa_pane_show(const pa_canvas *c);           /* 0, or -1 */
void pa_pane_close(void);

#endif
