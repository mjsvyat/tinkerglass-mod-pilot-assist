/* keys.h - a keyboard for the joystick: the goggles have none. SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef PA_KEYS_H
#define PA_KEYS_H
#include "tg_ui.h"
/* Asks for a Wi-Fi password, 8 to 63 characters; text holds what is there already and gets the new one (64 bytes at least).
 * 1: done, 0: given up, -1: leave */
int pa_keys_password(tg_ui *ui, const char *network, char *text);
#endif
