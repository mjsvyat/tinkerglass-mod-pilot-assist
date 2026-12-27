/*
 * menu.c - the mod's settings on the goggles, for the joystick, in the goggles' language. tinkerglass's own page knows only
 * English and its fonts only Latin letters, so mod.json's settings are hidden there ("when"), and nothing is there twice.
 * On the left the main menu, one entry for each feature; on the right what belongs to it, longer things on a page below that.
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "app.h"
#include "core/words.h"
#include "dev/head.h"
#include "dev/place.h"
#include "getting.h"
#include "mapfile.h"
#include "marks.h"
#include "tg_status.h"
#include "tg_ui.h"
#include "tgc.h"
#include "tongue.h"

enum { CRASH, TRAIL, ANTENNA, MAP, GPS, SCREEN, PRESETS, TABS, MARKS = TABS, GET, WIFI, PAGES };      /* the main menu; then the pages below it */
#define ROWS (PA_MARKS_MAX + PA_NETS + 4)
#define SEEN 6                  /* rows that fit */

/* What a page holds, in order: settings by their key; "@..." is something else */
static const char *const ROW[PAGES][8] = {
    [CRASH] = { "crash_on", "crash_color", "@marks", "@spot", "@north" },
    [TRAIL] = { "trail_on", "trail_length", "trail_color", "center_dim" },
    [ANTENNA] = { "ant_on", "ant_level", "ant_color", "ant_test" },
    [MAP] = { "@open", "@get", "map_type", "map_names", "@delete" },
    [GPS] = { "gps", "@gps1", "@gps2" },
    [SCREEN] = { "opacity", "size", "position", "camera_angle", "lens", "room_test" },
    [PRESETS] = { "@presets", "@reset" },
    [MARKS] = { "@list" },
    [WIFI] = { "@nets", "@forget" },
    [GET] = { "map_radius", "terrain_radius", "keep_map", "@wifi", "@download" },
};
/* short for the main menu, whole over the page */
static const char *const NAME[PAGES][2] = {
    [CRASH] = { "Crash", "Crash Marker" }, [TRAIL] = { "Trail", "Sky Trail" }, [ANTENNA] = { "Antenna", "Antenna Guide" }, [MAP] = { "Map", "Offline Map" },
    [GPS] = { "GPS", "GPS" }, [SCREEN] = { "Display", "Display" }, [PRESETS] = { "Presets", "Presets" }, [MARKS] = { "", "Saved Markers" }, [GET] = { "", "Download Map" }, [WIFI] = { "", "Phone's Wi-Fi" },
};
static const char *const SWITCH[TABS] = { [CRASH] = "crash_on", [TRAIL] = "trail_on", [ANTENNA] = "ant_on", [GPS] = "gps" };         /* a dot in the main menu tells it */

static const char *const HELP[][2] = {
    { "crash_on", "Where it fell or the link was lost" }, { "trail_on", "Beta: a line where the drone has flown" }, { "trail_length", "How long the line stays" },
    { "opacity", "Of everything Pilot Assist draws" }, { "center_dim", "Dims the trail mid-screen" }, { "size", "Lines and text" }, { "position", "Of the text when there is no video" },
    { "camera_angle", "How far the drone's camera is tilted up" }, { "lens", "As in DJI's camera settings" }, { "room_test", "A level horizon to check with, no GPS needed" },
    { "terrain_radius", "Heights around you" }, { "map_radius", "Streets and names around you" }, { "keep_map", "Where the goggles keep it" },
    { "ant_on", "Where to turn the head when the signal is weak" }, { "ant_level", "The hint comes below this" }, { "ant_test", "The hint comes always, readings are saved" },
    { "gps", "Your place and the drone's, for this mod" },
};

typedef struct { const char *name, *detail, *set[10]; } preset;
static const preset PRESET[] = {
    { "Minimal", "Crash Marker only, small", { "crash_on", "1", "trail_on", "0", "ant_on", "0", "opacity", "50", "size", "Small" } },
    { "Standard", "All but the trail, medium", { "crash_on", "1", "trail_on", "0", "ant_on", "1", "opacity", "70", "size", "Medium" } },
    { "Full", "Everything, large and bright", { "crash_on", "1", "trail_on", "1", "ant_on", "1", "opacity", "85", "size", "Large" } },
};
#define PRESETS_N ((int)(sizeof PRESET / sizeof *PRESET))

