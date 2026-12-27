/*
 * getmap.c - downloads the map on the goggles, over the phone's Wi-Fi hotspot. The menu runs it:
 *   getmap LAT LON NEAR_M FAR_M KEEP      LAT, LON in 1e-7 degrees; KEEP 1: until it is deleted
 *   getmap scan                           the Wi-Fi networks around: "net DBM KIND NAME", KIND 0 open, 1 with a password, 2 not for us
 *   getmap try                            joins the network that is set, looks whether there is internet, leaves it
 * stdout, line by line: "join", "look DONE ALL", "size BYTES", "got DONE ALL", "done", or "fail WORD".
 * After "size" nothing is downloaded until "go" comes on stdin.
 *
 * tinkerglass's Network mod joins the hotspot, but gives neither a route nor a name server, because it is made for a local link.
 * Both are asked for here (udhcpc, with this program as its script), and only the addresses of the map servers get a route. At the end,
 * whatever happens, the routes are taken away, and the link as well if it was brought up here. Every address is checked against the
 * servers' certificates (assets/roots.pem): the goggles have no list of their own.
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "app.h"
#include "core/pack.h"
#include "core/plan.h"
#include "tg_contract.h"
#include "tgc.h"

#define LOG(level, ...) tgc_log(level, PA_ID, __VA_ARGS__)
#define AGENT "User-Agent: PilotAssist-tinkerglass-mod/0.4 (+https://github.com/mjsvyat/tinkerglass-mod-pilot-assist)"
#define AT_ONCE 4                       /* what OpenFreeMap allows */
#define TILE_MAX (6 << 20)
#define TG_BUSYBOX_A "/system/xbin/busybox"
#define TG_BUSYBOX_B "/sbin/busybox"

static volatile sig_atomic_t g_stop;
static void on_signal(int s) { (void)s; g_stop = 1; }

static void say(const char *f, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *f, ...) {
    va_list a;
    va_start(a, f);
    vprintf(f, a);
    va_end(a);
    putchar('\n');
    fflush(stdout);
}

/* ---- other programs ------------------------------------------------------- */

/* Runs it and keeps what it says; its exit status, or -1. A stop is passed on, and it gets the time to tidy up */
static int run(char *const argv[], char *const env[], char *out, size_t n, int ms) {
    int p[2], st = 0, told = 0;
    if (n) out[0] = 0;
    if (pipe2(p, O_CLOEXEC) < 0) return -1;
    const pid_t kid = fork();
    if (kid < 0) { close(p[0]); close(p[1]); return -1; }
    if (!kid) {
        dup2(p[1], 1); dup2(p[1], 2);
        const int none = open("/dev/null", O_RDONLY);
        if (none >= 0) dup2(none, 0);
        signal(SIGTERM, SIG_DFL); signal(SIGINT, SIG_DFL); signal(SIGHUP, SIG_DFL); signal(SIGPIPE, SIG_DFL);
        for (int i = 0; env && env[i]; i++) putenv(env[i]);
        execv(argv[0], argv);
        _exit(127);
    }
    close(p[1]);
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    const int64_t end = tgc_mono_ms() + ms;
    int64_t hard = 0;
    size_t at = 0;
    int status = -1, over = 0;
    while (!over) {
        struct pollfd f = { .fd = p[0], .events = POLLIN };
        poll(&f, 1, 100);
        char b[1024];
        over = waitpid(kid, &st, WNOHANG) == kid;
        for (ssize_t k; (k = read(p[0], b, sizeof b)) > 0;) {
            const size_t take = at + (size_t)k < n ? (size_t)k : n ? n - 1 - at : 0;
            memcpy(out + at, b, take); at += take;
            if (n) out[at] = 0;
        }
        const int64_t now = tgc_mono_ms();
        if (!over && !told && (g_stop || now > end)) { told = 1; kill(kid, SIGTERM); hard = now + 15000; }
        if (!over && told && now > hard) { kill(kid, SIGKILL); hard = now + 15000; }
    }
    status = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    close(p[0]);
    return told ? -1 : status;
}

