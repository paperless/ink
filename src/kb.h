/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * kb.h -- the on-screen keyboards and their input methods: one keyboard per script, Hangul composing,
 * Chinese by pinyin and Japanese by romaji with a row of candidates.
 *
 * Text is typed into a caller's UTF-8 buffer. While a word is being composed it isn't in that buffer
 * yet: it's in kb_preedit(), and the screen shows it after the buffer.
 */
#ifndef KB_H
#define KB_H

#include <stddef.h>

enum { KB_IME_NONE, KB_IME_HANGUL, KB_IME_PINYIN, KB_IME_PINYIN_T, KB_IME_ROMAJI };
#define KB_LATIN 0
#define KB_MAX_ROW 14

int  kb_count(void);
int  kb_at(int pos);                /* the keyboard at this place in the chooser */
const char *kb_name(int kb);        /* in its own script */
const char *kb_en(int kb);          /* what it's called in English */
int  kb_rtl(int kb);
int  kb_urdu(int kb);
int  kb_region(int kb);             /* its CJK glyph forms, or -1 */
int  kb_ime(int kb);

int  kb_pages(int kb);
int  kb_has_shift(int kb, int page);
int  kb_has_accents(int kb);
/* The accent page after this one. Its label says what's on it. */
int  kb_next_accent(int kb, int page);
const char *kb_accent_label(int kb, int page);

/* The keys of a row, row 0 to 2, or -1 for the row above the letters. Pointers last until the next call
 * for that row. */
int  kb_row(int kb, int page, int shift, int row, const char *keys[KB_MAX_ROW]);
/* The text on a key that shows nothing by itself. */
const char *kb_label(const char *key);

/* Typing. The buffer always stays valid UTF-8 and within n. */
void kb_type(int kb, const char *key, char *buf, size_t n);
void kb_space(int kb, char *buf, size_t n);
void kb_backspace(char *buf);
void kb_commit(char *buf, size_t n);    /* what's composing goes in as it stands */
void kb_reset(void);                    /* forget what's composing, and free the word lists */

const char *kb_preedit(void);
int  kb_cand_count(void);
const char *kb_cand(int i);
void kb_pick(int i, char *buf, size_t n);

#endif
