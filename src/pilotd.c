/*
 * pilotd.c - Pilot Assist's own process: takes the OSD text from tap.c, works out the flight and draws over the video.
 *
 *   pilotd toggle    the switch on the mod's page: stops the running one, else runs
 *   pilotd run|stop
 *
 * Two processes: the first only waits for the second, which does all the work. Whatever happens to that one, the first
 * gives the overlay layer back to DJI's AR service. The video and DJI's own OSD never pass through either.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "app.h"
#include "core/antenna.h"
#include "core/level.h"
#include "core/scene.h"
#include "core/words.h"
#include "tongue.h"
#include "dev/head.h"
#include "dev/pane.h"
#include "dev/place.h"
#include "dev/radio.h"
#include "look.h"
#include "marks.h"
#include "tg_status.h"
#include "tgc.h"

#define LOG(level, ...) tgc_log(level, PA_ID, __VA_ARGS__)
#define FRAME_MS 40             /* 25 pictures a second */
#define ATTITUDE (PA_HEADING | PA_PITCH | PA_ROLL)
#define SLOW_MS 80              /* when the drawing takes more than BUSY_MS of processor time a picture */
#define BUSY_MS 8.0
#define HEAD_MS 20              /* over Real View: a head turns faster than a drone's picture comes */
#define STILL_MS 500            /* without a video: only text, that hardly changes */

/* Both processes'. ours: DJI's AR service is off because of us; view: it runs, for DJI's Real View; 2: that is open;
 * theirs: another mod had stopped it, and we have started it for Real View: afterwards it is stopped again */
static struct { int ours, view, theirs; } *g_both;

static volatile sig_atomic_t g_stop;
static void on_signal(int s) { (void)s; g_stop = 1; }

static const char *in_run(const char *file) {
    static char p[2][PATH_MAX];
    static int k;
    const char *dir = getenv("TG_RUN_DIR");
    k ^= 1;
    return tgc_join(p[k], sizeof p[k], dir && *dir ? dir : ".", file);
}

static const char *ui_busy(void) {
    static char p[PATH_MAX];
    const char *root = getenv("TG_RUN_ROOT");
    return tgc_join(p, sizeof p, root && *root ? root : ".", TG_FILE_UI_BUSY);
}

static void status(const char *tone, const char *value, const char *detail) {
    static char last[400];
    char b[400];
    int n = tg_status_self(b, sizeof b);
    if (n < 0) return;
    snprintf(b + n, sizeof b - (size_t)n, "tone=%s\nvalue=%s\ndetail=%s\n", tone, value, detail);
    if (!strcmp(b, last)) return;               /* run/ is on flash: only what changed */
    snprintf(last, sizeof last, "%s", b);
    tg_status_store(in_run("status"), b);
}

static double cpu_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (double)t.tv_sec * 1000 + t.tv_nsec / 1e6;
}

static int open_socket(void) {
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    memcpy(a.sun_path, PA_SOCKET, sizeof PA_SOCKET - 1);
    const int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (s >= 0 && bind(s, (struct sockaddr *)&a, (socklen_t)(offsetof(struct sockaddr_un, sun_path) + sizeof PA_SOCKET - 1)) == 0) return s;
    LOG('E', "no socket for the OSD: %s", strerror(errno));
    if (s >= 0) close(s);
    return -1;
}

static int changed(const char *path, struct stat *last) {
    struct stat now = { 0 };
    if (path) stat(path, &now);
    const int c = now.st_mtim.tv_sec != last->st_mtim.tv_sec || now.st_mtim.tv_nsec != last->st_mtim.tv_nsec || now.st_ino != last->st_ino;
    *last = now;
    return c;
}

static int load_fonts(tgf_font f[3]) {
    static const char *const names[3] = { "line.tgf", "stat.tgf", "delta.tgf" };
    char exe[PATH_MAX], path[PATH_MAX + 32];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);        /* .../bin/pilotd */
    if (n <= 0) return -1;
    exe[n] = 0;
    for (int k = 0; k < 2; k++) { char *s = strrchr(exe, '/'); if (!s) return -1; *s = 0; }
    for (int i = 0; i < 3; i++) {
        snprintf(path, sizeof path, "%s/assets/%s", exe, names[i]);
        if (tgf_load(&f[i], path) < 0) { LOG('E', "no font %s", path); return -1; }
    }
    return 0;
}

/* ---- DJI's Real View: DJI's AR service has to run from the double tap until Real View is closed. Once Real View is open that service
 * does not use the overlay layer, and we can draw there beside it; while Real View opens or closes the layer is left alone ---- */

