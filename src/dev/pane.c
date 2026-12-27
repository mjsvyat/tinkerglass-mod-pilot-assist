// SPDX-License-Identifier: AGPL-3.0-or-later
#include "pane.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/system_properties.h>
#include <unistd.h>

#include "../app.h"
#include "tgc.h"

#define LOG(level, ...) tgc_log(level, PA_ID, __VA_ARGS__)

/* ---- DJI's AR service ---------------------------------------------------- */

#define SWITCH "dji.arhome_service"
#define STATE "init.svc.dji_arhome"

int pa_ar_on(void) {
    char on[PROP_VALUE_MAX] = "";
    return __system_property_get(SWITCH, on) > 0 && strcmp(on, "0");
}

int pa_ar_stop(void) {
    char on[PROP_VALUE_MAX] = "", now[PROP_VALUE_MAX] = "";
    if (__system_property_get(SWITCH, on) <= 0) { LOG('E', "cannot tell whether DJI's AR service runs"); return -1; }
    const int ran = strcmp(on, "0") != 0;
    if (ran && __system_property_set(SWITCH, "0") != 0) { LOG('E', "cannot stop DJI's AR service"); return -1; }
    for (int i = 0; i < 250; i++) {
        if (__system_property_get(STATE, now) > 0 && !strcmp(now, "stopped")) return ran;
        tgc_sleep_ms(20);
    }
    LOG('E', "DJI's AR service does not stop");
    if (ran) pa_ar_start();
    return -1;
}

void pa_ar_start(void) {
    if (__system_property_set(SWITCH, "1") != 0) LOG('E', "cannot start DJI's AR service again: a restart of the goggles does");
}

/* ---- DJI's display library ----------------------------------------------- */

#define GFX1 6
#define BY_NUMBER 6
#define ARGB8 20015
#define FRAME_SIZE 0x330
#define FRAME(type, f, at) (*(type *)(void *)((uint8_t *)(f) + (at)))
enum { F_MEM = 0x20, F_FORMAT = 0x28, F_W = 0x38, F_H = 0x3c, F_STRIDE = 0x40, F_ROWS = 0x4c, F_BYTES = 0x50, F_PLANES = 0xb0 };

typedef struct { const char *name; void *attach, *detach, *rsv; } device;
typedef int back_fn(void *, int8_t, void *, void *);
typedef struct __attribute__((packed)) { uint8_t enable, whole, pre, pad0; uint32_t whole_value; uint8_t alg, order, pad1[2]; uint32_t pos; int32_t x, y; } blending;

static struct {
    int (*initialize)(device *);
    int (*device_open)(const char *, void *, void **);
    int (*device_start)(void *, void *);
    int (*mem_alloc)(void *, void **, uint32_t, uint32_t, uint32_t, uint32_t);
    int (*mem_map)(void *, void **);
    int (*display_open)(void *, void **, uint8_t);
    int (*display_aquire_plane)(void *, uint8_t, int8_t *);
    int (*display_release_plane)(void *, int8_t);
    int (*display_register_frame_cycle_callback)(void *, int8_t, back_fn *, void *);
    int (*display_push_frame)(void *, int8_t, void *);
    int (*display_plane_blending_set)(void *, int8_t, void *);
} H;

static int hal(void) {
    static device all[3] = { { .name = "/dev/ion0" }, { .name = "/dev/dji_display" } };
    static int started;
    if (started) return 0;
    void *lib = dlopen("libduml_hal.so", RTLD_NOW | RTLD_GLOBAL);
    if (!lib) { LOG('E', "no display library: %s", dlerror()); return -1; }
#define GET(to, name) do { if (!(*(void **)(void *)&(to) = dlsym(lib, name))) { LOG('E', "the display library has no %s", name); return -1; } } while (0)
#define CALL(name) GET(H.name, "duss_hal_" #name)
    CALL(initialize); CALL(device_open); CALL(device_start); CALL(mem_alloc); CALL(mem_map); CALL(display_open); CALL(display_aquire_plane);
    CALL(display_release_plane); CALL(display_register_frame_cycle_callback); CALL(display_push_frame); CALL(display_plane_blending_set);
    GET(all[0].attach, "duss_hal_attach_ion_mem"); GET(all[0].detach, "duss_hal_detach_ion_mem");
    GET(all[1].attach, "duss_hal_attach_disp"); GET(all[1].detach, "duss_hal_detach_disp");
    const int r = H.initialize(all);
    if (r) { LOG('E', "the display library does not start: %d", r); return -1; }
    started = 1;
    return 0;
}

