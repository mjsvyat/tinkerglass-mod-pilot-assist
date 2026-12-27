/* hint.c - pictures of the Antenna Guide, 1920x1080 RGBA: hint 0 the sign alone, 1 right, 2 up, 3 down. SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include "../src/core/scene.h"
static uint32_t PX[PA_W * PA_H];
int main(void) {
    static pa_canvas c = { .px = PX };
    tgf_font f;
    if (tgf_load(&f, "delta.tgf") < 0) { puts("no font"); return 1; }
    const pa_look l = { .ant_rgb = 0x4dff88, .opacity = 0.7f, .size = 1 };
    static const struct { int side, rise, percent; } s[4] = { { 0, 0, 100 }, { 1, 0, 47 }, { 0, 1, 38 }, { 0, -1, 9 } };
    for (int i = 0; i < 4; i++) {
        pa_wipe(&c);
        pa_antenna_draw(&c, s[i].side, s[i].side ? 1 : 0, s[i].rise, s[i].rise ? 1 : 0, &l);
        pa_antenna_sign(&c, &f, s[i].percent, &l);
        char name[32];
        snprintf(name, sizeof name, "hint%d.bgra", i);
        FILE *o = fopen(name, "wb");
        fwrite(PX, 4, PA_W * PA_H, o); fclose(o);
        int out = 0;                                    /* every pixel has to lie in a tile that is sent */
        for (int y = 0; y < PA_H; y++) for (int x = 0; x < PA_W; x++) out += PX[y * PA_W + x] && !c.tile[y / PA_TILE * PA_TW + x / PA_TILE];
        printf("hint %d: %ld px, %d outside the tiles\n", i, c.lit, out);
    }
    return 0;
}