static int line_of(const char *text, const char *key, char *out, size_t n) {
    const size_t k = strlen(key);
    out[0] = 0;
    for (const char *s = text; s && *s; s = strchr(s, '\n'), s = s ? s + 1 : NULL)
        if (!strncmp(s, key, k) && s[k] == '=') { snprintf(out, n, "%.*s", (int)strcspn(s + k + 1, "\r\n"), s + k + 1); return out[0] != 0; }
    return 0;
}

/* ---- the link ------------------------------------------------------------- */

static struct { int up, ours, routes; char pid[16], start[32], face[32], ip[32], gate[32], dns[32], route[8][32]; } g_net;

static const char *network_bin(void) { return TG_PATH_CURRENT "/" TG_NETWORK_BIN; }

static int network(const char *a, const char *b, char *out, size_t n, int ms) {
    char dir[PATH_MAX], conf[] = "TG_CONFIG_FILE=" TG_PATH_CONFIG "/network.conf";
    const char *root = getenv("TG_RUN_ROOT");
    snprintf(dir, sizeof dir, "TG_RUN_DIR=%s/network", root && *root ? root : TG_PATH_RUN);
    char *const env[] = { dir, conf, NULL };
    char *const argv[] = { (char *)network_bin(), (char *)a, (char *)b, NULL };
    return run(argv, env, out, n, ms);
}

/* The script of our own udhcpc: writes down what the phone offers, changes nothing */
static int lease(const char *event, const char *file) {
    if (strcmp(event, "bound") && strcmp(event, "renew")) return 0;
    const char *gate = getenv("router"), *dns = getenv("dns");
    char b[256];
    const int n = snprintf(b, sizeof b, "gate=%.60s\ndns=%.120s\n", gate ? gate : "", dns ? dns : "");
    return tgc_write_atomic(file, b, (size_t)n, 0600) < 0;
}

static int address(const char *s, char *out, size_t n) {        /* the first one of a list, and only if it is one */
    struct in_addr a;
    char one[32];
    snprintf(one, sizeof one, "%.*s", (int)strcspn(s, " \t,"), s);
    return inet_pton(AF_INET, one, &a) == 1 && a.s_addr && inet_ntop(AF_INET, &a, out, (socklen_t)n) ? 0 : -1;
}

static int route(const char *what, const char *to) {
    char all[40], out[300];
    snprintf(all, sizeof all, "%s/32", to);
    char *const argv[] = { "/system/bin/ip", "route", (char *)what, all, "via", g_net.gate, "dev", g_net.face, NULL };
    const int r = run(argv, NULL, out, sizeof out, 5000);
    if (r && !strcmp(what, "add")) LOG('W', "no route: %.120s", out);
    return r;
}

static int reach(const char *to) {
    if (!strcmp(to, g_net.gate)) return 0;
    for (int i = 0; i < g_net.routes; i++) if (!strcmp(g_net.route[i], to)) return 0;
    if (g_net.routes >= 8 || route("replace", to)) return -1;
    snprintf(g_net.route[g_net.routes++], sizeof g_net.route[0], "%s", to);
    return 0;
}

