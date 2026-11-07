/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "input.h"
#include "touch.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>
#include <time.h>
#include <sys/ioctl.h>
#include <linux/input.h>

int input_open(const char *dev) {
    int fd = open(dev, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    /* drain anything queued so a stale event cannot be mistaken for a tap */
    struct input_event ev[32];
    while (read(fd, ev, sizeof ev) > 0) { }
    return fd;
}

void input_close(int fd) {
    if (fd >= 0) close(fd);
}

static long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

int input_wait_tap(int fd, Tap *out, int timeout_ms) {
    long deadline = now_ms() + timeout_ms;
    int rx = -1, ry = -1;          /* latest position: MT preferred, ABS fallback */
    int absx = -1, absy = -1;
    int down = 0;
    int first_x = -1, first_y = -1;
    int mnx = 0, mxx = 0, mny = 0, mxy = 0;

    while (now_ms() < deadline) {
        int left = (int)(deadline - now_ms());
        if (left <= 0) break;
        struct pollfd p = { fd, POLLIN, 0 };
        int r = poll(&p, 1, left > 200 ? 200 : left);
        if (r < 0 && errno != EINTR) return -1;
        if (r <= 0) continue;

        struct input_event ev[64];
        ssize_t n = read(fd, ev, sizeof ev);
        if (n <= 0) continue;
        int cnt = (int)(n / (ssize_t)sizeof(struct input_event));

        for (int i = 0; i < cnt; i++) {
            struct input_event *e = &ev[i];

            if (e->type == EV_ABS) {
                switch (e->code) {
                case ABS_MT_POSITION_X: rx = e->value; break;
                case ABS_MT_POSITION_Y: ry = e->value; break;
                case ABS_X: absx = e->value; break;
                case ABS_Y: absy = e->value; break;
                case ABS_MT_TRACKING_ID:
                    /* this panel keeps this at 0 for the whole touch; it is a
                     * START marker, never a release marker */
                    if (e->value >= 0 && !down) {
                        down = 1;
                        first_x = rx; first_y = ry;
                        mnx = mxx = rx; mny = mxy = ry;
                    }
                    break;
                default: break;
                }
            } else if (e->type == EV_KEY && e->code == BTN_TOUCH) {
                if (e->value) {
                    if (!down) {
                        down = 1;
                        first_x = rx; first_y = ry;
                        mnx = mxx = rx; mny = mxy = ry;
                    }
                } else if (down) {
                    /* release: this is the authoritative tap boundary */
                    down = 0;
                    if (out) {
                        int px = (rx >= 0) ? rx : absx;
                        int py = (ry >= 0) ? ry : absy;
                        out->x = px; out->y = py;
                        out->start_x = first_x; out->start_y = first_y;
                        out->min_x = mnx; out->max_x = mxx;
                        out->min_y = mny; out->max_y = mxy;
                    }
                    return 1;
                }
            }

            if (down) {
                int cx = (rx >= 0) ? rx : absx;
                int cy = (ry >= 0) ? ry : absy;
                if (cx >= 0) { if (cx < mnx) mnx = cx; if (cx > mxx) mxx = cx; }
                if (cy >= 0) { if (cy < mny) mny = cy; if (cy > mxy) mxy = cy; }
            }
        }
    }
    return 0;
}

/* Event API. All kernel events go through one parser and one buffer: nothing
 * read from the fd is ever discarded when an event is returned part-way through
 * a batch. Losing the rest of a batch used to lose releases, which left `down`
 * stuck and made the next tap vanish. */
static struct input_event g_buf[64];
static int g_buf_n = 0, g_buf_i = 0;
static TouchParser g_touch;
static int g_touch_ready = 0;
static int g_ignore_contact = 0;      /* drop events until this contact ends */

static void touch_out(Tap *out) {
    if (!out) return;
    out->x = g_touch.x; out->y = g_touch.y;
    out->start_x = g_touch.start_x; out->start_y = g_touch.start_y;
    out->min_x = out->max_x = g_touch.x;
    out->min_y = out->max_y = g_touch.y;
}

/* Parse what is already buffered; returns a TOUCH_* event or 0. */
static int drain_buffer(Tap *out) {
    int d = touch_take_deferred(&g_touch);
    if (d) {
        if (g_ignore_contact) { g_ignore_contact = 0; }
        else { touch_out(out); return d; }
    }
    while (g_buf_i < g_buf_n) {
        struct input_event *e = &g_buf[g_buf_i++];
        int r = touch_feed(&g_touch, e->type, e->code, e->value);
        if (!r) continue;
        if (g_ignore_contact) {
            if (r == TOUCH_RELEASE) g_ignore_contact = 0;
            if (r == TOUCH_PRESS && touch_take_deferred(&g_touch)) g_ignore_contact = 0;
            continue;
        }
        touch_out(out);
        return r;
    }
    return 0;
}

int input_wait_multi(int fd, const int *extra, int nextra, Tap *out,
                     int timeout_ms, int *ready) {
    if (!g_touch_ready) { touch_init(&g_touch); g_touch_ready = 1; }
    long deadline = now_ms() + timeout_ms;
    if (ready) *ready = -1;

    for (;;) {
        int r = drain_buffer(out);
        if (r) return r;

        long left = deadline - now_ms();
        if (left < 0) left = 0;

        struct pollfd p[9];
        int n = 0;
        p[n].fd = fd; p[n].events = POLLIN; p[n].revents = 0; n++;
        for (int i = 0; i < nextra && n < 9; i++) {
            p[n].fd = extra[i]; p[n].events = POLLIN; p[n].revents = 0; n++;
        }
        int pr = poll(p, n, left > 500 ? 500 : (int)left);
        if (pr < 0 && errno != EINTR) return -1;
        if (pr > 0) {
            for (int i = 1; i < n; i++)
                if (p[i].revents & POLLIN) {
                    if (ready) *ready = i - 1;
                    return INPUT_EXTRA;
                }
            if (p[0].revents & POLLIN) {
                ssize_t got = read(fd, g_buf, sizeof g_buf);
                if (got > 0) {
                    g_buf_n = (int)(got / (ssize_t)sizeof(struct input_event));
                    g_buf_i = 0;
                }
            }
            continue;
        }
        if (left <= 0) return 0;
    }
}

int input_wait_event(int fd, Tap *out, int timeout_ms) {
    return input_wait_multi(fd, 0, 0, out, timeout_ms, 0);
}

int input_pending(int fd) {
    if (g_buf_i < g_buf_n) return 1;
    struct pollfd p = { fd, POLLIN, 0 };
    return poll(&p, 1, 0) > 0;
}

void input_discard(int fd) {
    if (!g_touch_ready) { touch_init(&g_touch); g_touch_ready = 1; }
    for (;;) {
        while (g_buf_i < g_buf_n) {
            struct input_event *e = &g_buf[g_buf_i++];
            touch_feed(&g_touch, e->type, e->code, e->value);
        }
        touch_take_deferred(&g_touch);
        struct pollfd p = { fd, POLLIN, 0 };
        if (poll(&p, 1, 0) <= 0) break;
        ssize_t got = read(fd, g_buf, sizeof g_buf);
        if (got <= 0) break;
        g_buf_n = (int)(got / (ssize_t)sizeof(struct input_event));
        g_buf_i = 0;
    }
    g_touch.pending_press = 0;
    /* a finger still resting on the glass must not become a new action */
    g_ignore_contact = g_touch.down;
}

/* ---------- coordinate mapping ---------- */

/* Screen is the panel rotated 90 degrees: sx = (W-1) - ry, sy = rx.
 * Derived from an observed physical tap, not from documentation. */
void tapmap_rotation(TapMap *m, int screen_w) {
    m->a = 0; m->b = -1; m->c = (float)(screen_w - 1);
    m->d = 1; m->e = 0;  m->f = 0;
}

void tapmap_identity(TapMap *m) {
    m->a = 1; m->b = 0; m->c = 0;
    m->d = 0; m->e = 1; m->f = 0;
}

void tapmap_apply(const TapMap *m, int rx, int ry, int *sx, int *sy) {
    if (sx) *sx = (int)(m->a * rx + m->b * ry + m->c + 0.5f);
    if (sy) *sy = (int)(m->d * rx + m->e * ry + m->f + 0.5f);
}

/* The panel is mounted rotated relative to the display, so the mapping is a
 * permutation with optional sign flip. Derive it from the physical corners
 * rather than assuming a direction. */
int tapmap_calibrate(TapMap *m, const Tap taps[4], int screen_w, int screen_h) {
    const Tap *tl = &taps[0], *tr = &taps[1], *bl = &taps[2], *br = &taps[3];
    if (tl->x < 0 || tr->x < 0 || bl->x < 0 || br->x < 0) return 0;

    int vxx = tr->x - tl->x, vxy = tr->y - tl->y;
    int vyx = bl->x - tl->x, vyy = bl->y - tl->y;

    m->a = m->b = 0;
    if (abs(vxx) >= abs(vxy)) {
        if (!vxx) return 0;
        m->a = (float)(screen_w - 1) / (float)vxx;
    } else {
        if (!vxy) return 0;
        m->b = (float)(screen_w - 1) / (float)vxy;
    }
    m->c = -(m->a * tl->x + m->b * tl->y);

    m->d = m->e = 0;
    if (abs(vyy) >= abs(vyx)) {
        if (!vyy) return 0;
        m->e = (float)(screen_h - 1) / (float)vyy;
    } else {
        if (!vyx) return 0;
        m->d = (float)(screen_h - 1) / (float)vyx;
    }
    m->f = -(m->d * tl->x + m->e * tl->y);

    /* validate against the fourth corner */
    int px, py;
    tapmap_apply(m, br->x, br->y, &px, &py);
    int ex = px - (screen_w - 1), ey = py - (screen_h - 1);
    if (ex < 0) ex = -ex;
    if (ey < 0) ey = -ey;
    fprintf(stderr, "calib: br predicted (%d,%d) actual (%d,%d) err=(%d,%d)\n",
            px, py, screen_w - 1, screen_h - 1, ex, ey);
    /* tolerate a fat-fingered corner (10% of the axis) */
    return (ex <= screen_w / 10 && ey <= screen_h / 10);
}

int tapmap_save(const TapMap *m, const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    fprintf(f, "%f %f %f\n%f %f %f\n", m->a, m->b, m->c, m->d, m->e, m->f);
    fclose(f);
    return 1;
}

int tapmap_load(TapMap *m, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int ok = fscanf(f, "%f %f %f %f %f %f",
                    &m->a, &m->b, &m->c, &m->d, &m->e, &m->f) == 6;
    fclose(f);
    return ok;
}