#define VIEW_ASKED_MS 12000             /* it does not open after all */
#define VIEW_AFTER_MS 2000              /* closed, until DJI's menus have their layers back */

typedef struct { int open, pip; int64_t back_at; } pa_view; /* back_at: when to take the layer again, 0: not known yet; pip: opened with the drone's picture */

/* ---- The layer. HUD, OverLap, Whoop Gates and PC Display draw there too, one at a time. So it is ours only while there is something to
 * show, and DJI's AR service, which each of them stops, goes on afterwards, unless one of them is there by then ---- */

#define IDLE_MS 30000                   /* the service is not started and stopped with every little hint */

/* The file and the note first: whatever happens from then on, the service is started again */
static int layer_take(void) {
    if (!g_both->ours) {
        tgc_write_str(in_run("arhome.off"), "1\n");
        g_both->ours = 1;
        const int r = pa_ar_stop();
        if (r < 1) { g_both->ours = 0; unlink(in_run("arhome.off")); }
        if (r < 0) return -1;
        static int was = -1;
        if (r != was) LOG('I', "the layer: %s", r ? "DJI's AR service is stopped" : "DJI's AR service was off already, another mod has stopped it");
        was = r;
    }
    return pa_pane_open();
}

static void ar_back(void) {
    if (g_both->ours) pa_ar_start();
    g_both->ours = 0;
    unlink(in_run("arhome.off"));
}

static void layer_give(int *pane) {
    if (*pane) pa_pane_close();
    *pane = 0;
    if (!g_both->ours || pa_pane_others()) return;     /* it found the service off: it starts it no more, so that stays for us */
    ar_back();
    LOG('I', "the layer: nothing to show, DJI's AR service runs again");
}

/* Another mod is done and has started the service under us */
static void layer_check(int *pane) {
    if (g_both->view || (!*pane && !g_both->ours) || !pa_ar_on()) return;
    if (*pane) pa_pane_close();
    *pane = 0;
    g_both->ours = 0;
    unlink(in_run("arhome.off"));
    LOG('I', "the layer: DJI's AR service was started by another mod");
}

/* Real View Wide shows more of the cameras' picture, smaller: its state file names DJI's camera process that carries the mode */
static int in_mod(const char *file, char *b, size_t n) {
    char p[PATH_MAX];
    const char *root = getenv("TG_RUN_ROOT");
    return tg_status_read(tgc_join(p, sizeof p, root && *root ? root : ".", file), b, n);
}

static int wide_view(void) {
    char b[128], mode[16] = "", line[512];
    int pid = 0, there = 0;
    if (in_mod("realview_wide/applied", b, sizeof b) < 0 || sscanf(b, "%d %15s", &pid, mode) != 2 || strcmp(mode, "wide")) return 0;
    snprintf(b, sizeof b, "/proc/%d/maps", pid);
    FILE *f = fopen(b, "re");
    while (f && !there && fgets(line, sizeof line, f)) there = strstr(line, "realview_wide") != NULL;
    if (f) fclose(f);
    return there;
}

/* and it can swap the two pictures: then the cameras are the small one, and nothing of ours fits */
static int swapped_view(const pa_view *v) {
    char b[600];
    return v->pip && in_mod("realview_wide/display.conf", b, sizeof b) >= 0 && strstr(b, "swap = 1");
}

static void lend(pa_view *v, int *pane, int64_t now) {
    if (g_both->view) return;
    if (*pane) pa_pane_close();
    *pane = 0;
    g_both->theirs = !g_both->ours && !pa_ar_on() && !pa_pane_others();
    if (g_both->theirs) pa_ar_start();
    ar_back();
    g_both->view = 1;
    pa_head_close();
    *v = (pa_view){ .back_at = now + VIEW_ASKED_MS };
    LOG('I', "Real View: the layer is DJI's");
}

static void view_told(pa_view *v, int *pane, const pa_packet *k, int64_t now) {
    if (k->data[0] == PA_VIEW_ASKED) {
        if (!g_both->view) lend(v, pane, now);
        else if (!v->open) v->back_at = now + VIEW_ASKED_MS;           /* closed a moment ago, and again */
        if (!v->open) v->pip = k->len > 1 && k->data[1];
        return;
    }
    if (k->data[0] != PA_VIEW_STATE || k->len < 3) return;
    const int open = k->data[1], result = k->data[2];
    if (open || result == PA_VIEW_SWITCHING) lend(v, pane, now);       /* opened in another way than by a tap */
    if (!g_both->view) return;
    v->open = open && result != PA_VIEW_SWITCHING;
    v->back_at = open ? 0 : now + (result == PA_VIEW_SWITCHING ? VIEW_ASKED_MS : VIEW_AFTER_MS);
    g_both->view = v->open ? 2 : 1;
    if (v->open) return;
    if (*pane) pa_pane_close();
    *pane = 0;
    pa_head_close();
}

