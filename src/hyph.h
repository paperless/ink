/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * hyph.h -- where a word may break at the end of a line, by Liang's algorithm over the TeX patterns
 * (fonts/script/hyph-<code>.txt, tools/mkhyph.py). A hyphen is never added to the text: a line that ends
 * at one has LINE_HYPHEN and draws its own, so byte offsets, and so saved places, don't change.
 */
#ifndef HYPH_H
#define HYPH_H
#include <stddef.h>
/* Patterns for the next layouts: a code such as "bg", or "" or 0 for no hyphenation. Returns 1 if on. */
int hy_set(const char *code);
int hy_active(void);
/* n lower or upper case letters of one word. Sets brk[i] when it may break before cp[i]. 0 if it may not
 * break at all: too short, too long, or capitals throughout, like an acronym. */
int hy_points(const unsigned *cp, int n, unsigned char *brk);
/* The patterns for a book: its language tag if the text agrees, else what the text looks like. "" for none. */
const char *hy_choose(const char *tag, const char *text, size_t n);
#endif
