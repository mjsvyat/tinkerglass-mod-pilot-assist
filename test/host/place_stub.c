/* place_stub.c - the pilot walks north from where the test's flights start, 1.4 m/s. SPDX-License-Identifier: AGPL-3.0-or-later */
#include "../../src/dev/place.h"
int pa_place_read(int64_t now, pa_fix *out, int *fresh) {
    static int64_t from, last;
    if (!from) from = now;
    *fresh = now - last >= 1000;
    if (*fresh) last = now;
    *out = (pa_fix){ 511280000 + (int32_t)((double)(last - from) * 0.0014 / 0.0111319), 714300000, last };
    return 1;
}