/* The trial for a room: a column 15 m away, where the pilot looks when the head sensor starts. It has to stay there. */
#define TRIAL_M 15
#define EYES_M 1.6
static int trial(pa_canvas *c, const tgf_font *font, const pa_look *look, int64_t now, int *planted) {
    static float yaw0;
    pa_pose head = { 0 };
    if (!pa_head_read(now, &head.heading, &head.pitch, &head.roll)) return 0;
    if (!*planted) { yaw0 = head.heading; *planted = 1; LOG('I', "Real View: the trial column stands, the head is at pitch %.0f, roll %.0f", (double)head.pitch, (double)head.roll); }
    head.heading -= yaw0;
    return pa_beacon(c, font, &head, (pa_vec){ 0, TRIAL_M, -EYES_M }, 2, pa_t("TEST"), look);
}

static void take_back(pa_view *v, int64_t now) {
    if (!g_both->view || !v->back_at || now < v->back_at) return;
    if (g_both->theirs && pa_ar_stop() < 0) { v->back_at = now + 5000; return; }
    g_both->view = g_both->theirs = 0;
    LOG('I', "Real View is closed");
}

/* How the head sensor's zero lies to north: by hand (Set North) or from a walk */
static pa_north g_north;
static void north_by_hand(int64_t now) {
    static struct stat was;
    static int64_t look_at;
    char b[128], id[64] = "", boot[64] = "";
    double yaw;
    if (now < look_at) return;
    look_at = now + 500;
    if (changed(in_run(PA_NORTH), &was) && tg_status_read(in_run(PA_NORTH), b, sizeof b) >= 0 && sscanf(b, "%lf %63s", &yaw, id) == 2 &&
        tg_status_read("/proc/sys/kernel/random/boot_id", boot, sizeof boot) >= 0 && !strncmp(id, boot, strlen(id))) { const int64_t ago = (int64_t)(time(NULL) - was.st_mtime) * 1000; pa_north_set(&g_north, now - (ago > 0 && ago < 3600000 ? ago : 0), (float)yaw, 0); LOG('I', "north is set by hand"); }
}

#define SIGNAL_MS 4500
#define GONE_MS 60000                   /* so long the hint goes on after the link is lost */

/* The goggles' own GPS. Everybody asks here: a fix is fresh only once */
static struct { pa_fix fix, was; pa_vec by; unsigned n; int off; } g_here;       /* off: the place he stood at was off by this much */
static int here(int64_t now) {
    static pa_settle settle;
    int fresh = 0;
    const int placed = pa_place_read(now, &g_here.fix, &fresh);
    if (fresh) g_here.n++;
    if (fresh && pa_settle_fix(&settle, g_here.fix.lat, g_here.fix.lon, &g_here.was, &g_here.by)) g_here.off = 1;
    return placed;
}

/* A place marked by hand while the GPS held a wrong one goes along. 1: a marker was moved */
static int settle_marks(pa_marks *m) {
    int moved = 0;
    if (!g_here.off) return 0;
    g_here.off = 0;
    for (int i = 0; i < m->n; i++) {
        pa_mark *k = &m->m[i];
        if (k->kind != PA_SPOT || k->lat != g_here.was.lat || k->lon != g_here.was.lon) continue;
        k->lat += (int32_t)lrint(g_here.by.n / 0.0111319491);
        k->lon += (int32_t)lrint(g_here.by.e / 0.0111319491 / cos(k->lat * 1e-7 * M_PI / 180));
        moved = 1;
    }
    return moved;
}

#define NEAR_M 15.0             /* so near he looks around, and his way tells little about north */
static int g_near;

/* Where he stands, and what his way there tells about north */
static int stands(int64_t now, int turned, float yaw, pa_fix *me) {
    static pa_walker w;
    static unsigned seen;
    const int placed = here(now), fresh = seen != g_here.n;
    const pa_fix fix = g_here.fix;
    seen = g_here.n;
    if (turned) pa_north_look(&g_north, yaw);
    if (!placed) { w.have = 0; return 0; }
    if (fresh || !w.have) pa_walker_fix(&w, now, fix.lat, fix.lon);
    if (g_near && g_north.weight) g_north.have = 0;
    else if (fresh && turned && pa_north_walk(&g_north, now, fix.lat, fix.lon)) LOG('I', "north from a walk, the %d. time, offset %.0f, it creeps %.1f degrees a minute", g_north.weight, g_north.offset, g_north.rate);
    *me = fix;
    return pa_walker_at(&w, now, &me->lat, &me->lon);
}