typedef struct {
    int tab, below, focus, sel[PAGES], n, failed;      /* below: the page under the main menu's, 0: none */
    int is[TABS];               /* the features' switches: 1 on, 0 off, -1 has none */
    const char *id[ROWS];       /* what the row is: as in ROW */
    int nth[ROWS];              /* the marker or the preset it stands for */
    char note[64];
    tgc_cfg_field field[ROWS];  /* of the rows that are settings: key[0] is set */
    char value[ROWS][TGC_CFG_VALUE + 24], raw[ROWS][TGC_CFG_VALUE], label[ROWS][96], detail[ROWS][160];
    tg_ui_item item[ROWS];
    pa_marks marks;
    pa_net net[PA_NETS];
    int nets;
} menu;

static int page(const menu *m) { return m->below ? m->below : m->tab; }
static int is(const menu *m, int i, const char *id) { return i >= 0 && i < m->n && m->id[i] && !strcmp(m->id[i], id); }

static const char *help(const char *key) {
    for (size_t i = 0; i < sizeof HELP / sizeof *HELP; i++) if (!strcmp(HELP[i][0], key)) return pa_t(HELP[i][1]);
    return NULL;
}

/* the n-th part of "a|b|c"; how many there are */
static int part(const char *s, int n, char *out, size_t size) {
    int i = 0;
    if (out) out[0] = 0;
    for (const char *p = s; *s; i++) {
        const size_t len = strcspn(p, "|");
        if (i == n && out) snprintf(out, size, "%.*s", (int)len, p);
        if (!p[len]) { i++; break; }
        p += len + 1;
    }
    return i;
}

static void store(menu *m, int count, const char *const *keys, const char *const *values, const char *done) {
    char bad[64] = "";
    int reload = 0;
    m->failed = tgc_cfg_set(PA_ID, count, keys, values, &reload, bad, sizeof bad) < 0;
    snprintf(m->note, sizeof m->note, "%s", m->failed ? "Not saved" : done);
}

static tg_ui_item *row(menu *m, const char *id, int nth, const char *label, const char *detail, int kind) {
    if (m->n >= ROWS) return &m->item[ROWS - 1];
    m->id[m->n] = id; m->nth[m->n] = nth;
    tg_ui_item *it = &m->item[m->n++];
    *it = (tg_ui_item){ .label = pa_t(label), .detail = detail ? pa_t(detail) : NULL, .kind = kind };
    return it;
}

static void setting(menu *m, const char *key) {
    const int n = m->n;
    tgc_cfg_field *f = &m->field[n];
    if (n >= ROWS || !tgc_cfg_field_get(PA_ID, key, f) || tgc_cfg_get(PA_ID, key, m->raw[n], sizeof m->raw[0]) < 0) { if (n < ROWS) memset(f, 0, sizeof *f); return; }
    char *v = m->value[n];
    const char *label = strstr(key, "_color") ? "Color" : strstr(key, "_on") == key + strlen(key) - 3 ? "Show" : f->label;
    tg_ui_item *it = row(m, key, 0, label, NULL, TG_ITEM_CHOICE);
    it->detail = help(key); it->value = v;
    snprintf(v, sizeof m->value[0], "%s", pa_t(m->raw[n]));
    if (!strcmp(f->type, "bool")) {
        it->pos = m->raw[n][0] == '1';
        if (!pa_russian) it->kind = TG_ITEM_TOGGLE;             /* tg_ui writes ON and OFF itself */
        it->value = pa_russian ? pa_t(it->pos ? "On" : "Off") : it->pos ? "1" : "0";
    } else if (!strcmp(f->type, "int")) {
        char p[24], unit[16];
        it->kind = TG_ITEM_SLIDER; it->pos = atoi(m->raw[n]);
        part(f->opts, 0, p, sizeof p); it->min = atoi(p);
        part(f->opts, 1, p, sizeof p); it->max = atoi(p);
        part(f->opts, 3, unit, sizeof unit);
        const char *t = pa_t(unit);
        snprintf(v, sizeof m->value[0], "%d%s%s", it->pos, unit[0] && t[0] != '%' && strcmp(t, "°") ? " " : "", t);
    }
}

