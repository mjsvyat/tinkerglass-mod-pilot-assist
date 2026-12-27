/* mapfile.h - the downloaded map on the goggles. SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef PA_MAPFILE_H
#define PA_MAPFILE_H
#include "core/pack.h"
typedef struct { uint8_t *b; size_t size; int kept; } pa_mapfile;       /* kept: also when the goggles are switched off */
int pa_map_open(pa_mapfile *f);                 /* the newer of the two places; read-only in memory. -1: none */
void pa_map_close(pa_mapfile *f);
int pa_map_delete(void);
void pa_map_about(const pa_mapfile *f, const pa_pack *p, char *a, size_t na, char *b, size_t nb);       /* two lines */
#endif