/* The antennas' levels go to the hint with the direction the head had then. test: they are written down, for a walk with the drone */
static void hear(pa_antenna *a, int64_t now, int percent, int test, int64_t *heard) {
    static struct { int64_t ms; float yaw, pitch; } was[100];          /* five seconds of the head */
    static unsigned at;
    static FILE *log;
    float yaw, pitch, roll;
    pa_level l[16];
    if (pa_head_read(now, &yaw, &pitch, &roll) && now - was[(at + 99) % 100].ms >= 50) { was[at].ms = now; was[at].yaw = yaw; was[at].pitch = pitch; at = (at + 1) % 100; }
    const int n = pa_radio_read(now, l, 16);
    if (!test && log) { fclose(log); log = NULL; }
    for (int i = 0; i < n; i++) {
        int k = 0;
        for (int j = 1; j < 100; j++) if (was[j].ms && llabs(was[j].ms - l[i].ms) < llabs(was[k].ms - l[i].ms)) k = j;
        if (!was[k].ms || llabs(was[k].ms - l[i].ms) > 1000 || l[i].ms <= a->ms) continue;
        *heard = now;
        pa_antenna_signal(a, l[i].ms, (pa_gaze){ was[k].yaw, was[k].pitch }, pa_level_percent(l[i].dbm));
        if (!test) continue;
        char p[PATH_MAX];
        const char *dir = getenv("TG_DATA_DIR");
        if (!log && dir && *dir) { snprintf(p, sizeof p, "%s/antenna.csv", dir); if ((log = fopen(p, "ae"))) fseek(log, 0, SEEK_END); }
        if (log && ftell(log) < 512 * 1024) { fprintf(log, "%lld,%.0f,%d,%d,%d,%.0f\n", (long long)l[i].ms, was[k].yaw, l[i].dbm[0], l[i].dbm[1], percent, was[k].pitch); fflush(log); }
    }
}

/* Antenna Guide. drone: where it is, NULL: not known. Returns 1 if there is something to see */
static int guide(pa_canvas *c, const tgf_font *font, const pa_look *look, pa_antenna *a, const pa_flight *f, const pa_vec *drone, int64_t now) {
    static int told = -1;
    static int64_t told_at;
    float yaw, pitch, roll;
    pa_gaze toward = { 0, 0 };
    pa_fix me;
    int known = 0;
    g_near = 0;
    const int turned = pa_head_read(now, &yaw, &pitch, &roll), live = a->ms && now - a->ms < SIGNAL_MS;
    north_by_hand(now);
    const int placed = drone && look->gps && stands(now, turned, yaw, &me);
    if (turned && drone && g_north.weight) {
        pa_vec way = { drone->e, drone->n, 0 };
        if (placed) { const pa_vec at = pa_from_geo(f, me.lat, me.lon, 0); way.e -= at.e; way.n -= at.n; known = 1; }
        else if (f->have_home) { way.e -= f->home.e; way.n -= f->home.n; known = 1; }
        if (hypot(way.e, way.n) < 15) known = 0;                /* so near the GPS does not know the direction */
        toward.yaw = (float)(atan2(way.e, way.n) * 180 / M_PI - pa_north_shown(&g_north, now));
        toward.pitch = (float)(atan2(drone->u, hypot(way.e, way.n)) * 180 / M_PI);      /* above the take-off, where he stands */
    }
    if (turned) pa_antenna_aim(a, now, (pa_gaze){ yaw, pitch }, look->ant_level, known ? &toward : NULL, look->ant_test); else a->show = a->lift = 0;
    if (!live) told = -1; else if (told < 0 || now - told_at >= 1000) { told = (int)lrintf(a->now); told_at = now; }    /* a number that can be read */
    pa_antenna_draw(c, a->side, a->show, a->rise, a->lift, look);
    return pa_antenna_sign(c, font, told, look);
}