static void markers(menu *m) {
    char v[TGC_CFG_VALUE];
    const int secret = tgc_cfg_get(PA_ID, "gps", v, sizeof v) >= 0 && v[0] == '0';
    for (int i = 0; i < m->marks.n && m->n < ROWS; i++) {
        const pa_mark *k = &m->marks.m[i];
        char when[48];
        const int n = m->n;
        snprintf(when, sizeof when, "%s", pa_t("time unknown"));
        const time_t t = (time_t)k->wall;
        struct tm tm;
        if (k->wall > 1735689600 && localtime_r(&t, &tm)) strftime(when, sizeof when, "%d.%m.%Y %H:%M", &tm);
        snprintf(m->label[n], sizeof m->label[n], "%s  %s", pa_t(k->kind == PA_IMPACT ? "Crash" : k->kind == PA_DISARMED ? "Disarmed in flight" : k->kind == PA_SPOT ? "Spot" : "Link lost"), when);
        const int w = secret ? 0 : snprintf(m->detail[n], sizeof m->detail[n], "%.6f, %.6f, ", k->lat / 1e7, k->lon / 1e7);
        snprintf(m->detail[n] + w, sizeof m->detail[n] - (size_t)w, pa_t("zone %.0f m"), (double)k->zone_r);
        tg_ui_item *it = row(m, "@list", i, "", NULL, TG_ITEM_CHOICE);
        it->label = m->label[n]; it->detail = m->detail[n]; it->value = pa_t(m->marks.shown[i] ? "Shown" : "Hidden");
    }
    if (!m->marks.n) row(m, "@none", 0, "No markers yet", NULL, TG_ITEM_NOTE);
}

static void networks(menu *m) {
    char now[TGC_CFG_VALUE];
    if (!pa_getting_wifi(now, sizeof now)) now[0] = 0;
    for (int i = 0; i < m->nets && m->n < ROWS - 2; i++) {
        const pa_net *k = &m->net[i];
        const int n = m->n;
        tg_ui_item *it = row(m, "@net", i, "", NULL, TG_ITEM_ACTION);
        snprintf(m->label[n], sizeof m->label[n], "%s", k->name);
        it->label = m->label[n];
        it->detail = pa_t(k->kind > 1 ? "This kind is not supported" : !strcmp(now, k->name) ? "Chosen" : k->dbm > -60 ? "Strong signal" : k->dbm > -75 ? "Medium signal" : "Weak signal");
        it->dot = !strcmp(now, k->name) ? TG_UI_DOT_GREEN : 0;
    }
    if (!m->nets) row(m, "@nonet", 0, "No networks found", NULL, TG_ITEM_NOTE);
    row(m, "@again", 0, "Look again", "Is the hotspot's page open on the phone?", TG_ITEM_ACTION);
}

