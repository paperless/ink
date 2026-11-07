/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * touch.h -- pure touch-protocol parser, no I/O, so it can be unit tested on
 * the host with recorded event sequences.
 *
 * Rules that must not regress (see AGENTS.md):
 *  - A press is reported at SYN_REPORT, never at the tracking id: positions
 *    arrive after the tracking id in the same frame.
 *  - Only slot 0 moves the coordinates: a second finger or a palm must not.
 *  - One frame can hold both press and release; both are delivered, in order.
 */
#ifndef TOUCH_H
#define TOUCH_H

enum { TOUCH_NONE = 0, TOUCH_PRESS = 1, TOUCH_MOVE = 2, TOUCH_RELEASE = 3 };

typedef struct {
    int down, pending_press, pending_release, deferred_release;
    int dropping;               /* in a SYN_DROPPED gap */
    int slot, have_mt, moved;
    int x, y;                   /* latest position of the primary contact */
    int start_x, start_y;       /* where this contact began */
} TouchParser;

void touch_init(TouchParser *p);

/* Feed one raw event. Returns TOUCH_* when a gesture event completes. */
int touch_feed(TouchParser *p, int type, int code, int value);

/* A press and release can land in one frame; call after a TOUCH_PRESS. */
int touch_take_deferred(TouchParser *p);

/* Classify a finished contact, in screen coordinates. */
enum { GESTURE_NONE = 0, GESTURE_TAP, GESTURE_SWIPE_LEFT, GESTURE_SWIPE_RIGHT };
#define GESTURE_TAP_SLOP   44
#define GESTURE_SWIPE_MIN  90
int touch_classify(int x0, int y0, int x1, int y1);

#endif