/* A place marked by hand is a trial of the column: once a second its way and where the head looks are written down, no coordinates */
static void trial_log(int64_t now, const pa_vec *way, float heading, int placed, int turned, const pa_flight *f, const pa_fix *me) {
    static int64_t again;
    static FILE *log;
    char p[PATH_MAX];
    const char *dir = getenv("TG_DATA_DIR");
    if (now < again || !dir || !*dir) return;
    again = now + 1000;
    if (!log) { snprintf(p, sizeof p, "%s/column.csv", dir); if ((log = fopen(p, "ae"))) fseek(log, 0, SEEK_END); }
    if (!log || ftell(log) >= 256 * 1024) return;
    double to = atan2(way->e, way->n) * 180 / M_PI, by = to - heading;
    by -= 360 * floor((by + 180) / 360);
    /* and the way to the drone itself while its GPS is heard: how far the two GPS are apart */
    char drone[40] = ",";
    if (placed && f->have_pos && now - f->pos_ms < 2000) { const pa_vec at = pa_from_geo(f, me->lat, me->lon, 0); snprintf(drone, sizeof drone, "%.1f,%.1f", f->p.e - at.e, f->p.n - at.n); }
    fprintf(log, "%lld,%.1f,%.0f,%.0f,%.0f,%d,%d,%d,%.1f,%s\n", (long long)now, hypot(way->e, way->n), to, by, pa_north_shown(&g_north, now), g_north.weight, placed, turned, g_north.rate, drone);
    fflush(log);
}

/* The way to the drone: the newest markers as columns in the pilot's own view. 2: columns, 1: only words, 0: nothing */
static int finder(pa_canvas *c, const tgf_font *font, const pa_look *look, const pa_marks *marks, const pa_flight *f, int64_t now) {
    static int by_gps = -1;
    pa_pose head = { 0 };
    pa_fix me;
    int n = 0;
    const int turned = pa_head_read(now, &head.heading, &head.pitch, &head.roll);
    north_by_hand(now);
    int placed = stands(now, turned, head.heading, &me);
    if (placed != by_gps) { by_gps = placed; LOG('I', "the pilot's place: %s", placed ? "the goggles' GPS" : f->have_home ? "the take-off point" : "not known"); }
    if (!placed && f->have_home) { pa_to_geo(f, f->home, &me.lat, &me.lon); placed = 1; }
    head.heading += (float)pa_north_shown(&g_north, now);
    g_near = 0;
    for (int i = marks->n - 1; i >= 0; i--) {   /* the newest last, on top */
        const pa_mark *m = &marks->m[i];
        if (!marks->shown[i] || i > 4) continue;
        pa_vec way = { 0, 0, 0 };
        if (placed) { way = pa_geo_way(me.lat, me.lon, m->lat, m->lon); way.e += m->zone_e; way.n += m->zone_n; if (hypot(way.e, way.n) < NEAR_M) g_near = 1; }
        if (!i && m->kind == PA_SPOT) trial_log(now, &way, head.heading, placed, turned, f, &me);
        if (placed && g_north.weight && turned) {
            if (hypot(way.e, way.n) > 20000) continue;
            way.u = -EYES_M;
            n += pa_beacon(c, font, &head, way, m->zone_r, pa_kind_name(m->kind), look);
        } else if (!i) return pa_beacon_text(c, font, placed ? &way : NULL, m, look);
    }
    return n ? 2 : 0;
}

