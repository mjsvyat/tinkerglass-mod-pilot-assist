// SPDX-License-Identifier: AGPL-3.0-or-later
#define _GNU_SOURCE
#include "getting.h"

#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "app.h"
#include "core/words.h"
#include "dev/place.h"
#include "keys.h"
#include "tgc.h"

int pa_getting_wifi(char *name, size_t n) { return tgc_cfg_get("network", "ssid", name, n) >= 0 && name[0]; }

/* the word of getmap, what happened, what to do */
static const char *const WHY[][3] = {
    { "nomod", "The Network mod is missing", "Install Network in the tinkerglass app, then try again." },
    { "name", "The phone's Wi-Fi is not set", "Choose it above, in Phone's Wi-Fi." },
    { "join", "The phone did not let us in", "Wrong password, or the hotspot is off. iPhone: also Maximize Compatibility." },
    { "dji", "The goggles' own Wi-Fi is on", "Switch it off in DJI's menu, then try again." },
    { "busy", "The Wi-Fi is in use", "Switch Network off in tinkerglass, Mods, then try again." },
    { "link", "The Wi-Fi did not start", "Try again. If it stays so, restart the goggles." },
    { "noweb", "No internet over the phone", "Joined, but nothing comes through. Is mobile data on?" },
    { "net", "The internet broke off", "Keep the phone near and try again. The old map is still there." },
    { "cert", "The map server is not trusted", "Check the date on the goggles, then try again." },
    { "large", "The area is too large", "Choose a smaller radius: 50 MB is the most." },
    { "disk", "The map could not be saved", "Is there room on the goggles? The old map is still there." },
    { "memory", "Not enough memory", "Choose a smaller radius." },
};

static void show(tg_ui *ui, const char *title, const char *text, int done, int all) {
    enum { X = 420, Y = 420, WIDE = 1080 };
    tg_ui_message(ui, pa_t(title), text);
    if (all > 0) {
        const int w = (int)((long)WIDE * done / all);
        char t[48];
        tg_ui_rect(ui, X, Y, WIDE, 20, 10, 0xff1c2d30u);
        if (w > 20) tg_ui_rect(ui, X, Y, w, 20, 10, 0xff5ed6c5u);
        snprintf(t, sizeof t, "%d%%", (int)(100L * done / all));
        tg_ui_text(ui, TG_FONT_BODY, X, Y + 40, t, 0xffa3b5b7u);
    }
    tg_ui_text(ui, TG_FONT_SMALL, X, 940, pa_t("BACK: cancel"), 0xffa3b5b7u);
    tg_ui_present(ui);
}

/* getmap with these words, NULL at the end */
static int start(const char *const *words, int *in, int *out, pid_t *kid) {
    char path[PATH_MAX];
    const char *argv[8] = { path };
    int i[2], o[2];
    const ssize_t n = readlink("/proc/self/exe", path, sizeof path - 16);
    if (n <= 0) return -1;
    path[n] = 0;
    char *s = strrchr(path, '/');
    if (!s) return -1;
    strcpy(s, "/getmap");
    for (int k = 0; k < 6 && words[k]; k++) argv[k + 1] = words[k];
    if (pipe2(i, O_CLOEXEC) < 0) return -1;
    if (pipe2(o, O_CLOEXEC) < 0) { close(i[0]); close(i[1]); return -1; }
    signal(SIGPIPE, SIG_IGN);
    *kid = fork();
    if (!*kid) {
        dup2(i[0], 0); dup2(o[1], 1);
        execv(path, (char *const *)argv);
        _exit(127);
    }
    close(i[0]); close(o[1]);
    if (*kid < 0) { close(i[1]); close(o[0]); return -1; }
    *in = i[1]; *out = o[0];
    return 0;
}

static int start_map(const pa_fix *at, int *in, int *out, pid_t *kid) {
    char v[TGC_CFG_VALUE], a[5][24];
    snprintf(a[0], sizeof a[0], "%d", at->lat); snprintf(a[1], sizeof a[1], "%d", at->lon);
    snprintf(a[2], sizeof a[2], "%d", tgc_cfg_get(PA_ID, "map_radius", v, sizeof v) >= 0 ? atoi(v) * 1000 : 5000);
    snprintf(a[3], sizeof a[3], "%d", tgc_cfg_get(PA_ID, "terrain_radius", v, sizeof v) >= 0 ? atoi(v) * 1000 : 20000);
    snprintf(a[4], sizeof a[4], "%d", tgc_cfg_get(PA_ID, "keep_map", v, sizeof v) >= 0 && !strcmp(v, "Until Deleted"));
    return start((const char *const[]){ a[0], a[1], a[2], a[3], a[4], NULL }, in, out, kid);
}

