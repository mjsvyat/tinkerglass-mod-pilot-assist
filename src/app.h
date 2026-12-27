/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef PA_APP_H
#define PA_APP_H

#define PA_ID "mjsvyat_pilot_assist"            /* mod.json's */
#define PA_STATE "pilotd.state"                 /* in the run folder: that it runs (mod.json's menu) */
#define PA_VIEW "view.open"                     /* in the run folder, tap.c's: it is there while DJI's Real View is open, for a pilotd that starts then */
#define PA_NORTH "north.txt"                    /* in the run folder, the menu's: the head's yaw when the pilot looked north, and the boot it belongs to */
#define PA_MAP "map.pam"                        /* in the data folder, or in PA_MAP_TMP until the goggles are switched off */
#define PA_MAP_TMP "/tmp/" PA_ID
#define PA_MARKS "marks.txt"                    /* in the data folder */

/* tap.c to pilotd: an abstract datagram socket. A packet is this and one DisplayPort payload. */
#define PA_SOCKET "\0" PA_ID ".osd"
#define PA_PAYLOAD 512
typedef struct { unsigned magic; unsigned len; long long ms; unsigned char data[PA_PAYLOAD]; } pa_packet;
#define PA_MAGIC 0x31415041u
#define PA_PACKET_HEAD 16
/* The same packet about DJI's Real View (the goggles' cameras). data[0]: PA_VIEW_ASKED, a double tap waits until the overlay layer is
 * DJI's again, data[1]: with the drone's picture in a corner; PA_VIEW_STATE, what DJI's VstManager tells its menus: data[1] 0 closed, else open; data[2] PA_VIEW_SWITCHING while it changes */
#define PA_MAGIC_VIEW 0x31565041u
#define PA_VIEW_ASKED 1
#define PA_VIEW_STATE 2
#define PA_VIEW_SWITCHING 2
/* The same packet with one byte: how good the picture's signal is, percent, as DJI's menus show it */
#define PA_MAGIC_SIGNAL 0x31535041u

#endif