/* NULL, or why not */
static const char *link_up(void) {
    static char out[4096];
    char v[64], self[PATH_MAX], file[PATH_MAX], given[PATH_MAX + 16], request[40];
    if (!tgc_exists(network_bin())) return "nomod";
    if (tgc_cfg_get("network", "ssid", v, sizeof v) < 0 || !v[0]) return "name";
    say("join");
    const int r = network("up", "join", out, sizeof out, TG_NETWORK_UP_MS);
    if (g_stop) return "stop";
    if (r) {
        LOG('W', "the hotspot was not joined, the reason is in network.log");        /* a phone's name may be its owner's */
        return strstr(out, "DJI") ? "dji" : strstr(out, "password") || strstr(out, "range") || strstr(out, "band") ? "join" : strstr(out, "network down") || strstr(out, "hotspot is") ? "busy" : "link";
    }
    g_net.up = 1;
    g_net.ours = line_of(out, "changed", v, sizeof v) && !strcmp(v, "1");
    line_of(out, "pid", g_net.pid, sizeof g_net.pid);
    line_of(out, "start", g_net.start, sizeof g_net.start);
    if (!line_of(out, "interface", g_net.face, sizeof g_net.face) || !line_of(out, "address", v, sizeof v) || address(v, g_net.ip, sizeof g_net.ip) < 0) return "link";
    const char *dir = getenv("TG_RUN_DIR");
    const ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n <= 0) return "link";
    self[n] = 0;
    tgc_join(file, sizeof file, dir && *dir ? dir : ".", "lease.txt");
    unlink(file);
    snprintf(given, sizeof given, "PA_LEASE=%s", file);
    snprintf(request, sizeof request, "%s", g_net.ip);
    const char *box = access(TG_BUSYBOX_A, X_OK) == 0 ? TG_BUSYBOX_A : TG_BUSYBOX_B;
    char *const env[] = { given, NULL };
    char *const argv[] = { (char *)box, "udhcpc", "-f", "-n", "-q", "-t", "5", "-T", "2", "-i", g_net.face, "-r", request, "-O", "router", "-O", "dns", "-s", self, NULL };
    run(argv, env, out, sizeof out, 20000);
    if (g_stop) return "stop";
    char b[300] = "";
    const int f = open(file, O_RDONLY | O_CLOEXEC);
    if (f >= 0) { const ssize_t k = read(f, b, sizeof b - 1); b[k > 0 ? k : 0] = 0; close(f); }
    unlink(file);
    char w[128];
    if (!line_of(b, "gate", w, sizeof w) || address(w, g_net.gate, sizeof g_net.gate) < 0) { LOG('W', "the hotspot names no way to the internet"); return "noweb"; }
    if (!line_of(b, "dns", w, sizeof w) || address(w, g_net.dns, sizeof g_net.dns) < 0) snprintf(g_net.dns, sizeof g_net.dns, "%s", g_net.gate);
    return reach(g_net.dns) ? "noweb" : NULL;
}

static void link_down(void) {
    char out[1024], holder[80];
    g_stop = 0;                         /* this has to be done to the end */
    for (int i = 0; i < g_net.routes; i++) route("del", g_net.route[i]);
    g_net.routes = 0;
    if (g_net.up && g_net.ours && g_net.pid[0]) {
        snprintf(holder, sizeof holder, "--holder=%s:%s", g_net.pid, g_net.start);
        if (network("down", holder, out, sizeof out, 20000)) LOG('W', "the Wi-Fi was not switched off: %.120s", out);
    }
    g_net.up = 0;
}

/* ---- what networks there are ---------------------------------------------- */

#define FACE "wlan0"
#define BOARD "/data/misc/wifi/wifi_board_config.ini"

static int is_running(const char *name) {
    DIR *d = opendir("/proc");
    int found = 0;
    for (struct dirent *e; d && !found && (e = readdir(d));) {
        char p[300], b[64];
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        const int n = tgc_read(p, b, sizeof b);
        if (n > 0) { b[strcspn(b, "\n")] = 0; found = !strcmp(b, name); }
    }
    if (d) closedir(d);
    return found;
}

/* The Wi-Fi driver, if nothing has loaded it since the goggles were switched on: as the Network mod does it (its wifi_iface.c). The
 * driver reads a file that DJI's service puts there the first time; if it is missing it is made whole or not at all, never replaced. */
static int radio_on(void) {
    char out[400];
    if (tgc_exists("/sys/class/net/" FACE)) return 0;
    if (!tgc_exists(BOARD)) {
        static char ini[32768];
        const int n = tgc_read("/vendor/firmware/wifi_board_ww.ini", ini, sizeof ini);
        const int f = n > 0 && n < (int)sizeof ini - 1 ? open("/data/misc/wifi", O_TMPFILE | O_WRONLY | O_CLOEXEC, 0644) : -1;
        if (f < 0) return -1;
        char self[32];
        snprintf(self, sizeof self, "/proc/self/fd/%d", f);
        const int bad = write(f, ini, (size_t)n) != n || fchmod(f, 0644) < 0 || fsync(f) < 0 || (linkat(AT_FDCWD, self, AT_FDCWD, BOARD, AT_SYMLINK_FOLLOW) < 0 && errno != EEXIST);
        close(f);
        if (bad) return -1;
    }
    char *const dep[] = { "/system/bin/insmod", "/system/lib/modules/cfg80211.ko", NULL }, *const drv[] = { "/system/bin/insmod", "/system/lib/modules/sprdwl_ng.ko", NULL };
    if (!tgc_exists("/sys/module/cfg80211")) run(dep, NULL, out, sizeof out, 5000);
    if (!tgc_exists("/sys/module/sprdwl_ng") && run(drv, NULL, out, sizeof out, 10000)) { LOG('W', "the Wi-Fi driver: %.120s", out); return -1; }
    for (int i = 0; i < 100 && !g_stop; i++) { if (tgc_exists("/sys/class/net/" FACE)) return 0; tgc_sleep_ms(100); }
    return -1;
}

