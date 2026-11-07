/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * input.h -- touch input for the Kobo Clara Colour (cyttsp5_mt).
 *
 * Protocol B multitouch: the panel reports 1448x1072 native coordinates while
 * the display is 1072x1448, so raw coordinates must be transformed before use.
 */
#ifndef INPUT_H
#define INPUT_H

typedef struct {
    int x, y;        /* raw panel coordinates */
    int start_x, start_y;
    int max_x, max_y, min_x, min_y;
} Tap;

int  input_open(const char *dev);
void input_close(int fd);

/* Wait up to timeout_ms for a completed touch. Returns 1 on tap, 0 on timeout,
 * -1 on error. */
int  input_wait_tap(int fd, Tap *out, int timeout_ms);

/* Event-level API for drag interactions (sliders).
 * Returns 0 = timeout, 1 = press, 2 = move, 3 = release, -1 = error. */
int  input_wait_event(int fd, Tap *out, int timeout_ms);

/* As input_wait_event, also watching other fds. Returns INPUT_EXTRA with
 * *ready = index into extra[] when one of them is readable. start_x/start_y are
 * always valid: where this contact began. */
#define INPUT_EXTRA 4
int  input_wait_multi(int fd, const int *extra, int nextra, Tap *out,
                      int timeout_ms, int *ready);

/* 1 if more touch events are already waiting. */
int  input_pending(int fd);

/* Throw away everything that happened while the UI was busy, and ignore the
 * rest of any contact still in progress. */
void input_discard(int fd);

/* Affine map: screen = (a*rx + b*ry + c, d*rx + e*ry + f) */
typedef struct { float a, b, c, d, e, f; } TapMap;

void tapmap_identity(TapMap *m);
void tapmap_rotation(TapMap *m, int screen_w);
void tapmap_apply(const TapMap *m, int rx, int ry, int *sx, int *sy);

/* Fit an axis-aligned rotation/flip from 4 corner taps in this order:
 * (0,0), (W,0), (0,H), (W,H) -> top-left, top-right, bottom-left, bottom-right.
 * Returns 1 on success. */
int  tapmap_calibrate(TapMap *m, const Tap taps[4], int screen_w, int screen_h);

int  tapmap_save(const TapMap *m, const char *path);
int  tapmap_load(TapMap *m, const char *path);

#endif
