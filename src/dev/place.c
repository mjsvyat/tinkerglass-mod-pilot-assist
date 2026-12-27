// SPDX-License-Identifier: AGPL-3.0-or-later
#include "place.h"

#include "../app.h"
#include "tgc.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

/* dji_sys has the GPS and tells nobody but DJI's programs. It also writes every fix to this log, which is only read here. */
#define LOG_FILE "/blackbox/system/system.log"
#define TAIL (384 * 1024)                       /* the log grows by some 140 KB a second while Real View is open */

int pa_place_read(int64_t now, pa_fix *out, int *fresh) {
    static char b[TAIL];
    static pa_fix last;
    static int64_t again, at;
    *fresh = 0;
    if (now >= again) {
        char v[TGC_CFG_VALUE];
        if (tgc_cfg_get(PA_ID, "gps", v, sizeof v) >= 0 && v[0] == '0') { at = 0; return 0; }          /* the pilot's switch: not even looked at */
        again = now + 1000;
        const int f = open(LOG_FILE, O_RDONLY | O_CLOEXEC);
        struct stat s;
        if (f >= 0 && fstat(f, &s) == 0) {
            const ssize_t n = pread(f, b, sizeof b, s.st_size > TAIL ? s.st_size - TAIL : 0);
            pa_fix is;
            if (n > 0 && pa_fix_parse(b, (size_t)n, &is) && is.stamp != last.stamp) { last = is; at = now; *fresh = 1; }
        }
        if (f >= 0) close(f);
    }
    if (!at || now - at > 8000) return 0;
    *out = last;
    return 1;
}