/* iw writes bytes that are not printable as \xNN. -1: the Network mod does not take such a name */
static int name_of(const char *s, size_t len, char *out, size_t n) {
    size_t at = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned c = (unsigned char)s[i];
        if (c == '\\' && i + 3 < len + 0u && s[i + 1] == 'x' && sscanf(s + i + 2, "%2x", &c) == 1) i += 3;
        if (c < 32 || c == 127 || c == '"' || c == '\\' || at + 1 >= n || at >= 32) return -1;
        out[at++] = (char)c;
    }
    out[at] = 0;
    return at ? 0 : -1;
}

typedef struct { int dbm, kind; char name[40]; } net;

static int nets_of(const char *s, net *all, int max) {
    int n = 0, dbm = -100, lock = 0, safe = 0, psk = 0, named = 0;
    char name[40] = "";
    for (;;) {
        const int last = !*s, len = (int)strcspn(s, "\n");
        if (last || !strncmp(s, "BSS ", 4)) {
            if (named) {
                const int kind = psk ? 1 : lock || safe ? 2 : 0;
                int i = 0;
                while (i < n && strcmp(all[i].name, name)) i++;
                if (i < n ? dbm > all[i].dbm : n < max) { all[i] = (net){ dbm, kind, "" }; snprintf(all[i].name, sizeof all[i].name, "%s", name); if (i == n) n++; }
            }
            if (last) break;
            dbm = -100; lock = safe = psk = named = 0;
        } else {
            char line[400];
            snprintf(line, sizeof line, "%.*s", len, s);
            if (!strncmp(line, "\tSSID: ", 7)) named = name_of(line + 7, strlen(line + 7), name, sizeof name) == 0;
            else if (!strncmp(line, "\tsignal: ", 9)) dbm = (int)strtod(line + 9, NULL);
            else if (!strncmp(line, "\tcapability:", 12)) lock = strstr(line, "Privacy") != NULL;
            else if (!strncmp(line, "\tRSN:", 5) || !strncmp(line, "\tWPA:", 5)) safe = 1;
            else if (strstr(line, "Authentication suites:") && strstr(line, "PSK")) psk = 1;
        }
        s += len;
        if (*s) s++;
    }
    for (int i = 1; i < n; i++) for (int k = i; k && all[k].dbm > all[k - 1].dbm; k--) { const net t = all[k]; all[k] = all[k - 1]; all[k - 1] = t; }
    return n;
}

static const char *scan(void) {
    static char out[400000];
    static net all[24];
    char state[PATH_MAX], small[300], b[16];
    const char *root = getenv("TG_RUN_ROOT");
    snprintf(state, sizeof state, "%s/network/network.state", root && *root ? root : TG_PATH_RUN);
    /* a scan would disturb a link that is up, and DJI's Wi-Fi is not to be touched */
    if (is_running("hostapd") || is_running("wpa_supplicant")) return tgc_exists(state) ? "busy" : "dji";
    if (radio_on()) return g_stop ? "stop" : "link";
    const int flags = tgc_read("/sys/class/net/" FACE "/flags", b, sizeof b) > 0 ? (int)strtol(b, NULL, 16) : 0;
    char *const up[] = { "/system/bin/ip", "link", "set", FACE, "up", NULL }, *const down[] = { "/system/bin/ip", "link", "set", FACE, "down", NULL };
    char *const look[] = { "/system/bin/iw", "dev", FACE, "scan", NULL };
    if (run(up, NULL, small, sizeof small, 5000)) return g_stop ? "stop" : "link";
    int r = -1;
    for (int i = 0; i < 3 && r && !g_stop; i++) { if (i) tgc_sleep_ms(700); r = run(look, NULL, out, sizeof out, 15000); }
    const int stopped = g_stop;
    g_stop = 0;
    if (!(flags & 1)) run(down, NULL, small, sizeof small, 5000);
    if (stopped) return "stop";
    if (r) { LOG('W', "no scan: %.120s", out); return "link"; }
    const int n = nets_of(out, all, 24);
    for (int i = 0; i < n; i++) say("net %d %d %s", all[i].dbm, all[i].kind, all[i].name);
    return NULL;
}