/* ---- the layer: three buffers that take turns, of which only the changed tiles are written ---- */

#define BUFFERS 3
#define STRIDE (PA_W * 4)

static void *g_ion, *g_dev, *g_disp;
static int8_t g_plane = -1;
static int g_place;
static struct { void *desc; uint8_t *at, tile[PA_TW * PA_TH]; unsigned turn; } g_buf[BUFFERS];
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static unsigned g_turns, g_pushed, g_refused;

static void lines_out(const void *at, size_t n) {
#ifdef __aarch64__
    for (uintptr_t p = (uintptr_t)at & ~(uintptr_t)63; p < (uintptr_t)at + n; p += 64) __asm__ volatile("dc cvac, %0" :: "r"(p) : "memory");
#else
    (void)at; (void)n;
#endif
}
static void lines_done(void) {
#ifdef __aarch64__
    __asm__ volatile("dsb sy" ::: "memory");
#endif
}

/* The display is done with a frame and with those before it */
static int back(void *inst, int8_t plane, void *frame, void *user) {
    (void)inst; (void)plane; (void)user;
    unsigned turn = 0;
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < BUFFERS; i++) if (g_buf[i].desc == frame) turn = g_buf[i].turn;
    for (int i = 0; i < BUFFERS; i++) if (g_buf[i].turn <= turn) g_buf[i].turn = 0;
    pthread_mutex_unlock(&g_mu);
    return 0;
}

/* What the display says about a layer after this word; NULL: nothing */
static const char *about(const char *layer, const char *word) {
    static char text[8192];
    const int f = open("/proc/display/plane", O_RDONLY | O_CLOEXEC);
    if (f < 0) return NULL;
    const ssize_t n = read(f, text, sizeof text - 1);
    close(f);
    if (n <= 0) return NULL;
    text[n] = 0;
    const char *at = strstr(text, layer), *next = at ? strstr(at + strlen(layer), "plane ") : NULL, *is = at ? strstr(at, word) : NULL;
    return is && (!next || is < next) ? is + strlen(word) : NULL;
}

int pa_pane_others(void) {
    const char *is = g_plane < 0 ? about("plane 6 -", "status") : NULL;
    is = is ? strstr(is, "user ") : NULL;
    return is && !strncmp(is, "user enabled", 12);
}

/* DJI's menus are at 2 and this at 1; when its AR service was started again they are at 1, then this goes to 2: two layers at one place
 * and the display drops one (Whoop Gates' panel.h) */
static int place(void) {
    const char *order = about("plane 5 -", "order: ");
    const int menus = order ? atoi(order) : 0;
    return menus && menus != 2 ? 2 : 1;
}

void pa_pane_place(void) {
    const int at = place();
    if (g_plane < 0 || at == g_place) return;
    blending b = { .enable = 1, .whole_value = 255, .order = (uint8_t)at };
    const int r = H.display_plane_blending_set(g_disp, g_plane, &b);
    if (r) LOG('E', "the overlay cannot be at place %d: %d", at, r);
    else { g_place = at; LOG('I', "the overlay is at place %d", at); }
}

