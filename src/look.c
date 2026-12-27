// SPDX-License-Identifier: AGPL-3.0-or-later
#include "look.h"

#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "tgc.h"

static const char *get(const char *key) {
    static char v[TGC_CFG_VALUE];
    if (tgc_cfg_get(PA_ID, key, v, sizeof v) < 0) v[0] = 0;
    return v;
}

static uint32_t colour(const char *key) {
    static const struct { const char *name; uint32_t rgb; } all[] = {
        { "Cyan", 0x22e6ff }, { "Green", 0x3dff7a }, { "Yellow", 0xffe13d }, { "Orange", 0xff9a2e },
        { "Red", 0xff4040 }, { "Magenta", 0xff4fd8 }, { "White", 0xffffff },
    };
    const char *v = get(key);
    for (size_t i = 0; i < sizeof all / sizeof *all; i++) if (!strcmp(v, all[i].name)) return all[i].rgb;
    return 0xffffff;
}

static int one_of(const char *key, const char *const *names, int n, int other) {
    const char *v = get(key);
    for (int i = 0; i < n; i++) if (!strcmp(v, names[i])) return i;
    return other;
}

void pa_look_load(pa_look *l, int *font) {
    static const char *const sizes[] = { "Small", "Medium", "Large" }, *const corners[] = { "Top Left", "Top Right", "Bottom Left", "Bottom Right" };
    static const char *const lengths[] = { "30 s", "1 min", "2 min", "5 min" }, *const lenses[] = { "O4 16:9", "O4 4:3" };
    static const float scale[] = { 0.7f, 1, 1.5f };
    static const int seconds[] = { 30, 60, 120, 300 };
    memset(l, 0, sizeof *l);
    l->crash_on = get("crash_on")[0] == '1';
    l->trail_on = get("trail_on")[0] == '1';
    l->room = get("room_test")[0] == '1';
    l->gps = get("gps")[0] != '0';
    l->ant_on = get("ant_on")[0] == '1';
    l->ant_test = get("ant_test")[0] == '1';
    l->ant_level = atoi(get("ant_level"));
    l->ant_rgb = colour("ant_color");
    l->crash_rgb = colour("crash_color");
    l->trail_rgb = colour("trail_color");
    l->opacity = (float)atoi(get("opacity")) / 100;
    l->center_dim = (float)atoi(get("center_dim")) / 100;
    *font = one_of("size", sizes, 3, 1);
    l->size = scale[*font];
    l->corner = one_of("position", corners, 4, 0);
    l->trail_s = seconds[one_of("trail_length", lengths, 4, 2)];
    l->tilt = (float)atoi(get("camera_angle"));
    l->four_three = one_of("lens", lenses, 2, 0);
}