/* The goggles' own way to look up names goes through a service that knows nothing of this link */
static int look_up(const char *host, char *ip, size_t n) {
    uint8_t q[300] = { 0 }, a[1500];
    int at = 12;
    const uint16_t id = (uint16_t)(getpid() ^ (int)tgc_mono_ms());
    q[0] = (uint8_t)(id >> 8); q[1] = (uint8_t)id; q[2] = 1; q[5] = 1;
    for (const char *s = host; *s;) {
        const size_t k = strcspn(s, ".");
        if (!k || k > 63 || at + (int)k + 6 > (int)sizeof q) return -1;
        q[at++] = (uint8_t)k; memcpy(q + at, s, k); at += (int)k;
        s += k; if (*s) s++;
    }
    q[at + 2] = 1; q[at + 4] = 1; at += 5;
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(53) };
    inet_pton(AF_INET, g_net.dns, &to.sin_addr);
    const int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    int found = -1;
    if (s < 0 || connect(s, (struct sockaddr *)&to, sizeof to) < 0) { if (s >= 0) close(s); return -1; }
    for (int tries = 0; tries < 4 && found < 0 && !g_stop; tries++) {
        send(s, q, (size_t)at, 0);
        struct pollfd f = { .fd = s, .events = POLLIN };
        if (poll(&f, 1, 2500) <= 0) continue;
        const ssize_t len = recv(s, a, sizeof a, 0);
        if (len < at || a[0] != q[0] || a[1] != q[1] || (a[3] & 15)) continue;
        int p = at;
        for (int i = (a[6] << 8 | a[7]); i > 0 && p < len; i--) {
            while (p < len && a[p] && (a[p] & 0xc0) != 0xc0) p += a[p] + 1;
            p += p < len && a[p] ? 2 : 1;
            if (p + 10 > len) break;
            const int type = a[p] << 8 | a[p + 1], size = a[p + 8] << 8 | a[p + 9];
            p += 10;
            if (type == 1 && size == 4 && p + 4 <= len && inet_ntop(AF_INET, a + p, ip, (socklen_t)n)) { found = 0; break; }
            p += size;
        }
    }
    close(s);
    return found;
}

/* ---- libcurl, the goggles' own (7.58); there is no header for it here ------ */

typedef struct { int msg; void *easy; union { void *any; int result; } data; } curl_msg;
struct list;
static struct {
    int (*global)(long);
    void *(*easy)(void); int (*set)(void *, int, ...); int (*info)(void *, int, ...); void (*easy_end)(void *);
    struct list *(*add)(struct list *, const char *);
    void *(*multi)(void); int (*put)(void *, void *); int (*take)(void *, void *); int (*go)(void *, int *);
    int (*wait)(void *, void *, unsigned, int, int *); curl_msg *(*told)(void *, int *);
} C;
enum { O_WRITEDATA = 10001, O_URL = 10002, O_PROXY = 10004, O_LOW_LIMIT = 19, O_LOW_TIME = 20, O_HEADER = 10023, O_NOBODY = 44, O_HTTPGET = 80, O_CAINFO = 10065,
       O_CONNECT = 78, O_NOSIGNAL = 99, O_PROTOCOLS = 181, O_RESOLVE = 10203, O_WRITE = 20011, I_CODE = 0x200002, I_LENGTH = 0x60000f, E_CERT = 60, E_ISSUER = 51 };

