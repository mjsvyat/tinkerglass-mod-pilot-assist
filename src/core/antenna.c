// SPDX-License-Identifier: AGPL-3.0-or-later
#include "antenna.h"

#include <math.h>

#define FRESH_MS 20000                  /* the drone flies on: an older reading of a direction says nothing */
#define SIGNAL_MS 4500                  /* the levels come in bursts, up to three seconds late */
#define SMOOTH_MS 700.0f
#define FADE_MS 900.0f
#define FACING 20.0f                    /* degrees: that is the right direction already */
#define BETTER 8.0f                     /* percent */
#define FACING_UP 14.0f                 /* the same for up and down */
#define BETTER_UP 5.0f                  /* percent, 3 dB: less than that is only noise */
#define OVER 8.0f                       /* so much above the level it is not weak any more */

static float wrap(float d) { return d - 360 * floorf((d + 180) / 360); }

static int column(float yaw) { return ((int)floorf((wrap(yaw) + 180) / (360.0f / PA_BINS)) + PA_BINS) % PA_BINS; }
static int row(float pitch) { const int r = (int)floorf(pitch / 20 + PA_ROWS / 2.0f); return r < 0 ? 0 : r >= PA_ROWS ? PA_ROWS - 1 : r; }

static void keep(float *v, int64_t *at, int64_t ms, float now) {
    if (!*at || ms - *at > FRESH_MS) *v = now; else *v += (now - *v) * 0.3f;
    *at = ms;
}

void pa_antenna_signal(pa_antenna *a, int64_t ms, pa_gaze head, int percent) {
    const float v = (float)(percent < 0 ? 0 : percent > 100 ? 100 : percent);
    if (!a->ms || ms - a->ms > SIGNAL_MS) a->now = v;
    else a->now += (v - a->now) * (1 - expf(-(float)(ms - a->ms) / SMOOTH_MS));
    a->ms = ms;
    const int b = column(head.yaw), r = row(head.pitch);
    keep(&a->bin[b], &a->bin_ms[b], ms, v);
    keep(&a->cell[r][b], &a->cell_ms[r][b], ms, v);
}

/* Shows a hint, or lets it fade. The other way only once this one has faded away. free: so far off either way is right */
static void ease(int *way, float *show, float off, float facing, float free, int want, float step) {
    const int to_way = off < 0 ? -1 : 1, turned = want && *way && to_way != *way && *show > 0.02f && fabsf(off) < free;
    if (want && !turned && *show <= 0.02f) *way = to_way;
    const float to = want && !turned ? fminf(1, 0.35f + (fabsf(off) - facing) / 60) : 0;
    *show += fmaxf(-step, fminf(step, to - *show));
}

void pa_antenna_aim(pa_antenna *a, int64_t ms, pa_gaze head, int level, const pa_gaze *toward, int always) {
    const float step = (a->aim_ms ? (float)(ms - a->aim_ms) : 0) / FADE_MS;
    const int live = a->ms && ms - a->ms <= SIGNAL_MS;
    a->aim_ms = ms;
    a->best = 0;
    if (!live || a->now > (float)level + OVER) a->weak = 0; else if (a->now < (float)level) a->weak = 1;
    const int wanted = live && (a->weak || always);
    float off = 0, up = 0;
    int known = 0, high = 0;
    if (toward) { off = wrap(toward->yaw - head.yaw); up = toward->pitch - head.pitch; known = high = 1; }
    else {
        for (int i = 0; i < PA_BINS; i++) {
            if (!a->bin_ms[i] || ms - a->bin_ms[i] > FRESH_MS || a->bin[i] <= a->best) continue;
            a->best = a->bin[i];
            off = wrap(((float)i + 0.5f) * (360.0f / PA_BINS) - 180 - head.yaw);
            known = a->bin[i] > a->now + (always ? BETTER / 4 : BETTER);
        }
        /* up or down: only what was heard on this side, or it would be the side that makes the difference */
        float best = a->now + BETTER_UP;
        const int here = column(head.yaw);
        for (int r = 0; r < PA_ROWS; r++) for (int k = -1; k <= 1; k++) {
            const int i = (here + k + PA_BINS) % PA_BINS;
            if (!a->cell_ms[r][i] || ms - a->cell_ms[r][i] > FRESH_MS || a->cell[r][i] <= best) continue;
            best = a->cell[r][i];
            up = (float)(r - PA_ROWS / 2) * 20 - head.pitch;
            high = 1;
        }
    }
    const int side = wanted && known && fabsf(off) > FACING;
    ease(&a->side, &a->show, off, FACING, 150, side, step);
    ease(&a->rise, &a->lift, up, FACING_UP, 180, wanted && high && !side && fabsf(up) > FACING_UP, step);
}