static int work(void) {
    static pa_flight flight;
    static pa_osd osd;
    static pa_canvas canvas;
    static pa_marks marks;
    static pa_antenna antenna;
    int low = 100, high = 0, percent = -1;      /* the signal in this minute */
    int64_t heard = 0, linked = 0;              /* when the antennas' levels last came; when there was a picture's signal */
    tgf_font fonts[3];
    pa_look look = { 0 };
    int font = 1;
    canvas.px = calloc(PA_W * PA_H, 4);
    const int s = open_socket();
    if (!canvas.px || s < 0 || load_fonts(fonts) < 0) return 1;
    setpriority(PRIO_PROCESS, 0, 5);            /* after DJI's own programs */
    pa_osd_init(&osd);
    pa_flight_init(&flight);
    struct stat cfg_was = { 0 }, marks_was = { 0 }, tongue_was = { 0 };
    int64_t look_at = 0, draw_at = 0, open_at = 0, minute_at = tgc_mono_ms() + 60000, osd_ms = 0;
    double cost = 0, most = 0, sum = 0;
    unsigned pictures = 0, samples = 0;
    int shown = 0, open = 0, has = 0, made = 0, flew = 0;      /* made: the newest marker is of the last flight */
    pa_view view = { .open = g_both->view == 2, .back_at = g_both->view == 1 ? tgc_mono_ms() + VIEW_ASKED_MS : 0 };
    int planted = 0, taken = 0, swapped = 0;    /* taken: another mod has the layer */
    int64_t used_at = tgc_mono_ms();
    pa_look_load(&look, &font);
    status("blue", "Waiting", "No OSD from the drone yet");
    LOG('I', "running");
    while (!g_stop) {
        int64_t now = tgc_mono_ms();
        const int64_t wait = draw_at - now;
        struct pollfd p = { .fd = s, .events = POLLIN };
        poll(&p, 1, wait > 0 ? (int)(wait < 500 ? wait : 500) : 0);
        pa_packet k;
        pa_mark m;
        int event = 0;
        for (int i = 0; i < 400; i++) {         /* not for ever, whatever comes */
            const ssize_t n = recv(s, &k, sizeof k, 0);
            if (n < 0) break;
            if (n < PA_PACKET_HEAD || k.len > PA_PAYLOAD || (size_t)n != PA_PACKET_HEAD + k.len) continue;
            if (k.magic == PA_MAGIC_VIEW && k.len) { view_told(&view, &open, &k, tgc_mono_ms()); if (g_both->view) shown = 0; continue; }
            if (k.magic == PA_MAGIC_SIGNAL && k.len == 1) {
                float yaw = 0, pitch, roll;
                if (k.data[0]) linked = k.ms;
                else if (!linked || k.ms - linked > GONE_MS) continue;          /* DJI tells 0 for ever while no drone is there */
                if (k.data[0] < low) low = k.data[0];
                if (k.data[0] > high) high = k.data[0];
                percent = k.data[0];            /* DJI's own number is coarse: only without the levels */
                if (look.ant_on && !g_both->view && k.ms - heard > SIGNAL_MS && pa_head_read(k.ms, &yaw, &pitch, &roll)) pa_antenna_signal(&antenna, k.ms, (pa_gaze){ yaw, pitch }, k.data[0]);
                continue;
            }
            if (k.magic != PA_MAGIC) continue;
            pa_sample sample;
            if (!pa_osd_feed(&osd, k.data, k.len, k.ms, &sample)) continue;
            if (!look.gps) sample.has &= ~PA_POS;
            samples++; has = sample.has; osd_ms = k.ms;
            if ((event = pa_flight_sample(&flight, &sample, &m))) break;
        }
        now = tgc_mono_ms();
        take_back(&view, now);
        if (!event) event = pa_flight_tick(&flight, now, &m);
        if (flight.airborne && !flew) made = 0;
        flew = flight.airborne;
        if (event == PA_MARK && look.crash_on && look.gps) {
            made = 1;
            m.wall = time(NULL);
            pa_marks_add(&marks, &m);
            char t[80];
            pa_mark_text(&m, t, sizeof t);
            LOG(pa_marks_save(&marks) < 0 ? 'E' : 'I', "crash marker: %s", t);         /* no coordinates in the shared log */
            changed(pa_marks_path(), &marks_was);
        } else if (event == PA_MOVED && made && marks.n && marks.m[0].kind != PA_SPOT) {
            pa_mark *k = &marks.m[0];
            const pa_vec by = pa_geo_way(k->lat, k->lon, m.lat, m.lon);
            k->lat = m.lat; k->lon = m.lon; k->zone_e = k->zone_n = 0; k->zone_r = m.zone_r;
            LOG(pa_marks_save(&marks) < 0 ? 'E' : 'I', "crash marker: the drone lies there and is heard, moved by %.1f m", hypot(by.e, by.n));
            changed(pa_marks_path(), &marks_was);
        } else if (event == PA_UNMARK && marks.n && marks.m[0].kind == PA_LINK_LOST) {
            made = 0;
            pa_marks_drop(&marks, 0);
            pa_marks_save(&marks);
            changed(pa_marks_path(), &marks_was);
            LOG('I', "the link is back in flight: marker removed");
        }
        if (now >= look_at) {
            look_at = now + 500;
            if (changed(getenv("TG_CONFIG_FILE"), &cfg_was) || !look.size) pa_look_load(&look, &font);
            if (changed(PA_DJI_SETTINGS, &tongue_was)) pa_tongue();
            if (changed(pa_marks_path(), &marks_was)) pa_marks_load(&marks);
            if (look.gps && marks.n && marks.m[0].kind == PA_SPOT && llabs((long long)time(NULL) - marks.m[0].wall) < 1800) here(now);
            if (settle_marks(&marks)) {
                LOG(pa_marks_save(&marks) < 0 ? 'E' : 'I', "a place marked by hand was off, moved by %.1f m", hypot(g_here.by.e, g_here.by.n));
                changed(pa_marks_path(), &marks_was);
            }
            layer_check(&open);
            if (open) pa_pane_place();
            look.wide = view.open && wide_view();
            swapped = view.open && swapped_view(&view);
            look.quiet = tgc_exists(ui_busy());            /* a menu is there: no words over it */
            const int live = osd_ms && now - osd_ms < 2000;
            if (taken) status("amber", "Layer in use", "Another mod draws over the video, switch it off");
            else if (swapped) status("blue", "Real View", "The drone's picture fills the view");
            else if (g_both->view) status("blue", "Real View", look.room ? "Trial column, where you looked when it opened" : !look.gps ? "GPS is switched off" : look.crash_on ? "Crash markers over the cameras" : "Crash Marker is off");
            else if (!live) status(marks.n ? "blue" : "grey", marks.n ? "Marker saved" : "Waiting", marks.n ? "Open Settings, Marks" : "No OSD from the drone yet");
            else if (look.room && !(~has & ATTITUDE)) status("blue", "Room Test", "Horizon only, switch it off to fly");
            else if (~has & (ATTITUDE | PA_ALT)) { char t[160] = "Turn on: "; pa_osd_missing(has, ATTITUDE | PA_ALT, t + 9, sizeof t - 9); status("amber", "OSD incomplete", t); }
            else if (!look.gps) status("blue", "GPS off", "Coordinates are not read, shown or saved");
            else if (!(has & PA_POS)) status("amber", "No position", "No GPS fix, or no coordinates in the OSD");
            else status("green", "Tracking", "Position, altitude and attitude are read");
        }
        if (now < draw_at) continue;
        if (!view.open) planted = 0;
        if (g_both->view) {
            draw_at = now + STILL_MS;
            if (!view.open) continue;
            if (swapped || (!look.room && !(look.crash_on && look.gps))) { if (open) pa_pane_close(); open = planted = 0; pa_head_close(); continue; }
            const double from = cpu_ms();
            pa_wipe(&canvas);
            const int seen = look.room ? trial(&canvas, &fonts[font], &look, now, &planted) : finder(&canvas, &fonts[font], &look, &marks, &flight, now);
            if (seen && !open && now >= open_at) { open = pa_pane_open() == 0; open_at = now + 5000; taken = !open; }
            if (open && (seen || shown)) shown = pa_pane_show(&canvas) == 0 ? seen : shown;
            cost = cpu_ms() - from;
            sum += cost; pictures++; samples++;
            if (cost > most) most = cost;
            if (seen == 2 || (seen && look.room)) draw_at = now + (cost > BUSY_MS ? FRAME_MS : HEAD_MS);
            if (now >= minute_at) {
                LOG('I', "a minute with Real View: %u drawn, %.1f ms of processor each, %.1f at most", pictures, sum / pictures, most);
                minute_at = now + 60000; samples = pictures = 0; sum = most = 0;
            }
            continue;
        }
        pa_pose pose;
        const int known = pa_flight_pose(&flight, now, &pose);
        pa_mark see[PA_MARKS_MAX];
        int n = 0;
        for (int i = 0; i < marks.n; i++) if (marks.shown[i]) see[n++] = marks.m[i];
        const double before = cpu_ms();
        pa_wipe(&canvas);
        /* without a picture from the drone, the place where this flight ended as text */
        if (look.room && !known) n = 0;
        if (!known && !(made && marks.n && marks.shown[0])) n = 0;
        int any = (known || (osd_ms && now - osd_ms > 2000)) && pa_scene(&canvas, &fonts[font], &flight, known ? &pose : NULL, now, see, n, &look);
        const int turned = look.room && pa_flight_attitude(&flight, now, &pose);
        if (look.room && osd_ms && now - osd_ms < 2000) {
            char t[120];
            any = pa_room(&canvas, &fonts[font], turned ? &pose : NULL, pa_osd_missing(has, ATTITUDE, t, sizeof t), &look);
        }
        if (look.ant_on) hear(&antenna, now, percent, look.ant_test, &heard);
        const int signal = antenna.ms && now - antenna.ms < SIGNAL_MS, guiding = look.ant_on && !look.room && (signal || antenna.show > 0 || antenna.lift > 0);
        if (look.ant_on) {
            float yaw, pitch, roll;
            if (guiding) any = guide(&canvas, &fonts[2], &look, &antenna, &flight, known && look.gps ? &pose.at : NULL, now);
            else pa_head_read(now, &yaw, &pitch, &roll);        /* keeps the sensor there for the first reading of the signal */
        } else if (antenna.ms) { memset(&antenna, 0, sizeof antenna); pa_head_close(); pa_radio_close(); }
        if (any) used_at = now;
        if (any && !open && now >= open_at) { open = layer_take() == 0; open_at = now + 5000; taken = !open; }
        if (open && (any || shown)) shown = pa_pane_show(&canvas) == 0 ? any : shown;
        if (now - used_at > IDLE_MS) { taken = 0; if (open || g_both->ours) { layer_give(&open); shown = 0; } used_at = now; }
        cost = cpu_ms() - before;
        sum += cost; pictures++;
        if (cost > most) most = cost;
        draw_at = now + (!known && !turned && !guiding ? STILL_MS : !known && !turned && antenna.show <= 0 && antenna.lift <= 0 ? 100 : cost > BUSY_MS ? SLOW_MS : FRAME_MS);
        if (now >= minute_at) {
            if (samples) LOG('I', "a minute: %u OSD pictures, %u drawn, %.1f ms of processor each, %.1f at most", samples, pictures, sum / pictures, most);
            if (low <= high) LOG('I', "a minute: the picture's signal was %d to %d%%", low, high);
            low = 100; high = 0;
            minute_at = now + 60000; samples = pictures = 0; sum = most = 0;
        }
    }
    pa_head_close();
    pa_pane_close();
    _exit(0);                                   /* DJI's library does not like to be taken down */
}

