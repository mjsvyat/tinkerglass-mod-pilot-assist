/* pane_stub.c - the display layer for the PC: counts the pictures. A file "crash" in the run folder makes it fall over once.
 * SPDX-License-Identifier: AGPL-3.0-or-later */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "../../src/dev/pane.h"
static unsigned shown, full;
/* DJI's AR service is the file "ar.stopped", another mod on the layer the file "other" */
int pa_ar_on(void) { return access("ar.stopped", F_OK) != 0; }
int pa_ar_stop(void) { const int on = pa_ar_on(); if (on) fclose(fopen("ar.stopped", "w")); printf("AR service %s\n", on ? "stopped" : "was off already"); fflush(stdout); return on; }
void pa_ar_start(void) { unlink("ar.stopped"); puts("AR service started again"); fflush(stdout); }
int pa_pane_others(void) { return !access("other", F_OK); }
int pa_pane_open(void) { const int no = pa_pane_others(); puts(no ? "overlay: another mod has it" : "overlay opened"); fflush(stdout); return -no; }
void pa_pane_place(void) { if (!access("crash", F_OK)) { unlink("crash"); raise(SIGSEGV); } }
int pa_pane_show(const pa_canvas *c) { shown++; full += c->lit > 0; return 0; }
void pa_pane_close(void) { printf("overlay closed: %u pictures, %u with something on them\n", shown, full); fflush(stdout); }