static void build(menu *m) {
    char v[TGC_CFG_VALUE];
    memset(m->item, 0, sizeof m->item);
    memset(m->field, 0, sizeof m->field);
    m->n = 0;
    for (int i = 0; i < TABS; i++) m->is[i] = SWITCH[i] && tgc_cfg_get(PA_ID, SWITCH[i], v, sizeof v) >= 0 ? v[0] == '1' : -1;
    const int at = page(m);
    if (at == CRASH || at == MARKS) pa_marks_load(&m->marks);
    pa_mapfile f;
    const int have = (at == MAP || at == GET) && pa_map_open(&f) == 0;
    for (int i = 0; i < 8 && ROW[at][i]; i++) {
        const char *id = ROW[at][i];
        const int n = m->n;
        if (id[0] != '@') setting(m, id);
        else if (!strcmp(id, "@list")) markers(m);
        else if (!strcmp(id, "@nets")) networks(m);
        else if (!strcmp(id, "@forget") && pa_getting_wifi(v, sizeof v)) {
            tg_ui_item *it = row(m, id, 0, "Forget the network", NULL, TG_ITEM_ACTION);
            it->danger = 1;
            it->detail = pa_t("Its name and password go from the goggles");
        }
        else if (!strcmp(id, "@marks")) { snprintf(m->value[n], sizeof m->value[n], "%d", m->marks.n); row(m, id, 0, "Saved Markers", "Show, hide, delete", TG_ITEM_SUBMENU)->value = m->value[n]; }
        else if (!strcmp(id, "@spot")) row(m, id, 0, "Mark This Spot", "Where you stand, by the goggles' GPS", TG_ITEM_ACTION);
        else if (!strcmp(id, "@north")) row(m, id, 0, "Set North", "Look north, by a phone's compass, and press", TG_ITEM_ACTION);
        else if (!strcmp(id, "@gps1")) row(m, id, 0, "Off: no coordinates are read, shown or saved.", NULL, TG_ITEM_NOTE);
        else if (!strcmp(id, "@gps2")) row(m, id, 0, "The drone's own GPS goes on working.", NULL, TG_ITEM_NOTE);
        else if (!strcmp(id, "@presets")) for (int k = 0; k < PRESETS_N; k++) row(m, id, k, PRESET[k].name, PRESET[k].detail, TG_ITEM_ACTION);
        else if (!strcmp(id, "@reset")) row(m, id, 0, "Reset to Default", "All settings; the markers stay", TG_ITEM_ACTION)->danger = 1;
        else if (!strcmp(id, "@open")) { if (have) row(m, id, 0, "Open Map", "The map around you", TG_ITEM_SUBMENU); else row(m, id, 0, "No map on the goggles", NULL, TG_ITEM_NOTE); }
        else if (!strcmp(id, "@get")) row(m, id, 0, "Download Map", "Over your phone's Wi-Fi", TG_ITEM_SUBMENU);
        else if (!strcmp(id, "@delete") && have) {
            pa_pack p;
            tg_ui_item *it = row(m, id, 0, "Delete Map", NULL, TG_ITEM_ACTION);
            if (pa_pack_open(&p, f.b, f.size) == 0) pa_map_about(&f, &p, m->label[n], sizeof m->label[n], m->detail[n], sizeof m->detail[n]);
            else snprintf(m->label[n], sizeof m->label[n], "%s", pa_t("The map file is broken"));
            it->detail = m->label[n]; it->danger = 1;
        } else if (!strcmp(id, "@wifi")) {
            tg_ui_item *it = row(m, id, 0, "Phone's Wi-Fi", "Choose the network, type the password", TG_ITEM_SUBMENU);
            snprintf(m->value[n], sizeof m->value[n], "%s", pa_getting_wifi(v, sizeof v) ? v : pa_t("not set"));
            it->value = m->value[n];
        } else if (!strcmp(id, "@download")) row(m, id, 0, "Download", "Shows the size first", TG_ITEM_ACTION);
    }
    if (have) pa_map_close(&f);
    int *s = &m->sel[at];
    if (*s >= m->n) *s = m->n - 1;
    if (*s < 0) *s = 0;
    *s = tg_ui_move(m->item, m->n, *s, 0);
}

/* What the keys do, in Russian: tg_ui has written it in English at the pane's foot */
static void hint(tg_ui *ui, const menu *m, int kind) {
    enum { X = 340 + 26 + 300 + 24, Y = 70 + 940 - 26 - 37, WIDE = 340 + 1240 - 26 - X };
    char t[160];
    const char *does = kind == TG_ITEM_CHOICE && page(m) == MARKS ? "Влево, вправо: показать, скрыть   OK: удалить   " : kind == TG_ITEM_CHOICE || kind == TG_ITEM_SLIDER ? "Влево, вправо: изменить   "
        : kind == TG_ITEM_SUBMENU ? "OK: открыть   " : kind == TG_ITEM_ACTION ? "OK: выполнить   " : "";
    if (!m->focus) snprintf(t, sizeof t, "Вверх, вниз: раздел   OK: открыть   Назад: закрыть");
    else snprintf(t, sizeof t, "%sНазад: %s", does, m->below ? "вернуться" : "главное меню");
    tg_ui_rect(ui, X, Y - 2, WIDE, 40, 0, 0xff0b1315u);                /* the card's colour */
    tg_ui_text(ui, TG_FONT_SMALL, X, Y, t, 0xffa3b5b7u);
}

