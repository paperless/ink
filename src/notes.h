/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * notes.h -- highlights and notes, stored as plain text a person can read, keep or edit
 * over USB: /mnt/onboard/ink/notes/<book>.txt. That file is the only copy, so a block
 * deleted on a computer is gone from the book too. Pure: no I/O beyond FILE*.
 *
 *   # Book title
 *
 *   ## highlight | 2026-11-05 22:10 | 34% | @183442+28
 *   > the quoted text
 *
 *   ## note | 2026-11-05 22:11 | 35% | @u190000+12    (u: UTF-8 offsets)
 *   > the quoted text
 *   What I thought about it.
 */
#ifndef NOTES_H
#define NOTES_H
#include <stdio.h>

enum { MARK_HIGHLIGHT = 0, MARK_NOTE, MARK_BOOKMARK };
typedef struct {
    int type, off, len, pct;
    int utf8;               /* offsets count UTF-8 bytes; older files counted one byte per character */
    char when[20];
    char *quote, *note;     /* UTF-8, malloc'd; note may be 0 */
} Mark;

int  notes_parse(const char *txt, Mark **out);    /* returns the count; bad blocks are skipped */
void notes_write(FILE *f, const char *title, const Mark *m, int n);
void notes_free(Mark *m, int n);
#endif
