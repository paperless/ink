/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * eink.h -- telling the e-ink panel to show what's in the framebuffer. On this Kobo (MT8113, the hwtcon driver)
 * that's two ioctls on /dev/fb0. A refresh returns once the panel has taken it, usually well before it's visible.
 */
#ifndef EINK_H
#define EINK_H
/* This driver's own numbers, from /sys/devices/platform/14000000.hwtcon/waveform_modes. They differ from other Kobos.
 * Measured on this panel: DU 185 ms and A2 114 ms are black and white only, and A2 ghosts. GC16, GL16 and GLR16 all
 * take 291 ms with full greys. GCK16 and GLKW16 take 361 ms. GCC16 and GLRC16 take 550 to 570 ms. */
enum { EINK_DU = 1, EINK_GC16 = 2, EINK_GL16 = 3, EINK_GLR16 = 4, EINK_A2 = 6, EINK_GCK16 = 8, EINK_GLKW16 = 9, EINK_GCC16 = 10, EINK_GLRC16 = 11 };
/* A region in framebuffer pixels. flash: a full update, which clears ghosting and blinks. wait: return when the panel has
 * finished. Returns 0, or -1 with errno set. */
int eink_refresh(int fb_fd, int x, int y, int w, int h, int waveform, int flash, int wait);
#endif