static void draw(tg_ui *ui, menu *m) {
    static const int icons[TABS] = { TG_ICON_FAULT, TG_ICON_CAST, TG_ICON_SIGNAL, TG_ICON_PICTURE, TG_ICON_PERSON, TG_ICON_DISPLAY, TG_ICON_SETTINGS };
    tg_ui_tab tabs[TABS] = { 0 };
    char title[96];
    const int p = page(m);
    for (int i = 0; i < TABS; i++) tabs[i] = (tg_ui_tab){ .label = pa_t(NAME[i][0]), .icon = icons[i], .dot = m->is[i] < 0 ? 0 : m->is[i] ? TG_UI_DOT_GREEN : TG_UI_DOT_GREY };
    /* only as many rows as fit: tg_ui would write "more" below them */
    const int at = m->sel[p], first = m->n <= SEEN || at < SEEN - 1 ? 0 : at + 2 > m->n ? m->n - SEEN : at + 2 - SEEN;
    if (m->n > SEEN) snprintf(title, sizeof title, "%s  %d / %d", pa_t(NAME[p][1]), at + 1, m->n); else snprintf(title, sizeof title, "%s", pa_t(NAME[p][1]));
    const tg_ui_screen s = {
        .tabs = tabs, .ntabs = TABS, .tab = m->tab, .focus = m->focus, .dim_rail = m->below != 0, .head = { .title = title, .note = m->note[0] ? pa_t(m->note) : NULL, .note_failed = m->failed },
        .items = m->item + first, .n = m->n < SEEN ? m->n : SEEN, .sel = m->focus ? at - first : -1, .hint = !m->focus ? "BACK  close" : m->below ? "BACK  up" : "BACK  menu",
    };
    tg_ui_pane(ui, &s);
    if (pa_russian) hint(ui, m, m->focus && at >= 0 && at < m->n ? m->item[at].kind : -1);
    tg_ui_present(ui);
}

static void set_one(menu *m, int i, const char *value) {
    const char *k = m->field[i].key;
    store(m, 1, &k, &value, "Saved");
}

static void slide(menu *m, int i, int way) {
    char step[16], v[16];
    part(m->field[i].opts, 2, step, sizeof step);
    int to = m->item[i].pos + way * (atoi(step) > 0 ? atoi(step) : 1);
    if (to < m->item[i].min) to = m->item[i].min;
    if (to > m->item[i].max) to = m->item[i].max;
    snprintf(v, sizeof v, "%d", to);
    if (to != m->item[i].pos) set_one(m, i, v);
}

/* left or right on a choice, a switch or a marker */
static void turn(menu *m, int i, int way) {
    if (!m->field[i].key[0]) {
        if (!is(m, i, "@list") || m->nth[i] >= m->marks.n) return;
        m->marks.shown[m->nth[i]] = !m->marks.shown[m->nth[i]];
        m->failed = pa_marks_save(&m->marks) < 0;
        snprintf(m->note, sizeof m->note, "%s", m->failed ? "Not saved" : "Saved");
        return;
    }
    if (!strcmp(m->field[i].type, "bool")) { set_one(m, i, m->item[i].pos ? "0" : "1"); return; }
    char v[TGC_CFG_VALUE];
    const int n = part(m->field[i].opts, -1, NULL, 0);
    int at = 0;
    for (int k = 0; k < n; k++) { part(m->field[i].opts, k, v, sizeof v); if (!strcmp(v, m->raw[i])) at = k; }
    if (n < 1) return;
    part(m->field[i].opts, (at + way + n) % n, v, sizeof v);
    set_one(m, i, v);
}

static int ask(tg_ui *ui, const char *title, const char *text, const char *yes, const char *no) { return tg_ui_dialog(ui, pa_t(title), pa_t(text), pa_t(yes), pa_t(no), 1); }

static void say(menu *m, int failed, const char *text) { m->failed = failed; snprintf(m->note, sizeof m->note, "%s", text); }

