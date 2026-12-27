// SPDX-License-Identifier: AGPL-3.0-or-later
#include "keys.h"

#include <stdio.h>
#include <string.h>

#include "core/words.h"

enum { COLS = 10, LINES = 4, ACTIONS = 5, X0 = 364, Y0 = 356, CW = 112, CH = 96, GAP = 8, MOST = 63, LEAST = 8 };
enum { CASE, SIGNS, SPACE, ERASE, READY };

/* All that a Wi-Fi password may hold, but for " and \, which the Network mod does not take */
static const char *const LAYER[3][LINES] = {
    { "1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm._@" },
    { "1234567890", "QWERTYUIOP", "ASDFGHJKL-", "ZXCVBNM._@" },
    { "1234567890", "!@#$%^&*()", "-_=+[]{}<>", ".,:;/|?'~`" },
};

static void key(tg_ui *ui, int x, int y, int w, const char *label, int on, int strong) {
    const int font = strong ? TG_FONT_STRONG : TG_FONT_BODY;
    tg_ui_rect(ui, x, y, w, CH, 14, on ? 0xff5ed6c5u : strong ? 0xff16383au : 0xff152327u);
    tg_ui_text(ui, font, x + (w - tg_ui_text_width(ui, font, label)) / 2, y + (CH - tg_ui_line_height(ui, font)) / 2, label, on ? 0xff06201du : 0xffe8f1f2u);
}

static void draw(tg_ui *ui, const char *network, const char *text, int layer, int row, int col, const char *note) {
    char t[160], one[2] = "";
    snprintf(t, sizeof t, pa_t("Password: %s"), network);
    tg_ui_message(ui, t, "");
    /* the end of a long one */
    const char *from = text;
    while (*from && tg_ui_text_width(ui, TG_FONT_MONO, from) > COLS * (CW + GAP) - 260) from++;
    tg_ui_rect(ui, X0, 250, COLS * (CW + GAP) - GAP, 84, 14, 0xff050a0bu);
    tg_ui_outline(ui, X0, 250, COLS * (CW + GAP) - GAP, 84, 14, 2, 0xff2b5f5cu);
    const int end = X0 + 24 + tg_ui_text(ui, TG_FONT_MONO, X0 + 24, 250 + (84 - tg_ui_line_height(ui, TG_FONT_MONO)) / 2, from, 0xffffffffu);
    tg_ui_rect(ui, end + 4, 266, 4, 52, 0, 0xff5ed6c5u);
    snprintf(t, sizeof t, "%d / %d+", (int)strlen(text), LEAST);
    tg_ui_text(ui, TG_FONT_SMALL, X0 + COLS * (CW + GAP) - GAP - 24 - tg_ui_text_width(ui, TG_FONT_SMALL, t), 276, t, strlen(text) < LEAST ? 0xffa3b5b7u : 0xff3ec46du);
    for (int r = 0; r < LINES; r++) for (int c = 0; c < COLS; c++) {
        one[0] = LAYER[layer][r][c];
        key(ui, X0 + c * (CW + GAP), Y0 + r * (CH + GAP), CW, one, r == row && c == col, 0);
    }
    const char *const does[ACTIONS] = { layer == 1 ? "abc" : "ABC", layer == 2 ? "abc" : "#+=", pa_t("Space"), pa_t("Erase"), pa_t("Ready") };
    for (int a = 0; a < ACTIONS; a++) key(ui, X0 + a * 2 * (CW + GAP), Y0 + LINES * (CH + GAP), 2 * CW + GAP, does[a], row == LINES && col / 2 == a, 1);
    tg_ui_text(ui, TG_FONT_SMALL, X0, 900, note ? pa_t(note) : pa_t("Arrows: move   OK: type   BACK: leave"), note ? 0xffffb020u : 0xffa3b5b7u);
    tg_ui_present(ui);
}

int pa_keys_password(tg_ui *ui, const char *network, char *text) {
    int layer = 0, row = 0, col = 0;
    const char *note = NULL;
    for (;;) {
        draw(ui, network, text, layer, row, col, note);
        const int k = tg_ui_key(ui, -1), wide = row == LINES ? 2 : 1;
        const size_t n = strlen(text);
        note = NULL;
        if (k == TG_UI_EXIT) return -1;
        if (k == TG_UI_BACK) {
            if (!n) return 0;
            const int sure = tg_ui_dialog(ui, pa_t("Leave without the password?"), pa_t("What you typed will be lost."), pa_t("Leave"), pa_t("Go on typing"), 0);
            if (sure) return sure < 0 ? -1 : 0;
        }
        if (k == TG_UI_UP) row = (row + LINES) % (LINES + 1);
        if (k == TG_UI_DOWN) row = (row + 1) % (LINES + 1);
        if (k == TG_UI_LEFT) col = (col / wide * wide + COLS - wide) % COLS;
        if (k == TG_UI_RIGHT) col = (col / wide * wide + wide) % COLS;
        if (k != TG_UI_OK) continue;
        const int act = row == LINES ? col / 2 : -1;
        if (act == CASE) layer = layer == 1 ? 0 : 1;
        else if (act == SIGNS) layer = layer == 2 ? 0 : 2;
        else if (act == ERASE) { if (n) text[n - 1] = 0; }
        else if (act == READY) { if (n >= LEAST) return 1; note = "A Wi-Fi password has 8 characters or more"; }
        else if (n >= MOST) note = "A Wi-Fi password has 63 characters at most";
        else { text[n] = act == SPACE ? ' ' : LAYER[layer][row][col]; text[n + 1] = 0; }
    }
}
