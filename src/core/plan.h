/* plan.h - which pieces of the map and the terrain a download takes, and the file that is made of them (pack.h).
 * No I/O. The same as tools/getmap.mjs. SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef PA_PLAN_H
#define PA_PLAN_H
#include <stddef.h>
#include <stdint.h>
#define PA_PLAN_MAX 3000                /* what OpenFreeMap allows for an offline area */
#define PA_PLAN_BYTES 50000000
typedef struct { int kind, z, x, y; uint8_t *b; size_t n; } pa_piece;          /* kind: 1 map, 2 terrain */
int pa_plan(double lat, double lon, double near_m, double far_m, pa_piece *out, int max);     /* how many, -1: more than max */
/* The address of a piece; tiles: OpenFreeMap's, with {z} {x} {y}. 0, or -1 */
int pa_plan_url(const pa_piece *p, const char *tiles, char *out, size_t n);
/* The template out of OpenFreeMap's description of its tiles; only its own server is taken. 0, or -1 */
int pa_plan_tiles(const char *json, char *out, size_t n);
/* malloc'ed */
uint8_t *pa_plan_file(const pa_piece *p, int n, double lat, double lon, double near_m, double far_m, uint32_t when, size_t *size);
#endif
