/* head.h - how the pilot's head is turned: the goggles' own sensor through core.hub, 100 times a second.
 * SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef PA_HEAD_H
#define PA_HEAD_H
#include <stdint.h>
/* Degrees: yaw + right, pitch + up, roll + right ear down. The yaw has no fixed zero and drifts. 0: not known now */
int pa_head_read(int64_t now, float *yaw, float *pitch, float *roll);
void pa_head_close(void);       /* the sensor stops when nobody listens */
#endif