static int once(tg_ui *ui, const pa_fix *at, char *word, size_t nw) {
    char b[1024], text[200] = "", size[40] = "";
    size_t have = 0;
    int in, out, st, done = 0, all = 0, end = 0, leave = 0, dirty = 1;
    pid_t kid;
    const char *title = "Joining your phone's Wi-Fi";
    snprintf(word, nw, "link");
    if (start_map(at, &in, &out, &kid) < 0) return 0;
    snprintf(text, sizeof text, "%s", pa_t("Keep the hotspot page open on the phone"));
    while (!end) {
        if (dirty) show(ui, title, text, done, all);
        dirty = 0;
        const int k = tg_ui_key(ui, 150);
        if ((k == TG_UI_BACK || k == TG_UI_EXIT) && strcmp(title, "Cancelling")) { kill(kid, SIGTERM); leave = k == TG_UI_EXIT; title = "Cancelling"; text[0] = 0; all = 0; dirty = 1; }
        struct pollfd f = { .fd = out, .events = POLLIN };
        while (!end && poll(&f, 1, 0) > 0) {
            const ssize_t n = read(out, b + have, sizeof b - 1 - have);
            if (n <= 0) { end = 1; break; }
            have += (size_t)n; b[have] = 0;
            for (char *nl; (nl = strchr(b, '\n'));) {
                *nl = 0;
                unsigned long bytes;
                if (!strcmp(title, "Cancelling")) { }
                else if (sscanf(b, "look %d %d", &done, &all) == 2) { title = "Asking how large it is"; snprintf(text, sizeof text, "%s", pa_t("Nothing is downloaded yet")); dirty = 1; }
                else if (sscanf(b, "got %d %d", &done, &all) == 2) { title = "Downloading the map"; snprintf(text, sizeof text, "%s", size); dirty = 1; }
                else if (sscanf(b, "size %lu", &bytes) == 1) {
                    snprintf(size, sizeof size, pa_t("%.1f MB"), (double)bytes / 1e6);
                    snprintf(text, sizeof text, pa_t("%s of your phone's internet will be used."), size);
                    const int yes = tg_ui_dialog(ui, pa_t("Download the map?"), text, pa_t("Download"), pa_t("Cancel"), 0);
                    if (yes > 0) { if (write(in, "go\n", 3) != 3) end = 1; title = "Downloading the map"; snprintf(text, sizeof text, "%s", size); done = 0; }
                    else { kill(kid, SIGTERM); leave = yes < 0; title = "Cancelling"; text[0] = 0; all = 0; }
                    dirty = 1;
                }
                if (sscanf(b, "fail %15s", word) != 1 && !strcmp(b, "done")) word[0] = 0;
                have -= (size_t)(nl + 1 - b);
                memmove(b, nl + 1, have + 1);
            }
            if (have >= sizeof b - 1) have = 0;
        }
    }
    close(in); close(out);
    waitpid(kid, &st, 0);
    if (!strcmp(title, "Cancelling") && word[0]) snprintf(word, nw, "stop");
    return leave ? -1 : 0;
}

/* What went wrong, and once more? 1, 0 or -1 */
static int again(tg_ui *ui, const char *word) {
    size_t i = 0;
    while (i < sizeof WHY / sizeof *WHY && strcmp(WHY[i][0], word)) i++;
    if (i == sizeof WHY / sizeof *WHY) i = 5;
    return tg_ui_dialog(ui, pa_t(WHY[i][1]), pa_t(WHY[i][2]), pa_t("Try again"), pa_t("Close"), 0);
}

