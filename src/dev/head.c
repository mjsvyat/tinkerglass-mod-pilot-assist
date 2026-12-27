// SPDX-License-Identifier: AGPL-3.0-or-later
#include "head.h"

#include "../app.h"
#include "tg_hub.h"
#include "tgc.h"

static int g_fd = -1, g_told;
static int64_t g_again, g_at;
static float g_yaw, g_pitch, g_roll;

void pa_head_close(void) {
    tg_hub_close(g_fd);
    g_fd = -1; g_at = g_again = 0;
}

int pa_head_read(int64_t now, float *yaw, float *pitch, float *roll) {
    if (g_fd < 0) {
        int st;
        if (now < g_again) return 0;
        g_again = now + 2000;
        g_fd = tg_hub_open(PA_ID, NULL, &st);
        if (g_fd >= 0 && (st = tg_hub_subscribe(g_fd, TG_HUB_TOPIC_IMU)) != TG_HUB_OK) { tg_hub_close(g_fd); g_fd = -1; }
        if (g_fd < 0) { if (!g_told++) tgc_log('W', PA_ID, "no head sensor: %s", tg_hub_strerror(st)); return 0; }
    }
    tg_hub_msg m;
    for (int i = 0; i < 100; i++) {             /* what has come since the last picture; the newest counts */
        const int got = tg_hub_recv(g_fd, &m, 0);
        if (got < 0) { pa_head_close(); g_again = now + 2000; return 0; }
        if (!got) break;
        if (m.hdr.type != TG_HUB_SAMPLE || m.hdr.topic != TG_HUB_TOPIC_IMU) continue;
        tg_hub_imu_ypr(&m.u.imu, &g_yaw, &g_pitch, &g_roll);
        g_at = now;
    }
    if (!g_at || now - g_at > 300) return 0;
    *yaw = g_yaw; *pitch = g_pitch; *roll = g_roll;
    return 1;
}
