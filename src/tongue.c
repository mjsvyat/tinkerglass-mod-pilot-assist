// SPDX-License-Identifier: AGPL-3.0-or-later
#include "tongue.h"

#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "core/words.h"

void pa_tongue(void) {
    static uint8_t b[256 * 1024];
    const char *path = PA_DJI_SETTINGS;
#ifdef TG_HOST
    if (getenv("PA_SETTINGS_DB")) path = getenv("PA_SETTINGS_DB");
#endif
    const int f = open(path, O_RDONLY | O_CLOEXEC);
    if (f < 0) return;
    const ssize_t n = read(f, b, sizeof b);
    close(f);
    const int l = n > 0 ? pa_dji_language(b, (size_t)n) : -1;
    if (l >= 0) pa_russian = l == PA_DJI_RUSSIAN;
}

void pa_tongue_fonts(void) {
    static const char *const all[] = { "body.tgf", "strong.tgf", "small.tgf", "title.tgf", "mono.tgf" };
    char dir[PATH_MAX], path[PATH_MAX + 32];
    const ssize_t n = readlink("/proc/self/exe", dir, sizeof dir - 16);         /* .../bin/menu */
    int ok = n > 0;
    dir[ok ? n : 0] = 0;
    for (int i = 0; i < 2 && ok; i++) { char *s = strrchr(dir, '/'); if (s) *s = 0; else ok = 0; }
    strcat(dir, "/assets");
    for (int i = 0; i < 5 && ok; i++) { snprintf(path, sizeof path, "%s/%s", dir, all[i]); ok = access(path, R_OK) == 0; }
    if (ok) setenv("TG_UI_FONTS", dir, 1);
    else pa_russian = 0;                        /* rather English than question marks */
}
