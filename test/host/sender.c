/* sender.c - plays dji_glasses for the PC: tap.c itself, fed with a made-up flight in real time.
 * sender SECONDS FROM: the flight from second FROM on; then the link is gone. sender view: a double tap opens Real View for
 * 3 s, another one closes it. sender signal SECONDS: only the picture's signal. SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdarg.h>
static int passed;
static int stock(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return ++passed; }
static void *fake_dlsym(void *h, const char *n) { (void)h; (void)n; union { int (*f)(void *, void *, void *); void *p; } u = { stock }; return u.p; }
#define dlsym fake_dlsym
#include "../../src/tap.c"
#undef dlsym
/* the AR service needs a second after pilotd gave it back */
static int ar_ready(void) { static int n; return access("ar.stopped", F_OK) ? ++n > 15 : (n = 0); }
/* every message of the simulator goes through the tap instead of into the parser */
static int through(void *o, const uint8_t *d, size_t len, int64_t ms, void *out) {
    (void)o; (void)ms; (void)out;
    uint8_t b[600] = { 0 }; osd_msg *m = (osd_msg *)b; m->len = (uint32_t)len; memcpy(m->data, d, len);
    return DisplayPortProcess(NULL, m, NULL) < 0;
}
#include "../../src/core/osd.h"
#define pa_osd_feed(o, d, l, ms, out) through(o, d, l, ms, out)
#include "../sim.h"
static void quiet(char level, const char *who, const char *fmt, ...) { (void)who; (void)level; va_list a; va_start(a, fmt); vprintf(fmt, a); va_end(a); puts(""); }
int main(int argc, char **argv) {
    static sim_link L; tg_host h = { 0 };
    const double secs = argc > 1 ? atof(argv[1]) : 15, from = argc > 2 ? atof(argv[2]) : 0;
    h.log = quiet;
    tg_mod_init(&h);
    if (argc > 1 && !strcmp(argv[1], "view")) {
#define PUSH(s, r) _ZN10VstManager16pushVstStateToEWE20LIVEVIEW_VST_STATE_t19VST_SWITCH_RESULT_E(NULL, s, r)
        _ZN16VirtualLvManager32triggerVirtualToggleRequestByIMUEv(NULL);
        _ZN16VirtualLvManager32triggerVirtualToggleRequestByIMUEv(NULL);       /* an impatient second tap */
        printf("sender: tapped twice, DJI's toggle called %d times so far\n", passed); fflush(stdout);
        sleep(6);
        printf("sender: and %d times now\n", passed);
        PUSH(0, 2); PUSH(1, 0); puts("sender: Real View is open"); fflush(stdout); sleep(3);
        PUSH(1, 2); usleep(300000); PUSH(0, 0); puts("sender: closed"); fflush(stdout);
        return 0;
    }
    if (argc > 2 && !strcmp(argv[1], "signal")) {                /* the head of head_stub.c turns; the signal is best at 90 */
        for (int i = 0; i < atoi(argv[2]) * 5; i++, usleep(200000)) {
            struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t);
            double off = (double)(((long long)t.tv_sec * 1000 + t.tv_nsec / 1000000) % 36000) / 100 - 90;
            if (off > 180) off = 360 - off;
            eventTrackSetHDSignalPersent((unsigned)(60 - 40 * (off < 0 ? -off : off) / 180));
        }
        printf("sender: %d readings of the signal, all handed on\n", passed);
        return 0;
    }
    sim_open(&L, 1);
    for (int i = 0; i < secs * 12.5; i++) { truth w; pa_sample s; circuit(from + i * 0.08, &w); sim_picture(&L, i * 80, &w, &s); usleep(80000); }
    printf("sender: %d messages, all handed on to DJI's function\n", passed);
    return 0;
}