/* Runs "scan" or "try" behind a message. word: empty if it went well. 0, or -1: leave */
static int short_one(tg_ui *ui, const char *what, const char *title, const char *text, pa_net *nets, int *n, char *word, size_t nw) {
    char b[1024];
    size_t have = 0;
    int in, out, st, end = 0, leave = 0, stopped = 0;
    pid_t kid;
    snprintf(word, nw, "link");
    if (start((const char *const[]){ what, NULL }, &in, &out, &kid) < 0) return 0;
    show(ui, title, pa_t(text), 0, 0);
    while (!end) {
        const int k = tg_ui_key(ui, 100);
        if ((k == TG_UI_BACK || k == TG_UI_EXIT) && !stopped) { stopped = 1; leave = k == TG_UI_EXIT; kill(kid, SIGTERM); show(ui, "Cancelling", "", 0, 0); }
        struct pollfd f = { .fd = out, .events = POLLIN };
        while (!end && poll(&f, 1, 0) > 0) {
            const ssize_t got = read(out, b + have, sizeof b - 1 - have);
            if (got <= 0) { end = 1; break; }
            have += (size_t)got; b[have] = 0;
            for (char *nl; (nl = strchr(b, '\n'));) {
                *nl = 0;
                int at = 0;
                if (nets && *n < PA_NETS && sscanf(b, "net %d %d %n", &nets[*n].dbm, &nets[*n].kind, &at) == 2 && at) { snprintf(nets[*n].name, sizeof nets[0].name, "%s", b + at); ++*n; }
                else if (sscanf(b, "fail %15s", word) != 1 && !strcmp(b, "done")) word[0] = 0;
                have -= (size_t)(nl + 1 - b);
                memmove(b, nl + 1, have + 1);
            }
            if (have >= sizeof b - 1) have = 0;
        }
    }
    close(in); close(out);
    waitpid(kid, &st, 0);
    if (stopped) snprintf(word, nw, "stop");
    return leave ? -1 : 0;
}

int pa_getting_scan(tg_ui *ui, pa_net *nets, int *n) {
    char word[16];
    for (;;) {
        *n = 0;
        if (short_one(ui, "scan", "Looking for networks", "Switch the hotspot on the phone on and keep its page open", nets, n, word, sizeof word) < 0) return -1;
        if (!word[0]) return 1;
        if (!strcmp(word, "stop")) return 0;
        const int r = again(ui, word);
        if (r <= 0) return r;
    }
}

int pa_getting_join(tg_ui *ui, const pa_net *net, const char **said) {
    static const char *const keys[] = { "ssid", "psk" };
    char old[2][TGC_CFG_VALUE], text[TGC_CFG_VALUE] = "", word[16];
    int reload = 0, r;
    *said = NULL;
    for (int i = 0; i < 2; i++) if (tgc_cfg_get("network", keys[i], old[i], sizeof old[i]) < 0) { *said = "The Network mod is missing"; return 0; }
    for (;;) {
        if (net->kind == 1 && (r = pa_keys_password(ui, net->name, text)) <= 0) break;
        if (tgc_cfg_set("network", 2, keys, (const char *const[]){ net->name, text }, &reload, NULL, 0) < 0) { *said = "Not saved"; r = 0; break; }
        r = short_one(ui, "try", "Joining your phone's Wi-Fi", "Keep the hotspot page open on the phone", NULL, NULL, word, sizeof word);
        if (r < 0) break;
        if (!word[0]) { *said = "Joined, the internet is there"; r = 1; break; }
        if (!strcmp(word, "stop")) { r = 0; break; }
        if (!strcmp(word, "noweb")) { r = tg_ui_dialog(ui, pa_t(WHY[6][1]), pa_t(WHY[6][2]), pa_t("Keep it"), pa_t("Close"), 0); if (r > 0) *said = "Saved"; break; }
        if ((r = again(ui, word)) <= 0) break;
    }
    if (r <= 0) tgc_cfg_set("network", 2, keys, (const char *const[]){ old[0], old[1] }, &reload, NULL, 0);      /* the one before stays */
    memset(text, 0, sizeof text); memset(old, 0, sizeof old);
    return r;
}

int pa_getting_forget(void) {
    int reload = 0;
    return tgc_cfg_set("network", 2, (const char *const[]){ "ssid", "psk" }, (const char *const[]){ "", "" }, &reload, NULL, 0);
}

int pa_getting(tg_ui *ui, const char **said) {
    pa_fix at;
    int fresh;
    char word[16];
    *said = NULL;
    if (!pa_place_read(tgc_mono_ms(), &at, &fresh)) { *said = "No GPS in the goggles yet"; return 0; }
    for (;;) {
        if (once(ui, &at, word, sizeof word) < 0) return -1;
        if (!word[0]) { *said = "Map is ready"; return 1; }
        if (!strcmp(word, "stop")) { *said = "Cancelled"; return 0; }
        const int more = again(ui, word);
        if (more <= 0) return more;
    }
}
