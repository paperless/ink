/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * image.c -- lazy JPEG/PNG decode + downscale for cover thumbnails.
 *
 * The device has no image library usable from a static musl binary, so the
 * decoder is embedded (stb_image, public domain). Covers are decoded once and
 * cached as raw RGB, which the grid blits directly.
 */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_GIF
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_STDIO
#include "stb_image.h"
#include "image.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Area-average downscale. Preserves aspect ratio inside the box. */
static unsigned char *scale_box(const unsigned char *src, int sw, int sh,
                                int box_w, int box_h, int *ow, int *oh, int enlarge) {
    if (!src || sw <= 0 || sh <= 0 || box_w <= 0 || box_h <= 0) return 0;
    if (enlarge && (box_w > 4096 || box_h > 4096)) return 0;
    float sc = (float)box_w / sw;
    float scy = (float)box_h / sh;
    if (scy < sc) sc = scy;
    if (!enlarge && sc > 1.0f) sc = 1.0f;

    int dw = (int)(sw * sc), dh = (int)(sh * sc);
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;

    unsigned char *out = (unsigned char *)malloc((size_t)dw * dh * 3);
    if (!out) return 0;

    for (int y = 0; y < dh; y++) {
        int sy0 = (int)((long long)y * sh / dh);
        int sy1 = (int)((long long)(y + 1) * sh / dh);
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (sy1 > sh) sy1 = sh;
        for (int x = 0; x < dw; x++) {
            int sx0 = (int)((long long)x * sw / dw);
            int sx1 = (int)((long long)(x + 1) * sw / dw);
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sx1 > sw) sx1 = sw;
            unsigned int r = 0, g = 0, b = 0, n = 0;
            for (int yy = sy0; yy < sy1; yy++) {
                const unsigned char *row = src + ((size_t)yy * sw + sx0) * 3;
                for (int xx = sx0; xx < sx1; xx++) {
                    r += row[0]; g += row[1]; b += row[2];
                    row += 3; n++;
                }
            }
            if (!n) n = 1;
            unsigned char *o = out + ((size_t)y * dw + x) * 3;
            o[0] = (unsigned char)(r / n);
            o[1] = (unsigned char)(g / n);
            o[2] = (unsigned char)(b / n);
        }
    }
    *ow = dw; *oh = dh;
    return out;
}

unsigned char *img_scale_to_box(const unsigned char *src, int sw, int sh,
                                int box_w, int box_h, int *ow, int *oh) {
    return scale_box(src, sw, sh, box_w, box_h, ow, oh, 0);
}

/* Far beyond any page or cover, and well inside what this device can decode. */
#define IMG_MAX_SIDE   16384
#define IMG_MAX_PIXELS (32LL * 1000 * 1000)

/* Decode to RGB over white paper. Asking stb for 3 channels just drops alpha, which
 * turns transparent PNG and GIF backgrounds black. */
static unsigned char *decode_on_white(const unsigned char *buf, int len, int *w, int *h) {
    int comp = 0;
    /* the size comes from the file: ask before finding out how much memory it takes */
    if (!stbi_info_from_memory(buf, len, w, h, &comp) || *w > IMG_MAX_SIDE || *h > IMG_MAX_SIDE ||
        (long long)*w * *h > IMG_MAX_PIXELS) return 0;
    unsigned char *px = stbi_load_from_memory(buf, len, w, h, &comp, 4);
    if (!px) return 0;
    size_t n = (size_t)*w * *h;
    for (size_t i = 0; i < n; i++) {
        unsigned a = px[i * 4 + 3];
        for (int c = 0; c < 3; c++)
            px[i * 3 + c] = (unsigned char)((px[i * 4 + c] * a + 255 * (255 - a)) / 255);
    }
    return px;
}

/* Decode an image held in memory, at its own size. Returns malloc'd RGB. */
unsigned char *img_load_mem(const unsigned char *buf, int len, int *w, int *h) {
    return decode_on_white(buf, len, w, h);
}

