/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * inkeling.c -- what ink's boot needs from the hardware, and nothing else. It replaces Kobo's
 * pickel, whose other jobs (a boot counter that asks for a wipe, installing firmware updates, the
 * reset screens) ink doesn't want.
 *
 *   inkeling init   portrait the right way up, clear the panel with a full INIT update, draw the boot screen
 *   inkeling rtc    turn off the clock's wake alarm
 *   inkeling label <device> <name>   rename a FAT32 disk that isn't mounted: boot sector, its backup, root directory
 *   inkeling say <title> <line>...   a plain message on a clear screen, for the rescue script, which runs when
 *                   ink itself may be what's broken
 *
 * The ioctls are pickel-mtk's, read from its disassembly. A static binary with no files or storage
 * needed, because it runs before storage is mounted. alarm() means a stuck driver can't hold up boot:
 * rcS carries on to ink.
 */
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <linux/fb.h>
#include "font_ui.h"
#include "font_strong.h"

#define FB_FORCE        0x80        /* FB_ACTIVATE_FORCE */
#define EPD_UPDATE      0x4024462eu
#define EPD_WAIT        0x40044637u
#define WF_INIT 0
#define WF_GC16 2
#define MODE_FULL 1

#define RTC_RD_WKALM    0x80287010u
#define RTC_SET_WKALM   0x4028700fu
#define RTC_ALARM_OFF   0x00007002u

static int update(int fd, int w, int h, int waveform, uint32_t marker) {
    uint32_t u[9] = { 0, 0, (uint32_t)w, (uint32_t)h, (uint32_t)waveform, MODE_FULL, marker, 0, 0 };
    if (ioctl(fd, EPD_UPDATE, u) < 0) { perror("inkeling: update"); return -1; }
    if (ioctl(fd, EPD_WAIT, &u[6]) < 0) { perror("inkeling: wait"); return -1; }
    return 0;
}

/* Is this point inside a drop of ink, tip at the top? */
static int in_drop(double x, double y, double cx, double top, double r) {
    double cy = top + 2.2 * r;
    if (y >= cy) return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
    if (y < top) return 0;
    double t = (y - top) / (cy - top);
    return fabs(x - cx) <= r * sin(1.5707963 * pow(t, 1.4));    /* meets the circle without a corner */
}

static void splash(int fd, int stride, int w, int h) {
    size_t len = (size_t)stride * (size_t)h;
    uint8_t *fb = mmap(0, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fb == MAP_FAILED) { perror("inkeling: mmap"); return; }
    memset(fb, 0xff, len);
    double r = w / 11.0, cx = w / 2.0, top = h / 2.0 - 2.0 * r;
    int x0 = (int)(cx - r) - 2, x1 = (int)(cx + r) + 2, y0 = (int)top - 2, y1 = (int)(top + 3.2 * r) + 2;
    for (int y = y0; y < y1; y++) {
        uint32_t *row = (uint32_t *)(fb + (size_t)y * stride);
        for (int x = x0; x < x1; x++) {
            int cover = 0;
            for (int a = 0; a < 3; a++)
                for (int b = 0; b < 3; b++)
                    cover += in_drop(x + (a + .5) / 3, y + (b + .5) / 3, cx, top, r);
            uint32_t v = 255u - cover * 255u / 9u;
            row[x] = 0xff000000u | v << 16 | v << 8 | v;
        }
    }
    msync(fb, len, MS_SYNC);
    update(fd, w, h, WF_GC16, 2);
    munmap(fb, len);
}

static int do_init(void) {
    int fd = open("/dev/fb0", O_RDWR);
    if (fd < 0) { perror("inkeling: /dev/fb0"); return 1; }
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &v) < 0) { perror("inkeling: get"); return 1; }
    int w = v.xres < v.yres ? v.xres : v.yres, h = v.xres < v.yres ? v.yres : v.xres;
    /* pickel init sets 1, but its showpic then sets 3 and 32bpp on this model, and the boot animation
     * ran showpic on every boot. 3 is the right way up. */
    v.rotate = 3;
    v.bits_per_pixel = 32;
    v.activate = FB_FORCE;
    if (ioctl(fd, FBIOPUT_VSCREENINFO, &v) < 0) { perror("inkeling: put"); return 1; }
    if (ioctl(fd, FBIOGET_VSCREENINFO, &v) < 0 || ioctl(fd, FBIOGET_FSCREENINFO, &f) < 0) { perror("inkeling: reget"); return 1; }
    printf("inkeling: %ux%u %ubpp stride %u rotate %u\n", v.xres, v.yres, v.bits_per_pixel, f.line_length, v.rotate);
    if (update(fd, w, h, WF_INIT, 1) < 0) return 1;
    if (v.bits_per_pixel == 32 && v.xres == (unsigned)w && v.yres == (unsigned)h) splash(fd, f.line_length, w, h);
    close(fd);
    return 0;
}

static int do_rtc(void) {
    int fd = open("/dev/rtc0", O_RDONLY | O_NONBLOCK);
    if (fd < 0) { perror("inkeling: /dev/rtc0"); return 1; }
    unsigned char alarm_buf[40];
    memset(alarm_buf, 0, sizeof alarm_buf);
    ioctl(fd, RTC_RD_WKALM, alarm_buf);
    alarm_buf[0] = 0;                       /* .enabled, the first byte of struct rtc_wkalrm */
    ioctl(fd, RTC_SET_WKALM, alarm_buf);
    ioctl(fd, RTC_ALARM_OFF, 0);
    close(fd);
    return 0;
}

