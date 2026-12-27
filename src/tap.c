/*
 * tap.c - runs inside dji_glasses: hands a copy of the flight controller's OSD text to pilotd.
 *
 * dji_glasses gives every DisplayPort message to DisplayPortProcess (libapp_util.so); this library is
 * preloaded before it, so the call lands here first and goes on to DJI's function (or the next mod's)
 * unchanged. Nothing is calculated, written or waited for here: one datagram that is dropped when
 * nobody takes it. The entry point and the message's layout were found by evan-zubov's HUD mod (NOTICE).
 *
 * The second thing: DJI's double tap, which opens Real View. To switch, VstManager asks DJI's AR service and waits for its answer
 * for ever; while pilotd draws, that service is stopped, and Real View would not open again until the UI is restarted. So a tap in
 * that time goes to pilotd first, and to DJI once the service runs again, from a thread of its own.
 * VstManager's functions were found by tinkerglass's core.display and Analog (NOTICE).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "app.h"
#include "tg.h"
#include "tg_contract.h"

TG_MOD(PA_ID);

typedef struct __attribute__((packed)) {
    uint32_t msg_id;
    uint16_t dst_machine, dst_host, attrib, pad0, seq, pad1;
    uint32_t len;
    uint8_t data[];
} osd_msg;
_Static_assert(sizeof(osd_msg) == 0x14, "DJI's message header");
_Static_assert(offsetof(pa_packet, data) == PA_PACKET_HEAD, "the packet's head");

typedef int process_fn(void *, void *, void *);

static int g_socket = -1;
static struct sockaddr_un g_to;
static socklen_t g_to_len;

/* 0, or -1: pilotd does not run (or is far behind) */
static int hand(unsigned magic, const void *data, uint32_t len) {
    const int s = __atomic_load_n(&g_socket, __ATOMIC_ACQUIRE);
    if (s < 0 || !len || len > PA_PAYLOAD) return -1;
    pa_packet p;
    struct timespec t;
    clock_gettime(CLOCK_BOOTTIME, &t);    /* as tgc_mono_ms, which pilotd uses: the two clocks part when the goggles sleep */
    p.magic = magic; p.len = len; p.ms = (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
    memcpy(p.data, data, len);
    const int kept = errno;
    const ssize_t n = sendto(s, &p, PA_PACKET_HEAD + len, MSG_DONTWAIT | MSG_NOSIGNAL, (const struct sockaddr *)&g_to, g_to_len);
    errno = kept;
    return n < 0 ? -1 : 0;
}

static void pass_on(const osd_msg *m) { if (m) hand(PA_MAGIC, m->data, m->len); }

__attribute__((visibility("default"))) int DisplayPortProcess(void *client, void *msg, void *user) {
    static process_fn *real;
    process_fn *fn = __atomic_load_n(&real, __ATOMIC_ACQUIRE);
    if (!fn) {
        fn = (process_fn *)dlsym(RTLD_NEXT, "DisplayPortProcess");
        __atomic_store_n(&real, fn, __ATOMIC_RELEASE);
    }
    pass_on(msg);
    return fn ? fn(client, msg, user) : 0;
}

/* DJI's HdvtManager notes the signal of the picture here, percent, each time the radio tells it */
typedef void signal_fn(unsigned);
__attribute__((visibility("default"))) void eventTrackSetHDSignalPersent(unsigned percent) {
    static signal_fn *real;
    signal_fn *fn = __atomic_load_n(&real, __ATOMIC_ACQUIRE);
    if (!fn) {
        fn = (signal_fn *)dlsym(RTLD_NEXT, "eventTrackSetHDSignalPersent");
        __atomic_store_n(&real, fn, __ATOMIC_RELEASE);
    }
    const uint8_t v = (uint8_t)percent;
    if (v <= 100) hand(PA_MAGIC_SIGNAL, &v, 1);
    if (fn) fn(percent);
}

/* ---- DJI's Real View ----------------------------------------------------- */

#define AR_NAME "dji_arhome"
#define AR_WAIT_MS 6000
#define AR_SETTLE_MS 400                /* it answers some 10 ms after it has its command file */

typedef void toggle_fn(void *);
typedef struct { toggle_fn *real; void *self; } tap;
static const tg_host *H;
static int g_tapped;                    /* a tap waits: another one is dropped */

#ifdef TG_HOST
static int ar_ready(void);              /* the test's */
#else
/* DJI's AR service can answer: it has its command file open. That init calls it running says too little: until then it takes
 * between 0.7 and 1 s, and a switch of the cameras that gets no answer hangs until the UI is restarted. */
static int ar_ready(void) {
    char path[300], b[64];
    struct dirent *e;
    int pid = 0, ready = 0;
    DIR *d = opendir("/proc");
    while (d && !pid && (e = readdir(d))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        snprintf(path, sizeof path, "/proc/%s/comm", e->d_name);
        const int f = open(path, O_RDONLY | O_CLOEXEC);
        const ssize_t n = f < 0 ? 0 : read(f, b, sizeof b - 1);
        if (f >= 0) close(f);
        if (n > 0) { b[n] = 0; if (!strcmp(b, AR_NAME "\n")) pid = atoi(e->d_name); }
    }
    if (d) closedir(d);
    if (!pid) return 0;
    snprintf(path, sizeof path, "/proc/%d/fd", pid);
    d = opendir(path);
    while (d && !ready && (e = readdir(d))) {
        const ssize_t n = readlinkat(dirfd(d), e->d_name, b, sizeof b - 1);
        if (n > 0) { b[n] = 0; ready = !strcmp(b, "/tmp/ewplatform-cmd-" AR_NAME); }
    }
    if (d) closedir(d);
    return ready;
}
#endif

static void sleep_ms(int ms) {
    struct timespec t = { ms / 1000, ms % 1000 * 1000000L };
    while (nanosleep(&t, &t) < 0 && errno == EINTR) { }
}

static void *later(void *at) {
    const tap t = *(tap *)at;
    int ms = 0;
    sleep_ms(150);                      /* pilotd may just be stopping the service: by now it knows of the tap */
    if (!ar_ready()) {
        while (ms < AR_WAIT_MS && !ar_ready()) { sleep_ms(50); ms += 50; }
        sleep_ms(AR_SETTLE_MS);
    }
    if (ar_ready()) { TG_LOG(H, TG_INFO, "double tap: DJI's AR service was ready after %d ms", ms); t.real(t.self); }
    else TG_LOG(H, TG_WARN, "double tap dropped: DJI's AR service does not start, the cameras would hang");
    __atomic_store_n(&g_tapped, 0, __ATOMIC_RELEASE);
    return NULL;
}

static void tapped(toggle_fn *real, void *self, int pip) {
    static tap t;
    const uint8_t ask[2] = { PA_VIEW_ASKED, (uint8_t)pip };
    if (!real || __atomic_exchange_n(&g_tapped, 1, __ATOMIC_ACQ_REL)) return;
    if (hand(PA_MAGIC_VIEW, ask, sizeof ask) == 0) {
        t = (tap){ real, self };
        pthread_t th;
        if (!pthread_create(&th, NULL, later, &t)) { pthread_detach(th); return; }
    }
    __atomic_store_n(&g_tapped, 0, __ATOMIC_RELEASE);
    real(self);                         /* pilotd does not run: DJI's own way */
}

#define NEXT(type, name) ({ static type *f; if (!f) f = (type *)dlsym(RTLD_NEXT, name); f; })

/* VirtualLvManager::triggerVirtualToggleRequestByIMU(): Real View with the drone's picture in a corner */
__attribute__((visibility("default"))) void _ZN16VirtualLvManager32triggerVirtualToggleRequestByIMUEv(void *self) {
    tapped(NEXT(toggle_fn, "_ZN16VirtualLvManager32triggerVirtualToggleRequestByIMUEv"), self, 1);
}

/* VstManager::triggerNormalVstToggleRequest(): the cameras alone */
__attribute__((visibility("default"))) void _ZN10VstManager29triggerNormalVstToggleRequestEv(void *self) {
    tapped(NEXT(toggle_fn, "_ZN10VstManager29triggerNormalVstToggleRequestEv"), self, 0);
}

static void view_file(int open) {       /* on flash: only when it changes */
    static int is = -1;
    const char *root = getenv("TG_RUN_ROOT");
    char path[256];
    if (open == is) return;
    is = open;
    const int kept = errno, n = snprintf(path, sizeof path, "%s/" PA_ID "/" PA_VIEW, root && *root ? root : TG_PATH_RUN);
    if (n > 0 && (size_t)n < sizeof path) {
        if (!open) unlink(path);
        else { const int f = creat(path, 0644); if (f >= 0) close(f); }
    }
    errno = kept;
}

/* VstManager::pushVstStateToEW(LIVEVIEW_VST_STATE_t, VST_SWITCH_RESULT_E) */
typedef long push_fn(void *, int, int);
__attribute__((visibility("default"))) long _ZN10VstManager16pushVstStateToEWE20LIVEVIEW_VST_STATE_t19VST_SWITCH_RESULT_E(void *self, int state, int result) {
    push_fn *real = NEXT(push_fn, "_ZN10VstManager16pushVstStateToEWE20LIVEVIEW_VST_STATE_t19VST_SWITCH_RESULT_E");
    const uint8_t told[3] = { PA_VIEW_STATE, state != 0, (uint8_t)result };
    view_file(state && result != PA_VIEW_SWITCHING);
    hand(PA_MAGIC_VIEW, told, sizeof told);
    return real ? real(self, state, result) : 0;
}

__attribute__((visibility("default"))) int tg_mod_init(const tg_host *h) {
    H = h;
    view_file(0);                               /* a UI that starts has it closed */
    if (!dlsym(RTLD_NEXT, "DisplayPortProcess")) {
        TG_LOG(h, TG_WARN, "DisplayPortProcess not found: no OSD to read on this firmware");
        return 0;                               /* the UI starts all the same */
    }
    const int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (s < 0) { TG_LOG(h, TG_WARN, "no socket: %s", strerror(errno)); return 0; }
    g_to.sun_family = AF_UNIX;
    memcpy(g_to.sun_path, PA_SOCKET, sizeof PA_SOCKET - 1);
    g_to_len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + sizeof PA_SOCKET - 1);
    __atomic_store_n(&g_socket, s, __ATOMIC_RELEASE);
    TG_LOG(h, TG_INFO, "ready");
    return 0;
}
