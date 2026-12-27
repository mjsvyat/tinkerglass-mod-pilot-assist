/* head_stub.c - a head that turns slowly, for the PC. SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include "../../src/dev/head.h"
static int on;
int pa_head_read(int64_t now, float *yaw, float *pitch, float *roll) {
    if (!on++) { puts("head sensor on"); fflush(stdout); }
    *yaw = (float)(now % 36000) / 100; *pitch = -5; *roll = 0;
    return 1;
}
void pa_head_close(void) { if (on) { puts("head sensor off"); fflush(stdout); } on = 0; }
