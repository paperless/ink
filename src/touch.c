/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "touch.h"

/* linux/input-event-codes.h values, spelled out so this builds on the host */
#define EV_SYN 0
#define EV_KEY 1
#define EV_ABS 3
#define SYN_REPORT  0
#define SYN_DROPPED 3
#define BTN_TOUCH 0x14a
#define ABS_X 0
#define ABS_Y 1
#define ABS_MT_SLOT 0x2f
#define ABS_MT_POSITION_X 0x35
#define ABS_MT_POSITION_Y 0x36
#define ABS_MT_TRACKING_ID 0x39

void touch_init(TouchParser *p) {
    p->down = p->pending_press = p->pending_release = p->deferred_release = 0;
    p->dropping = 0;
    p->slot = 0; p->have_mt = 0; p->moved = 0;
    p->x = p->y = -1;
    p->start_x = p->start_y = -1;
}

static void begin_contact(TouchParser *p) {
    if (!p->down) { p->down = 1; p->pending_press = 1; }
}

int touch_feed(TouchParser *p, int type, int code, int value) {
    if (p->dropping) {
        /* Events were lost, so `down` cannot be trusted. Forget the contact:
         * the next real press starts clean instead of wedging the parser. */
        if (type == EV_SYN && code == SYN_REPORT) p->dropping = 0;
        return TOUCH_NONE;
    }

    if (type == EV_ABS) {
        switch (code) {
        case ABS_MT_SLOT: p->slot = value; break;
        case ABS_MT_TRACKING_ID:
            if (p->slot != 0) break;
            if (value >= 0) begin_contact(p);
            else if (p->down) p->pending_release = 1;
            break;
        case ABS_MT_POSITION_X:
            p->have_mt = 1;
            if (p->slot == 0 && p->x != value) { p->x = value; p->moved = 1; }
            break;
        case ABS_MT_POSITION_Y:
            p->have_mt = 1;
            if (p->slot == 0 && p->y != value) { p->y = value; p->moved = 1; }
            break;
        case ABS_X: if (!p->have_mt && p->x != value) { p->x = value; p->moved = 1; } break;
        case ABS_Y: if (!p->have_mt && p->y != value) { p->y = value; p->moved = 1; } break;
        default: break;
        }
        return TOUCH_NONE;
    }
    if (type == EV_KEY && code == BTN_TOUCH) {
        if (value) begin_contact(p);
        else if (p->down) p->pending_release = 1;
        return TOUCH_NONE;
    }
    if (type != EV_SYN) return TOUCH_NONE;

    if (code == SYN_DROPPED) {
        p->down = p->pending_press = p->pending_release = p->deferred_release = 0;
        p->dropping = 1;
        return TOUCH_NONE;
    }
    if (code != SYN_REPORT) return TOUCH_NONE;

    if (p->pending_press) {
        p->pending_press = 0;
        p->moved = 0;
        p->start_x = p->x; p->start_y = p->y;
        if (p->pending_release) {
            p->pending_release = 0;
            p->down = 0;
            p->deferred_release = 1;
        }
        return TOUCH_PRESS;
    }
    if (p->pending_release) {
        p->pending_release = 0;
        p->down = 0;
        return TOUCH_RELEASE;
    }
    if (p->down && p->moved) {
        p->moved = 0;
        return TOUCH_MOVE;
    }
    return TOUCH_NONE;
}

int touch_take_deferred(TouchParser *p) {
    if (p->deferred_release) { p->deferred_release = 0; return TOUCH_RELEASE; }
    return TOUCH_NONE;
}

int touch_classify(int x0, int y0, int x1, int y1) {
    int dx = x1 - x0, dy = y1 - y0;
    int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    if (adx <= GESTURE_TAP_SLOP && ady <= GESTURE_TAP_SLOP) return GESTURE_TAP;
    if (adx >= GESTURE_SWIPE_MIN && adx > ady * 3 / 2)
        return dx < 0 ? GESTURE_SWIPE_LEFT : GESTURE_SWIPE_RIGHT;
    return GESTURE_NONE;   /* a vague drag does nothing, rather than a wrong thing */
}
