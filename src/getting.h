/* getting.h - the menu's side of a download: runs getmap, shows how far it is, asks before anything large is taken.
 * SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef PA_GETTING_H
#define PA_GETTING_H
#include <stddef.h>
#include "tg_ui.h"
int pa_getting_wifi(char *name, size_t n);              /* 1: the phone's network is set in the Network mod */
#define PA_NETS 24
typedef struct { int dbm, kind; char name[40]; } pa_net;        /* kind: 0 open, 1 with a password, 2 not for us */
int pa_getting_scan(tg_ui *ui, pa_net *nets, int *n);           /* 1: looked, 0: not, -1: leave */
int pa_getting_join(tg_ui *ui, const pa_net *net, const char **said);   /* asks for the password, tries it and keeps it; as pa_getting */
int pa_getting_forget(void);
int pa_getting(tg_ui *ui, const char **said);           /* 1: the map is there, 0: not, -1: leave; said: a word for the menu, or NULL */
#endif
