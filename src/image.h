/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * image.h -- JPEG/PNG/GIF decode and downscale (image.c). Every function returns a malloc'd RGB buffer, 3 bytes a
 * pixel, or 0 when the image is unreadable or too big.
 */
#ifndef INK_IMAGE_H
#define INK_IMAGE_H

#include <stddef.h>

/* Area-average downscale into a box, keeping the aspect ratio. Never scales up. */
unsigned char *img_scale_to_box(const unsigned char *src, int sw, int sh, int box_w, int box_h, int *ow, int *oh);
/* Decode an image held in memory, at its own size. */
unsigned char *img_load_mem(const unsigned char *buf, int len, int *w, int *h);
/* A cover: decode a file and fit it in the box, refusing what doesn't look like a cover (tiny, the wrong shape, a
 * page scan). err gets the reason, and may be 0. */
unsigned char *img_load_scaled(const char *path, int box_w, int box_h, int *ow, int *oh, char *err, size_t errlen);
/* A picture in a book: decode a file and fit it in the box, whatever its shape. */
unsigned char *img_load_fit(const char *path, int box_w, int box_h, int *ow, int *oh);
/* The reader's full screen view, including small illustrations. */
unsigned char *img_load_zoom(const char *path, int box_w, int box_h, int *ow, int *oh);
/* An image file's size, read from its header without decoding it. 1 when known. */
int img_info(const char *path, int *w, int *h);

#endif
