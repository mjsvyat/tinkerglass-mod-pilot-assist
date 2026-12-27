/* level.h - how strong the two antennas of the goggles hear the drone, from a line of the modem's own log. SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef PA_LEVEL_H
#define PA_LEVEL_H
#include <stddef.h>
#include <stdint.h>
/* 1: the line has the levels. stamp: the modem's clock, ms; dbm: both antennas */
int pa_level_parse(const char *line, size_t len, int64_t *stamp, int dbm[2]);
int pa_level_percent(const int dbm[2]);         /* the better antenna: -110 dBm is 0, -50 dBm is 100 */
#endif