/* For the columns over Real View: how the head sensor counts when the pilot looks north */
static void set_north(menu *m) {
    float yaw, pitch, roll;
    char b[128], boot[64] = "", path[512];
    const char *dir = getenv("TG_RUN_DIR");
    int known = 0;
    for (int i = 0; i < 40 && !(known = pa_head_read(tgc_mono_ms(), &yaw, &pitch, &roll)); i++) tgc_sleep_ms(100);
    pa_head_close();
    if (!known) { say(m, 1, "No head sensor now"); return; }
    if (tg_status_read("/proc/sys/kernel/random/boot_id", boot, sizeof boot) < 0) { say(m, 1, "Not saved"); return; }
    boot[strcspn(boot, "\r\n")] = 0;
    const int n = snprintf(b, sizeof b, "%.1f %s\n", (double)yaw, boot);
    const int bad = tgc_write_atomic(tgc_join(path, sizeof path, dir && *dir ? dir : ".", PA_NORTH), b, (size_t)n, 0644) < 0;
    say(m, bad, bad ? "Not saved" : "North is set");
}

static int gps_off(menu *m) {
    if (m->is[GPS]) return 0;
    say(m, 1, "GPS is off");
    return 1;
}

static void mark_spot(menu *m) {
    pa_fix at;
    int fresh;
    if (gps_off(m)) return;
    if (!pa_place_read(tgc_mono_ms(), &at, &fresh)) { say(m, 1, "No GPS in the goggles yet"); return; }
    const pa_mark k = { .kind = PA_SPOT, .wall = time(NULL), .lat = at.lat, .lon = at.lon, .zone_r = 5 };
    pa_marks_add(&m->marks, &k);
    const int bad = pa_marks_save(&m->marks) < 0;
    say(m, bad, bad ? "Not saved" : "Marked");
}

static void go(menu *m, int to) { m->below = to; m->sel[to] = 0; m->focus = 1; }

/* 0, or -1: leave, 1: to the map's window */
static int press(tg_ui *ui, menu *m) {
    const int i = m->sel[page(m)];
    if (i < 0 || i >= m->n) return 0;
    if (m->field[i].key[0]) { if (m->item[i].kind != TG_ITEM_SLIDER) turn(m, i, 1); return 0; }
    if (is(m, i, "@marks")) go(m, MARKS);
    else if (is(m, i, "@get")) go(m, GET);
    else if (is(m, i, "@wifi") || is(m, i, "@again")) {
        const int r = pa_getting_scan(ui, m->net, &m->nets);
        if (r < 0) return -1;
        if (r) go(m, WIFI);
    } else if (is(m, i, "@net")) {
        const pa_net *k = &m->net[m->nth[i]];
        const char *said = NULL;
        if (k->kind > 1) { say(m, 1, "Not supported"); return 0; }
        const int r = pa_getting_join(ui, k, &said);
        if (said) say(m, r <= 0, said);
        if (r < 0) return -1;
        if (r) { m->below = GET; m->sel[GET] = 4; }
    } else if (is(m, i, "@forget")) {
        const int bad = pa_getting_forget() < 0;
        say(m, bad, bad ? "Not saved" : "Forgotten");
    }
    else if (is(m, i, "@open")) return 1;
    else if (is(m, i, "@spot")) mark_spot(m);
    else if (is(m, i, "@north")) set_north(m);
    else if (is(m, i, "@download")) {
        const char *said = NULL;
        if (gps_off(m)) return 0;
        const int r = pa_getting(ui, &said);
        if (said) say(m, r <= 0, said);
        if (r < 0) return -1;
        if (r > 0) { m->below = 0; m->sel[MAP] = 0; }
    } else if (is(m, i, "@delete")) {
        const int sure = ask(ui, "Delete the map?", "It can be downloaded again. The crash markers stay.", "Delete", "Keep");
        if (sure < 0) return -1;
        if (sure) { const int bad = pa_map_delete() < 0; say(m, bad, bad ? "Not deleted" : "Deleted"); }
    } else if (is(m, i, "@list")) {
        const int sure = ask(ui, "Delete this marker?", "It cannot be brought back.", "Delete", "Keep");
        if (sure < 0) return -1;
        if (!sure) return 0;
        pa_marks_drop(&m->marks, m->nth[i]);
        const int bad = pa_marks_save(&m->marks) < 0;
        say(m, bad, bad ? "Not saved" : "Deleted");
    } else if (is(m, i, "@presets")) {
        const preset *p = &PRESET[m->nth[i]];
        const char *keys[5], *values[5];
        int n = 0;
        for (; n < 5 && p->set[n * 2]; n++) { keys[n] = p->set[n * 2]; values[n] = p->set[n * 2 + 1]; }
        store(m, n, keys, values, "Preset is on");
    } else if (is(m, i, "@reset")) {
        static tgc_cfg_field all[32];
        const char *keys[32], *values[32];
        const int sure = ask(ui, "Reset to Default?", "All settings of Pilot Assist go back. The crash markers stay.", "Reset", "Cancel");
        if (sure < 0) return -1;
        if (!sure) return 0;
        const int have = tgc_cfg_fields(PA_ID, all, 32);
        int n = 0;
        for (; n < have && n < 32; n++) { keys[n] = all[n].key; values[n] = all[n].def; }
        store(m, n, keys, values, "Done");
    }
    return 0;
}