static int curl_open(void) {
    void *h = dlopen("libcurl.so", RTLD_NOW);
    if (!h) { LOG('E', "no libcurl: %s", dlerror()); return -1; }
    const struct { const char *name; void *at; } all[] = {
        { "curl_global_init", &C.global }, { "curl_easy_init", &C.easy }, { "curl_easy_setopt", &C.set }, { "curl_easy_getinfo", &C.info }, { "curl_easy_cleanup", &C.easy_end },
        { "curl_slist_append", &C.add }, { "curl_multi_init", &C.multi }, { "curl_multi_add_handle", &C.put }, { "curl_multi_remove_handle", &C.take },
        { "curl_multi_perform", &C.go }, { "curl_multi_wait", &C.wait }, { "curl_multi_info_read", &C.told },
    };
    for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
        void *f = dlsym(h, all[i].name);
        if (!f) return -1;
        memcpy(all[i].at, &f, sizeof f);
    }
    return C.global(3) ? -1 : 0;
}

typedef struct { uint8_t *b; size_t n, room; } body;

static size_t keep(char *b, size_t one, size_t n, void *to) {
    body *t = to;
    n *= one;
    if (t->n + n > TILE_MAX) return 0;
    if (t->n + n + 1 > t->room) {
        const size_t room = (t->n + n + 1) * 2;
        uint8_t *more = realloc(t->b, room);
        if (!more) return 0;
        t->b = more; t->room = room;
    }
    memcpy(t->b + t->n, b, n); t->n += n; t->b[t->n] = 0;
    return n;
}

static struct { void *multi; struct list *plain, *packed, *resolve; char roots[PATH_MAX]; } g_web;

static void *request(void) {
    void *e = C.easy();
    if (!e) return NULL;
    C.set(e, O_NOSIGNAL, 1L); C.set(e, O_CONNECT, 15L); C.set(e, O_LOW_LIMIT, 50L); C.set(e, O_LOW_TIME, 20L);
    C.set(e, O_PROTOCOLS, 2L);                                  /* only https */
    C.set(e, O_CAINFO, g_web.roots);
    C.set(e, O_WRITE, keep);
    if (g_web.resolve) C.set(e, O_RESOLVE, g_web.resolve);
#ifdef PA_PROXY                                                 /* the test over USB, without a hotspot */
    C.set(e, O_PROXY, PA_PROXY);
#endif
    return e;
}

/* Four at a time. sizes: only asks how large they are. NULL, or why not; every piece gets three tries */
static const char *fetch(pa_piece *p, int n, const char *tiles, int sizes) {
    struct { void *e; int i, busy; body b; } slot[AT_ONCE] = { 0 };
    uint8_t *tries = calloc((size_t)n, 1), *state = calloc((size_t)n, 1);        /* state 1: under way, 2: done */
    const char *bad = tries && state ? NULL : "memory";
    int done = 0;
    size_t all = 0;
    for (int k = 0; k < AT_ONCE && !bad; k++) if (!(slot[k].e = request())) bad = "memory";
    while (done < n && !bad && !g_stop) {
        for (int k = 0; k < AT_ONCE; k++) {
            if (slot[k].busy) continue;
            int i = 0;
            while (i < n && state[i]) i++;
            if (i == n) break;
            char url[300];
            if (pa_plan_url(&p[i], tiles, url, sizeof url) < 0) { bad = "net"; break; }
            slot[k].i = i; slot[k].busy = 1; slot[k].b.n = 0; state[i] = 1;
            C.set(slot[k].e, O_URL, url);
            C.set(slot[k].e, O_HEADER, g_web.packed);
            C.set(slot[k].e, O_WRITEDATA, &slot[k].b);
            if (sizes) C.set(slot[k].e, O_NOBODY, 1L); else { C.set(slot[k].e, O_NOBODY, 0L); C.set(slot[k].e, O_HTTPGET, 1L); }
            C.put(g_web.multi, slot[k].e);
        }
        int left, more;
        C.go(g_web.multi, &left);
        for (curl_msg *m; (m = C.told(g_web.multi, &more));) {
            if (m->msg != 1) continue;
            int k = 0;
            const int result = m->data.result;
            void *e = m->easy;
            while (k < AT_ONCE && slot[k].e != e) k++;
            if (k == AT_ONCE) continue;
            long code = 0;
            int64_t length = 0;
            C.info(e, I_CODE, &code);
            if (sizes) C.info(e, I_LENGTH, &length);
            C.take(g_web.multi, e);
            slot[k].busy = 0;
            const int i = slot[k].i;
            if (!result && code == 200) {
                if (sizes) p[i].n = length > 0 ? (size_t)length : 0;
                else {
                    if (!(p[i].b = malloc(slot[k].b.n + 1))) { bad = "memory"; break; }
                    memcpy(p[i].b, slot[k].b.b ? slot[k].b.b : (uint8_t *)"", slot[k].b.n); p[i].n = slot[k].b.n;
                    if ((all += p[i].n) > PA_PLAN_BYTES) bad = "large";
                }
            } else if (!result && (code == 404 || code == 204)) p[i].n = 0;      /* nothing there: open sea */
            else {
                LOG('W', "piece %d of %d: curl %d, HTTP %ld", i, n, result, code);
                if (result == E_CERT || result == E_ISSUER) bad = "cert";
                else if (++tries[i] >= 3) bad = "net";
                state[i] = 0;
                continue;
            }
            state[i] = 2; done++;
            if (done % 5 == 0 || done == n) say("%s %d %d", sizes ? "look" : "got", done, n);
        }
        if (left) C.wait(g_web.multi, NULL, 0, 200, NULL); else tgc_sleep_ms(5);
    }
    for (int k = 0; k < AT_ONCE; k++) {
        if (!slot[k].e) continue;
        if (slot[k].busy) C.take(g_web.multi, slot[k].e);
        C.easy_end(slot[k].e);
        free(slot[k].b.b);
    }
    free(tries); free(state);
    return g_stop ? "stop" : bad;
}

