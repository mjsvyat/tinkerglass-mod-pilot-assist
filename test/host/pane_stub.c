/* pane_stub.c - the display layer for the PC: counts the pictures. A file "crash" in the run folder makes it fall over once.
 * SPDX-License-Identifier: AGPL-3.0-or-later */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "../../src/dev/pane.h"
static int ours; static unsigned shown, full;
int pa_ar_stop(int was) { printf("AR service stopped (ours before: %d)\n", was); fflush(stdout); return ours = 1, 0; }
int pa_ar_ours(void) { return ours; }
void pa_ar_start(void) { puts("AR service started again"); fflush(stdout); ours = 0; }
int pa_pane_open(void) { puts("overlay opened"); fflush(stdout); return 0; }
void pa_pane_place(void) { if (!access("crash", F_OK)) { unlink("crash"); raise(SIGSEGV); } }
int pa_pane_show(const pa_canvas *c) { shown++; full += c->lit > 0; return 0; }
void pa_pane_close(void) { printf("overlay closed: %u pictures, %u with something on them\n", shown, full); fflush(stdout); }
