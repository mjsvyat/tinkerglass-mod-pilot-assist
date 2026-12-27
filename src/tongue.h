/* tongue.h - speaks the language that the goggles are set to. SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef PA_TONGUE_H
#define PA_TONGUE_H
#define PA_DJI_SETTINGS "/data/us.db"
void pa_tongue(void);                   /* sets pa_russian; it stays as it was when the file cannot be read */
void pa_tongue_fonts(void);             /* before tg_ui_open: its fonts with Russian letters, the mod's own */
#endif