static const char *web_open(char *tiles, size_t n) {
    static const char *const hosts[] = { "tiles.openfreemap.org", "s3.amazonaws.com" };
    char ip[32], entry[120];
    if (curl_open() < 0) return "link";
    ssize_t k = readlink("/proc/self/exe", g_web.roots, sizeof g_web.roots - 32);
    g_web.roots[k > 0 ? k : 0] = 0;
    for (int i = 0; i < 2; i++) { char *s = strrchr(g_web.roots, '/'); if (s) *s = 0; }
    strcat(g_web.roots, "/assets/roots.pem");
    for (size_t i = 0; i < 2 && g_net.up; i++) {
        if (look_up(hosts[i], ip, sizeof ip) < 0 || reach(ip)) { LOG('W', "%s is not found", hosts[i]); return g_stop ? "stop" : "noweb"; }
        snprintf(entry, sizeof entry, "%s:443:%s", hosts[i], ip);
        g_web.resolve = C.add(g_web.resolve, entry);
    }
    g_web.plain = C.add(NULL, AGENT);
    g_web.packed = C.add(C.add(NULL, AGENT), "Accept-Encoding: gzip");
    if (!(g_web.multi = C.multi())) return "memory";
    /* where today's map lies */
    const char *bad = "net";
    for (int tries = 0; tries < 3 && !strcmp(bad, "net") && !g_stop; tries++) {
        body b = { 0 };
        void *e = request();
        if (!e) return "memory";
        long code = 0;
        int left = 1, more, result = -1;
        C.set(e, O_URL, "https://tiles.openfreemap.org/planet");
        C.set(e, O_HEADER, g_web.plain);
        C.set(e, O_WRITEDATA, &b);
        C.put(g_web.multi, e);
        while (left && !g_stop) { C.go(g_web.multi, &left); if (left) C.wait(g_web.multi, NULL, 0, 200, NULL); }
        for (curl_msg *m; (m = C.told(g_web.multi, &more));) if (m->msg == 1) result = m->data.result;
        C.info(e, I_CODE, &code);
        if (!result && code == 200 && b.b && pa_plan_tiles((char *)b.b, tiles, n) == 0) bad = NULL;
        else { LOG('W', "the map server: curl %d, HTTP %ld", result, code); if (result == E_CERT || result == E_ISSUER) bad = "cert"; }
        C.take(g_web.multi, e);
        C.easy_end(e);
        free(b.b);
        if (!bad) break;
    }
    return g_stop ? "stop" : bad;
}