static long running(void) {
    char b[512];
    if (tg_status_read(in_run(PA_STATE), b, sizeof b) < 0) return 0;
    tg_status s;
    tg_status_parse(b, &s);
    return s.pid > 1 && s.pid != getpid() && tg_status_writer_alive(&s) ? s.pid : 0;
}

int main(int argc, char **argv) {
    const char *what = argc > 1 ? argv[1] : "run";
    const long other = running();
    if (!strcmp(what, "stop") || (!strcmp(what, "toggle") && other)) { if (other) kill((pid_t)other, SIGTERM); return 0; }
    if (strcmp(what, "run") && strcmp(what, "toggle")) { fprintf(stderr, "usage: pilotd [toggle|run|stop]\n"); return 2; }
    if (other) return 1;
    struct sigaction sa = { .sa_handler = on_signal };
    sigaction(SIGTERM, &sa, NULL); sigaction(SIGINT, &sa, NULL); sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    /* the file is there after a run that was killed: then the AR service is off because of us */
    const int was_ours = tgc_exists(in_run("arhome.off"));
    char self[128];
    if (tg_status_self(self, sizeof self) < 0 || tg_status_store(in_run(PA_STATE), self) < 0) LOG('W', "cannot write the state file");
    int r = 1;
    g_both = mmap(NULL, sizeof *g_both, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    /* switched on while Real View is open: DJI's AR service has to go on, or it could not be closed any more */
    const int view = tgc_exists(in_run(PA_VIEW));
    if (g_both != MAP_FAILED) {
        g_both->ours = was_ours;
        if (view) { ar_back(); g_both->view = 2; LOG('I', "Real View is open already"); }
        for (int tries = 0; tries < 3 && !g_stop; tries++) {
            const pid_t child = fork();
            if (child < 0) { LOG('E', "no process: %s", strerror(errno)); break; }
            if (!child) { prctl(PR_SET_PDEATHSIG, SIGKILL); _exit(work()); }
            int st = 0;
            for (int told = 0;;) {              /* looks 5 times a second, so that no signal can slip in before a wait for ever */
                const pid_t w = waitpid(child, &st, WNOHANG);
                if (w == child || (w < 0 && errno != EINTR)) break;
                if (g_stop && told++ % 15 == 0) kill(child, told > 15 ? SIGKILL : SIGTERM);
                tgc_sleep_ms(200);
            }
            r = WIFEXITED(st) ? WEXITSTATUS(st) : 128;
            if (WIFEXITED(st)) break;
            LOG('E', "the drawing process ended with signal %d%s", WTERMSIG(st), tries < 2 ? ", once more" : ": given up until it is switched on again");
            tgc_sleep_ms(2000);
        }
        for (int i = 0; i < 15 && g_both->ours && pa_pane_others(); i++) tgc_sleep_ms(200);     /* another mod may be about to finish */
        ar_back();
    }
    unlink(in_run("status")); unlink(in_run(PA_STATE));
    LOG('I', "stopped");
    return r;
}
