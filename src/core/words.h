/* words.h - English or Russian, as the goggles are set. No I/O. SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef PA_WORDS_H
#define PA_WORDS_H
#include <stddef.h>
#include <stdint.h>
extern int pa_russian;
const char *pa_t(const char *english) __attribute__((format_arg(1)));  /* the same text when there is no other */
/* DJI's language number in its settings (an SQLite file, table user_settings_kv), -1: not found. 9 is Russian */
#define PA_DJI_RUSSIAN 9
int pa_dji_language(const uint8_t *db, size_t n);
#endif