static int buffer(int i) {
    const uint32_t size = STRIDE * PA_H;
    void *at = NULL;
    if (g_buf[i].desc) { memset(g_buf[i].at, 0, size); }
    else {
        void *d = calloc(1, FRAME_SIZE);
        if (!d) return -1;
        int r = H.mem_alloc(g_ion, &FRAME(void *, d, F_MEM), size, 0x80, 0, 0);
        if (!r) r = H.mem_map(FRAME(void *, d, F_MEM), &at);
        if (r || !at) { LOG('E', "no memory for the overlay: %d", r); free(d); return -1; }
        FRAME(uint32_t, d, F_FORMAT) = ARGB8;
        FRAME(uint32_t, d, F_W) = PA_W;
        FRAME(uint32_t, d, F_H) = FRAME(uint32_t, d, F_ROWS) = PA_H;
        FRAME(uint32_t, d, F_STRIDE) = STRIDE;
        FRAME(uint32_t, d, F_BYTES) = size;
        FRAME(uint32_t, d, F_PLANES) = 1;
        g_buf[i].desc = d; g_buf[i].at = at;
        memset(at, 0, size);
    }
    lines_out(g_buf[i].at, size);
    lines_done();
    memset(g_buf[i].tile, 0, sizeof g_buf[i].tile);
    g_buf[i].turn = 0;
    return 0;
}

int pa_pane_open(void) {
    uint32_t none = 0;
    int r = 0;
    if (g_plane >= 0) return 0;
    if (hal() < 0) return -1;
    if (!g_ion) { r = H.device_open("/dev/ion0", &none, &g_ion); if (!r) r = H.device_start(g_ion, &none); }
    if (r) { LOG('E', "no display memory: %d", r); return -1; }
    for (int i = 0; i < BUFFERS; i++) if (buffer(i) < 0) return -1;
    if (!g_disp) { r = H.device_open("/dev/dji_display", &none, &g_dev); if (!r) r = H.display_open(g_dev, &g_disp, 0); }
    if (r) { LOG('E', "the display does not open: %d", r); return -1; }
    int8_t plane = GFX1;
    r = H.display_aquire_plane(g_disp, BY_NUMBER, &plane);
    static int told;
    if (r) { if (!told++) LOG('W', "another mod has the overlay layer: %d", r); return -1; }
    told = 0;
    g_plane = plane;
    g_place = 0;
    if (plane == GFX1) {
        pa_pane_place();
        r = g_place ? H.display_register_frame_cycle_callback(g_disp, g_plane, back, NULL) : -1;
    }
    if (plane != GFX1 || r) { LOG('E', "the overlay layer cannot be set up: %d, layer %d", r, plane); pa_pane_close(); return -1; }
    return 0;
}

int pa_pane_show(const pa_canvas *c) {
    if (g_plane < 0) return -1;
    int i = 0;
    pthread_mutex_lock(&g_mu);
    for (int k = 1; k < BUFFERS; k++) if (g_buf[k].turn < g_buf[i].turn) i = k;
    g_buf[i].turn = ++g_turns;
    pthread_mutex_unlock(&g_mu);
    pa_box b;
    for (int k = 0; pa_tiles_run(g_buf[i].tile, c->tile, &k, &b);)
        for (int y = b.y0; y < b.y1; y++) {
            uint8_t *to = g_buf[i].at + (size_t)y * STRIDE + (size_t)b.x0 * 4;
            memcpy(to, c->px + (size_t)y * PA_W + b.x0, (size_t)(b.x1 - b.x0) * 4);
            lines_out(to, (size_t)(b.x1 - b.x0) * 4);
        }
    lines_done();
    memcpy(g_buf[i].tile, c->tile, sizeof g_buf[i].tile);
    const int r = H.display_push_frame(g_disp, g_plane, g_buf[i].desc);
    if (!r) { if (!g_pushed++) LOG('I', "the overlay shows"); return 0; }
    if (g_refused++ % 250 == 0) LOG('E', "the display refuses the overlay: %d", r);
    pthread_mutex_lock(&g_mu);
    g_buf[i].turn = 0;
    pthread_mutex_unlock(&g_mu);
    return -1;
}

/* Memory and display stay open until the process ends: closing them crashes in DJI's library (Whoop Gates' hal.h) */
void pa_pane_close(void) {
    if (g_plane >= 0) H.display_release_plane(g_disp, g_plane);
    if (g_plane >= 0) LOG('I', "the overlay is closed: %u shown, %u refused", g_pushed, g_refused);
    g_plane = -1;
}
