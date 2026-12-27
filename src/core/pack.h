/*
 * pack.h - the downloaded map: one file, tools/getmap.mjs writes it.
 *   "PAMAP1" 0 0 | lat lon (1e-7 degrees) | map radius | terrain radius (m) | when (seconds since 1970) | n
 *   n times: kind z x y offset length | the pieces as the servers gave them. All numbers little-endian, 32 bits.
 * No clock, no I/O. SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef PA_PACK_H
#define PA_PACK_H

#include <stddef.h>
#include <stdint.h>

enum { PA_VECTOR = 1, PA_HEIGHTS = 2 };
#define PA_PACK_TILES 4096

typedef struct {
    const uint8_t *b;
    size_t size;
    int32_t lat, lon;
    uint32_t near_m, far_m, when;
    int n;
} pa_pack;

int pa_pack_open(pa_pack *p, const uint8_t *b, size_t size);            /* 0, or -1: not such a file, or a broken one */
const uint8_t *pa_pack_find(const pa_pack *p, int kind, int z, int x, int y, size_t *len);        /* NULL: not in it */

/* gzip, zlib or as it is. malloc'ed, NULL: broken, or larger than max */
uint8_t *pa_unpack(const uint8_t *b, size_t n, size_t max, size_t *out);
/* A 256 x 256 terrarium PNG to heights in 0.3 m, `stride` apart. 0, or -1 */
#define PA_HEIGHT_UNIT 0.3
int pa_png_heights(const uint8_t *b, size_t n, int16_t *out, int stride);

/* A tile of OpenMapTiles' scheme (Mapbox Vector Tile). For every feature of a layer; the points are the tile's, 0..extent */
enum { PA_POINT = 1, PA_LINE = 2, PA_AREA = 3 };
typedef struct {
    int type, extent;
    char cls[24], name[64], latin[64], own[64];     /* own: in the language asked for, may be empty */
    int rank, tunnel;
    const float *xy;            /* pairs */
    const int *part;            /* parts + 1 numbers: where each line or ring begins, the last one is the end */
    int parts;
} pa_feature;
typedef void pa_feature_fn(void *ctx, const pa_feature *f);
int pa_mvt(const uint8_t *b, size_t n, const char *layer, const char *lang, pa_feature_fn *fn, void *ctx);          /* lang: "name:ru" or NULL; features, or -1: broken */

#endif
