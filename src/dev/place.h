/* place.h - where the goggles are, from their own GPS. SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef PA_PLACE_H
#define PA_PLACE_H
#include "../core/find.h"
/* Looks once a second at most. 1: *out is the latest fix, not older than some seconds; *fresh: it is a new one */
int pa_place_read(int64_t now, pa_fix *out, int *fresh);
#endif