/* Decode an image file and scale it to fit the box. Returns malloc'd RGB. */
unsigned char *img_load_scaled(const char *path, int box_w, int box_h,
                               int *ow, int *oh, char *err, size_t errlen) {
    FILE *f = fopen(path, "rb");
    if (!f) { if (err) snprintf(err, errlen, "open failed"); return 0; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 40 * 1024 * 1024) {
        fclose(f);
        if (err) snprintf(err, errlen, "bad size %ld", sz);
        return 0;
    }
    unsigned char *buf = (unsigned char *)malloc((size_t)sz);
    if (!buf) { fclose(f); return 0; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);

    int w = 0, h = 0;
    unsigned char *px = decode_on_white(buf, (int)got, &w, &h);
    free(buf);
    if (!px) {
        if (err) snprintf(err, errlen, "decode failed: %s", stbi_failure_reason());
        return 0;
    }
    if (w < 120 || h < 120) {           /* too small to be a cover */
        stbi_image_free(px);
        if (err) snprintf(err, errlen, "too small %dx%d", w, h);
        return 0;
    }
    float ar = (float)w / (float)h;
    if (ar < 0.30f || ar > 1.95f) {     /* not book-shaped: interior art */
        stbi_image_free(px);
        if (err) snprintf(err, errlen, "aspect %.2f rejected", ar);
        return 0;
    }

    /* Reject scanned pages masquerading as covers: a page is a near-uniform
     * bright field, whereas real artwork has both dark ink and colour range. */
    {
        long n = (long)w * h;
        long step = n > 20000 ? n / 20000 : 1;
        double sum = 0, sum2 = 0; long cnt = 0;
        int dark = 0;
        for (long i = 0; i < n; i += step) {
            const unsigned char *q = px + i * 3;
            double lum = 0.299*q[0] + 0.587*q[1] + 0.114*q[2];
            sum += lum; sum2 += lum * lum; cnt++;
            if (lum < 100) dark++;
        }
        if (cnt) {
            double mean = sum / cnt;
            double var = sum2 / cnt - mean * mean;
            double sd = var > 0 ? var : 0;
            double darkfrac = (double)dark / cnt;
            if (mean > 225 && sd < 30 && darkfrac < 0.03) {
                stbi_image_free(px);
                if (err) snprintf(err, errlen, "looks like a page scan (mean %.0f sd %.0f)", mean, sd);
                return 0;
            }
        }
    }

    int dw = 0, dh = 0;
    unsigned char *out = img_scale_to_box(px, w, h, box_w, box_h, &dw, &dh);
    stbi_image_free(px);
    if (!out) { if (err) snprintf(err, errlen, "scale failed"); return 0; }
    *ow = dw; *oh = dh;
    return out;
}

/* Only a deliberate zoom should magnify a small illustration. */
static unsigned char *load_picture(const char *path, int box_w, int box_h, int *ow, int *oh, int zoom) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 40 * 1024 * 1024) { fclose(f); return 0; }
    unsigned char *buf = (unsigned char *)malloc((size_t)sz);
    if (!buf) { fclose(f); return 0; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    int w = 0, h = 0;
    unsigned char *px = decode_on_white(buf, (int)got, &w, &h);
    free(buf);
    if (!px) return 0;
    int dw = 0, dh = 0;
    unsigned char *out = scale_box(px, w, h, box_w, box_h, &dw, &dh, zoom);
    stbi_image_free(px);
    if (!out) return 0;
    *ow = dw; *oh = dh;
    return out;
}

unsigned char *img_load_fit(const char *path, int box_w, int box_h, int *ow, int *oh) {
    return load_picture(path, box_w, box_h, ow, oh, 0);
}

unsigned char *img_load_zoom(const char *path, int box_w, int box_h, int *ow, int *oh) {
    return load_picture(path, box_w, box_h, ow, oh, 1);
}

int img_info(const char *path, int *w, int *h) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    unsigned char head[65536];
    size_t got = fread(head, 1, sizeof head, f);
    fclose(f);
    int comp = 0;
    return got && stbi_info_from_memory(head, (int)got, w, h, &comp);
}
