/* marks.h - the crash markers on the goggles' storage, the newest first.
 * SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef PA_MARKS_H
#define PA_MARKS_H

#include "core/flight.h"

#define PA_MARKS_MAX 20
typedef struct { pa_mark m[PA_MARKS_MAX]; int shown[PA_MARKS_MAX], n; } pa_marks;

const char *pa_marks_path(void);                /* NULL: no data folder */
void pa_marks_load(pa_marks *m);
int pa_marks_save(const pa_marks *m);           /* atomic; 0, or -1 with errno */
void pa_marks_add(pa_marks *m, const pa_mark *k);
void pa_marks_drop(pa_marks *m, int i);

#endif
