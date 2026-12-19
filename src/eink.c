/* SPDX-License-Identifier: GPL-3.0-or-later */
/* eink.c -- see eink.h. */
#include "eink.h"
#include <stdint.h>
#include <sys/ioctl.h>

/* The layout the driver takes, in order: the region, then these. temp 0 is the panel's own reading. */
typedef struct {
    uint32_t top, left, width, height;
    uint32_t waveform, mode, marker;
    int32_t  temp;
    uint32_t flags;
} EinkUpdate;
typedef struct { uint32_t marker, collision; } EinkWait;

#define EINK_SEND _IOW('F', 0x2E, EinkUpdate)
#define EINK_WAIT _IOWR('F', 0x2F, EinkWait)
_Static_assert(sizeof(EinkUpdate) == 36, "the driver expects 36 bytes");

int eink_refresh(int fd, int x, int y, int w, int h, int waveform, int flash, int wait) {
    static uint32_t marker;
    if (++marker == 0) marker = 1;      /* 0 means no marker */
    EinkUpdate u = { (uint32_t)y, (uint32_t)x, (uint32_t)w, (uint32_t)h, (uint32_t)waveform, flash ? 1u : 0u, marker, 0, 0 };
    if (ioctl(fd, EINK_SEND, &u) < 0) return -1;
    if (!wait) return 0;
    EinkWait d = { marker, 0 };
    return ioctl(fd, EINK_WAIT, &d) < 0 ? -1 : 0;
}
