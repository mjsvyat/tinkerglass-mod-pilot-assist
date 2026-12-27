/* radio.h - the levels of the goggles' antennas, as the modem's agent writes them to its log. SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef PA_RADIO_H
#define PA_RADIO_H
#include <stdint.h>
typedef struct { int64_t ms; int dbm[2]; } pa_level;    /* ms: this program's clock */
int pa_radio_read(int64_t now, pa_level *out, int max); /* what is new; looks twice a second at most */
void pa_radio_close(void);
#endif