/* One line of CP1252, centred, in one of the atlases. Returns the height used. */
static void say_line(uint32_t *fb, int stride, int w, int h, int y, const char *t, const FontGlyph *glyphs, const unsigned char *blob) {
    int width = 0;
    for (const unsigned char *p = (const unsigned char *)t; *p; p++) if (*p >= 32) width += glyphs[*p - 32].adv;
    int x = (w - width) / 2;
    if (x < 8) x = 8;
    for (const unsigned char *p = (const unsigned char *)t; *p; p++) {
        if (*p < 32) continue;
        const FontGlyph *g = &glyphs[*p - 32];
        const unsigned char *src = blob + g->off;
        for (int yy = 0; yy < g->h; yy++) {
            int dy = y + g->top + yy;
            if (dy < 0 || dy >= h) continue;
            for (int xx = 0; xx < g->w; xx++) {
                int dx = x + g->left + xx;
                if (dx < 0 || dx >= w) continue;
                uint32_t v = 255u - src[(size_t)yy * g->w + xx];
                fb[(size_t)dy * (stride / 4) + dx] = 0xff000000u | v << 16 | v << 8 | v;
            }
        }
        x += g->adv;
    }
}

static int do_say(int n, char **lines) {
    int fd = open("/dev/fb0", O_RDWR);
    if (fd < 0) { perror("inkeling: /dev/fb0"); return 1; }
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &v) < 0 || ioctl(fd, FBIOGET_FSCREENINFO, &f) < 0) { perror("inkeling: get"); return 1; }
    if (v.bits_per_pixel != 32) { fprintf(stderr, "inkeling: not 32bpp\n"); return 1; }
    size_t len = (size_t)f.line_length * v.yres;
    uint8_t *fb = mmap(0, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fb == MAP_FAILED) { perror("inkeling: mmap"); return 1; }
    memset(fb, 0xff, len);
    int y = (int)v.yres / 3;
    for (int i = 0; i < n; i++) {
        if (i == 0) say_line((uint32_t *)fb, f.line_length, v.xres, v.yres, y, lines[i], strong_glyphs, strong_blob);
        else say_line((uint32_t *)fb, f.line_length, v.xres, v.yres, y, lines[i], ui_glyphs, ui_blob);
        y += i == 0 ? 110 : 62;
    }
    msync(fb, len, MS_SYNC);
    update(fd, v.xres, v.yres, WF_GC16, 3);
    munmap(fb, len);
    close(fd);
    return 0;
}

static uint32_t le(const uint8_t *p, int n) {
    uint32_t v = 0;
    for (int i = n - 1; i >= 0; i--) v = v << 8 | p[i];
    return v;
}

/* The three places a FAT32 label lives. It only changes those bytes, and refuses anything it doesn't recognise. */
static int do_label(const char *dev, const char *name) {
    size_t nl = strlen(name);
    if (nl == 0 || nl > 11) { fprintf(stderr, "inkeling: a label is 1 to 11 characters\n"); return 2; }
    char lab[11];
    memset(lab, ' ', sizeof lab);
    memcpy(lab, name, nl);
    int fd = open(dev, O_RDWR);
    if (fd < 0) { perror("inkeling: open"); return 1; }
    uint8_t bs[512];
    if (pread(fd, bs, 512, 0) != 512) { perror("inkeling: read"); return 1; }
    uint32_t bps = le(bs + 11, 2), spc = bs[13], res = le(bs + 14, 2), fats = bs[16], fatsz = le(bs + 36, 4), root = le(bs + 44, 4), bk = le(bs + 50, 2);
    if (bs[510] != 0x55 || bs[511] != 0xAA || memcmp(bs + 82, "FAT32   ", 8) || le(bs + 22, 2) != 0 || bps < 512 || bps > 4096 || !spc || !fats || !fatsz || root < 2) {
        fprintf(stderr, "inkeling: %s isn't FAT32\n", dev);
        return 1;
    }
    /* the root directory first: if it can't be read, nothing has changed */
    off_t rootoff = ((off_t)res + (off_t)fats * fatsz + (off_t)(root - 2) * spc) * bps;
    size_t rootlen = (size_t)spc * bps;
    static uint8_t dir[1 << 20];
    if (rootlen > sizeof dir || pread(fd, dir, rootlen, rootoff) != (ssize_t)rootlen) { perror("inkeling: root"); return 1; }
    long found = -1;
    for (size_t e = 0; e + 32 <= rootlen; e += 32) {
        if (dir[e] == 0) break;
        if (dir[e] != 0xE5 && (dir[e + 11] & 0x3F) != 0x0F && (dir[e + 11] & 0x08)) { found = (long)e; break; }
    }
    if (pwrite(fd, lab, 11, 0x47) != 11) { perror("inkeling: write"); return 1; }
    if (bk && bk < res && pwrite(fd, lab, 11, (off_t)bk * bps + 0x47) != 11) { perror("inkeling: backup"); return 1; }
    if (found >= 0 && pwrite(fd, lab, 11, rootoff + found) != 11) { perror("inkeling: root entry"); return 1; }
    fsync(fd);
    close(fd);
    printf("inkeling: %s is now %s (root entry %s)\n", dev, name, found >= 0 ? "changed" : "none");
    return 0;
}

int main(int argc, char **argv) {
    alarm(15);
    if (argc == 4 && !strcmp(argv[1], "label")) return do_label(argv[2], argv[3]);
    if (argc >= 3 && !strcmp(argv[1], "say")) return do_say(argc - 2, argv + 2);
    if (argc == 2 && !strcmp(argv[1], "init")) return do_init();
    if (argc == 2 && !strcmp(argv[1], "rtc")) return do_rtc();
    fprintf(stderr, "usage: inkeling init|rtc|label <device> <name>|say <title> <line>...\n");
    return 2;
}