static int agreed(void) {
    char b[16] = "";
    for (int i = 0; i < 1800 && !g_stop; i++) {
        struct pollfd f = { .fd = 0, .events = POLLIN };
        if (poll(&f, 1, 100) <= 0) continue;
        return read(0, b, sizeof b - 1) >= 2 && !strncmp(b, "go", 2);
    }
    return 0;
}

static const char *store(const uint8_t *b, size_t n, int kept) {
    char to[2][PATH_MAX], part[PATH_MAX + 8];
    pa_pack p;
    const char *data = getenv("TG_DATA_DIR");
    if (!data || !*data || pa_pack_open(&p, b, n) < 0) return "disk";
    mkdir(PA_MAP_TMP, 0755);
    tgc_join(to[0], sizeof to[0], PA_MAP_TMP, PA_MAP);
    tgc_join(to[1], sizeof to[1], data, PA_MAP);
    snprintf(part, sizeof part, "%s.part", to[kept]);
    const int f = open(part, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    size_t at = 0;
    while (f >= 0 && at < n) { const ssize_t k = write(f, b + at, n - at); if (k <= 0) break; at += (size_t)k; }
    int bad = f < 0 || at < n || fsync(f) < 0;
    if (f >= 0 && close(f) < 0) bad = 1;
    if (bad || rename(part, to[kept]) < 0) { LOG('E', "the map is not saved: %s", strerror(errno)); unlink(part); return "disk"; }
    unlink(to[!kept]);
    return NULL;
}

int main(int argc, char **argv) {
    static pa_piece piece[PA_PLAN_MAX];
    char tiles[200];
    if (getenv("PA_LEASE")) return argc > 1 ? lease(argv[1], getenv("PA_LEASE")) : 0;
    const int looks = argc == 2 && !strcmp(argv[1], "scan"), tries = argc == 2 && !strcmp(argv[1], "try");
    if (argc != 6 && !looks && !tries) { fprintf(stderr, "usage: getmap LAT LON NEAR_M FAR_M KEEP\n"); return 2; }
    struct sigaction sa = { .sa_handler = on_signal };
    sigaction(SIGTERM, &sa, NULL); sigaction(SIGINT, &sa, NULL); sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    if (looks || tries) {
        char ip[32];
        const char *no = looks ? scan() : link_up();
        if (tries && !no && look_up("tiles.openfreemap.org", ip, sizeof ip)) no = g_stop ? "stop" : "noweb";
        if (tries) link_down();
        if (no) { LOG('I', "Wi-Fi %s: %s", argv[1], no); say("fail %s", no); return 1; }
        say("done");
        return 0;
    }
    const double lat = atof(argv[1]) / 1e7, lon = atof(argv[2]) / 1e7, near_m = atof(argv[3]), far_m = atof(argv[4]);
    const int n = near_m >= 1000 && near_m <= 10000 && far_m <= 40000 ? pa_plan(lat, lon, near_m, far_m, piece, PA_PLAN_MAX) : -1;
    const char *bad = n < 0 ? "large" : NULL;
#ifndef PA_PROXY
    if (!bad) bad = link_up();
#endif
    if (!bad) bad = web_open(tiles, sizeof tiles);
    if (!bad) bad = fetch(piece, n, tiles, 1);
    if (!bad) {
        size_t all = 0;
        for (int i = 0; i < n; i++) { all += piece[i].n; piece[i].n = 0; }
        if (all > PA_PLAN_BYTES) bad = "large";
        else { say("size %zu", all); if (!agreed()) bad = "stop"; }
    }
    if (!bad) bad = fetch(piece, n, tiles, 0);
    link_down();
    if (!bad) {
        size_t size = 0;
        uint8_t *file = pa_plan_file(piece, n, lat, lon, near_m, far_m, (uint32_t)time(NULL), &size);
        bad = file ? store(file, size, atoi(argv[5])) : "memory";
        if (!bad) LOG('I', "map downloaded: %zu bytes in %d pieces", size, n);
    }
    if (bad) { LOG('I', "no map downloaded: %s", bad); say("fail %s", bad); return 1; }
    say("done");
    return 0;
}
