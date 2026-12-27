// SPDX-License-Identifier: AGPL-3.0-or-later
#include "level.h"

#include <stdio.h>
#include <string.h>

/*  <7492.123>{local_cmd}INFO:<SDRAP>[T=EVENT]CPLOG="phy_arg_1 0 0 78d ce1d 7cb 9c4 307 403 2 1"
 * Nobody has written down what it means. Seen with a drone: the third number is 0 without a link; the high byte of the fourth and the
 * low byte of the fifth move together, -47 dBm beside the goggles and below -90 when the drone goes off. */
int pa_level_parse(const char *line, size_t len, int64_t *stamp, int dbm[2]) {
    char b[200];
    if (len < 40 || len >= sizeof b) return 0;
    memcpy(b, line, len);
    b[len] = 0;
    for (size_t i = 0; i < len; i++) if (!b[i]) b[i] = ' ';         /* every line of the log starts with a zero byte */
    const char *at = strstr(b, "\"phy_arg_1 "), *t = strchr(b, '<');
    unsigned a[5];
    double s;
    if (!at || !t || t > at || sscanf(t, "<%lf>", &s) != 1 || s < 0 || s > 1e8) return 0;
    if (sscanf(at + 11, "%x %x %x %x %x", a, a + 1, a + 2, a + 3, a + 4) != 5 || !a[2]) return 0;
    dbm[0] = (int8_t)(a[3] >> 8);
    dbm[1] = (int8_t)a[4];
    if (dbm[0] > -5 || dbm[1] > -5) return 0;
    *stamp = (int64_t)(s * 1000 + 0.5);
    return 1;
}

int pa_level_percent(const int dbm[2]) {
    const int p = ((dbm[0] > dbm[1] ? dbm[0] : dbm[1]) + 110) * 100 / 60;
    return p < 0 ? 0 : p > 100 ? 100 : p;
}
