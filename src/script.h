/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * script.h -- text in any script: fonts per script, right-to-left order (SheenBidi), shaping
 * (HarfBuzz), and a cache of glyphs drawn on demand (stb_truetype).
 *
 * Text is UTF-8. Characters the baked atlases hold keep using them, so Latin text looks and costs what
 * it always did. Script fonts load into memory when first needed and stay there: nothing keeps a file
 * open, because USB export has to unmount storage.
 */
#ifndef SCRIPT_H
#define SCRIPT_H

#include <stddef.h>

#define SH_ATLAS (-1)           /* ShGlyph.font: gid is a byte in the current face's atlas */

typedef struct {
    int font;                   /* SH_ATLAS, or a font index */
    unsigned gid;
    int x, y;                   /* pen in pixels from the start of the line; y is up from the baseline */
    int adv;
    int cluster;                /* byte offset of its first character in the shaped string */
    int opp;                    /* justification may add space after this glyph */
} ShGlyph;

typedef struct {
    int w, h, left, top;        /* top: from the baseline to the bitmap's top, down is positive */
    const unsigned char *bmp;
} ShBitmap;

enum { SH_CJK_JP, SH_CJK_KR, SH_CJK_SC, SH_CJK_TC, SH_CJK_HK };

/* Decode one character. A byte that isn't valid UTF-8 reads as CP1252, so interface strings and a mix
 * of both work. A sequence cut off by the end of the string is skipped. */
unsigned sh_next(const char *t, int n, int *i);
int      sh_seq_len(const char *t, int n, int i);   /* length of the valid sequence at t[i], or 0 */
int      sh_has_multibyte(const char *t, int n);    /* any valid sequence: draw it as Unicode */
unsigned char sh_atlas_byte(unsigned cp);           /* its byte in the atlases, or 0 */
unsigned sh_cp1252_cp(unsigned char c);

int  sh_is_mark(unsigned cp);
int  sh_is_word(unsigned cp);       /* letter, mark or digit */
int  sh_is_ideograph(unsigned cp);  /* Han or kana: lines may break between these */
int  sh_is_rtl_cp(unsigned cp);
int  sh_is_complex(unsigned cp);    /* needs shaping, so a taller line */
int  sh_is_ignorable(unsigned cp);
/* Lower-case, unaccented form for searching; 0 for a mark, which a search skips. */
unsigned sh_fold(unsigned cp);

int  sh_first_strong_rtl(const char *t, int n);     /* the direction of a paragraph */
int  sh_detect_region(const char *t, size_t n);     /* which CJK glyph forms suit this text */
void sh_set_region(int region);
int  sh_detect_urdu(const char *t, size_t n);       /* set Arabic script in Nastaliq? */
void sh_set_urdu(int on);
/* Interface text: characters the atlas lacks come from Inter, to match it, and the reader's font never applies. */
void sh_set_sans(int on);
int  sh_urdu(void);
unsigned char *sh_read_data(const char *file, size_t *size);     /* from where the fonts are */

/* Advance of one breakable unit at t[a..end): a character, or a whole word in a script that needs
 * shaping. Sets *next past it and *cp to its first character. *cjk_ctx starts at 0 for each line. */
int  sh_unit(const char *t, int a, int end, int px, int *cjk_ctx, int *next, unsigned *cp);
int  sh_width(const char *t, int a, int b, int px);
int  sh_is_letter(unsigned cp);
int  sh_grapheme_end(const char *t, int a, int end);
/* May a line break between these? */
int  sh_can_break(unsigned before, unsigned after);

/* Shape a line for display, in visual order. The result lasts until the next call. */
int  sh_shape(const char *t, int n, int rtl, int px, ShGlyph **out, int *width);
int  sh_bitmap(int font, unsigned gid, int px, ShBitmap *b);

/* The typeface chosen in Settings, tried first for anything the atlases don't hold. 0 for none. */
void sh_set_user_font(const unsigned char *data, unsigned long size);

/* How ink.c gives the atlas's advance for a byte in the selected face. */
int  ink_atlas_adv(unsigned char byte);

#endif