/* The map is a program of its own and there is only one window at a time: this one gives way to it, and it comes back here */
static void to_map(void) {
    char path[512];
    const ssize_t n = readlink("/proc/self/exe", path, sizeof path - 1);
    if (n <= 0) return;
    path[n] = 0;
    char *s = strrchr(path, '/');
    if (!s) return;
    strcpy(s, "/map");
    execl(path, path, "menu", (char *)NULL);
}

int main(int argc, char **argv) {
    static menu m;
    const int from_map = argc > 1 && !strcmp(argv[1], "map");
    pa_tongue();
    pa_tongue_fonts();
    tg_ui *ui = tg_ui_open_popup(PA_ID);
    for (int i = 0; from_map && !ui && i < 10; i++) { tgc_sleep_ms(100); ui = tg_ui_open_popup(PA_ID); }     /* the map's window may still be going */
    if (!ui) return 1;
    if (from_map) { m.tab = MAP; m.focus = 1; }
    tg_ui_key_sounds(ui);
    int leave = 0;
    while (!leave) {
        build(&m);
        draw(ui, &m);
        const int k = tg_ui_key(ui, m.note[0] ? 2500 : -1), p = page(&m);
        const int i = m.sel[p], kind = m.focus && i >= 0 && i < m.n ? m.item[i].kind : -1;
        m.note[0] = 0; m.failed = 0;
        if (k == TG_UI_EXIT) break;
        const int sideways = k == TG_UI_LEFT || k == TG_UI_RIGHT, way = k == TG_UI_RIGHT ? 1 : -1;
        if (k == TG_UI_BACK || (k == TG_UI_LEFT && kind != TG_ITEM_SLIDER && kind != TG_ITEM_CHOICE && kind != TG_ITEM_TOGGLE)) {
            if (m.below) m.below = m.below == WIFI ? GET : 0;
            else if (m.focus) m.focus = 0;
            else if (k == TG_UI_BACK) break;
        } else if (!m.focus) {
            if (k == TG_UI_UP && m.tab > 0) m.tab--;
            else if (k == TG_UI_DOWN && m.tab < TABS - 1) m.tab++;
            else if (k == TG_UI_OK || k == TG_UI_RIGHT) { m.focus = 1; m.sel[m.tab] = 0; }
        } else if (k == TG_UI_UP) m.sel[p] = tg_ui_move(m.item, m.n, i, -1);
        else if (k == TG_UI_DOWN) m.sel[p] = tg_ui_move(m.item, m.n, i, 1);
        else if (sideways && kind == TG_ITEM_SLIDER) slide(&m, i, way);
        else if (sideways && (kind == TG_ITEM_CHOICE || kind == TG_ITEM_TOGGLE)) turn(&m, i, way);
        else if (k == TG_UI_OK || (k == TG_UI_RIGHT && kind == TG_ITEM_SUBMENU)) leave = press(ui, &m);
    }
    tg_ui_close(ui);
    if (leave > 0) to_map();
    return 0;
}
