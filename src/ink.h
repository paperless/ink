/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * ink.h -- minimal framebuffer text engine for the Kobo Clara Colour.
 *
 * Self-contained: no libc formatting, no FreeType, no Qt. Everything draws
 * into an ARGB32 surface that is either /dev/fb0 or a host-side buffer.
 */
#ifndef INK_H
#define INK_H

#include <stdint.h>
#include <stddef.h>

/* Interface text that is translated where it is shown, with ui_label() (ui.h). */
#define N_(s) s

#define INK_BLACK 0x000000u
#define INK_WHITE 0xFFFFFFu
#define INK_GRAY      0x555555u
#define INK_LIGHTGRAY 0xAAAAAAu

typedef struct {
    int w, h, stride;   /* stride in PIXELS, not bytes */
    uint32_t *px;
} Surface;

void surf_init(Surface *s, int w, int h, uint32_t *px, int stride);
void surf_clear(Surface *s, uint32_t color);
void surf_fill(Surface *s, int x, int y, int w, int h, uint32_t color);
void surf_rect(Surface *s, int x, int y, int w, int h, uint32_t color);
void surf_line(Surface *s, int x0, int y0, int x1, int y1, uint32_t color);
void surf_disc(Surface *s, int cx, int cy, int r, uint32_t color);
void surf_frame(Surface *s, int x, int y, int w, int h, int t, uint32_t color);
void surf_hline(Surface *s, int x, int y, int w, uint32_t color);
void surf_vline(Surface *s, int x, int y, int h, uint32_t color);
void surf_rrect(Surface *s, int x, int y, int w, int h, int r, uint32_t color);
void surf_disc_aa(Surface *s, int cx, int cy, int r, uint32_t color);
/* blend `color` over a rectangle at the given alpha (0..255) */
void surf_shade(Surface *s, int x, int y, int w, int h, int alpha, uint32_t color);

/* Font faces (embedded atlases). Index 0..INK_BODY_FACES-1 are the reading
 * sizes, ascending; the FACE_* entries are interface chrome. */
#define INK_BODY_FACES 6
enum { FACE_DISPLAY = INK_BODY_FACES, FACE_TITLE, FACE_UI, FACE_SMALL, FACE_STRONG };
/* The reading typeface: Literata when ttf is 0, else a TrueType or OpenType file, drawn at the same
 * sizes. Returns 0 if the file can't be used, and keeps the current one. A hostile or broken file can
 * crash the rasteriser, so try it in a child process first. */
int  ink_typeface_load(const char *ttf);
int  ink_font_px_of(int i);         /* size of a reading face, without selecting it */
int  ink_font_count(void);          /* number of reading sizes */
int  ink_font_current(void);
void ink_font_select(int i);

/* Font metrics of the selected face. */
int         ink_font_px(void);
int         ink_line_height(void);
int         ink_ascent(void);

/* Draw one line with its top-left at (x, y). Returns advance. Text is in the
 * atlas repertoire (CP1252): pass anything from outside through utf8_to_ascii. */
int  draw_text(Surface *s, int x, int y, const char *t, uint32_t color);
int  text_width(const char *t);

/* Icons (baked from an icon font). Centred on (cx, cy). */
void draw_icon(Surface *s, int icon, int cx, int cy, uint32_t color);
void draw_icon_scaled(Surface *s, int icon, int cx, int cy, int target_h,
                      uint32_t color);

/* How dark book text is: 0 regular, 1 medium, 2 dark. No effect on layout. */
void ink_set_text_weight(int w);
/* Night mode is applied as the frame goes out; this keeps images as they are through it. */
void ink_set_image_invert(int on);
/* Blit a packed RGB (3 bytes/px) image with its top-left at (x, y). */
/* Whether a rectangle of 32-bit pixels holds real colour. A photo that is grey apart from JPEG noise does not. */
int surf_has_colour(const uint32_t *px, int stride, int x0, int y0, int x1, int y1);
void blit_rgb(Surface *s, int x, int y, const unsigned char *rgb, int w, int h);

/* Draw text clipped to max_w, ending with an ellipsis when it does not fit. */
int  draw_text_ellipsis(Surface *s, int x, int y, const char *t, int max_w,
                        uint32_t color);

/* UTF-8 for showing on screen: as it is when it has letters the atlases don't hold, because draw_text
 * shapes those, otherwise in the atlas repertoire. Returns a malloc'd buffer. */
char *utf8_for_display(const char *in);
/* Where the first line of t ends for this width in the selected face (*next: where the next starts). */
int  ink_next_line(const char *t, int n, int avail, int *next);
int  ink_text_rtl(const char *t);
int  ink_is_unicode(const char *t);    /* has characters drawn through the shaper */

/* Convert UTF-8 to the atlas repertoire (CP1252, the rest folded or dropped).
 * Returns a malloc'd buffer. */
char *utf8_to_ascii(const char *in, size_t *out_len);

/*
 * Layout: blocks over a UTF-8 buffer (format in epub.h). Paragraphs are set book
 * style: first-line indent, justified except each paragraph's last line. Pages are
 * built by height, so images and headings fit. A reading position is a byte offset
 * into `text`, so it survives a font change.
 */
#define LINE_INDENT 1
#define LINE_END    2
#define LINE_IMAGE  4
#define LINE_HEAD   8
#define LINE_BREAK  16
#define LINE_SPACER 32
#define LINE_RTL    64
#define LINE_HYPHEN 128     /* ends part way through a word, and draws a hyphen */
typedef struct { int line; char *title; } LayoutChapter;
typedef struct { int off, style; uint64_t link, anchor; } InlineRun;
typedef struct {
    InlineRun *runs; int nruns;
    char  *text;
    size_t text_len;
    int   *line_off;
    int   *line_len;     /* bytes, or the display width of an image */
    int   *line_h;       /* height in pixels */
    int   *line_img;     /* image number */
    unsigned char *line_flags;
    int    nlines;
    int   *page_first;
    int    npages;
    LayoutChapter *chapters;
    int    nchapters;
    int    width_px, indent_px;
    int    rtl, cjk_region;   /* reads right to left; which CJK glyph forms it uses */
    int    urdu;              /* Arabic script in Nastaliq */
    int    short_page;        /* the page left short by layout_set_page_anchor, or -1 */
    int    short_chapter;     /* it starts a chapter: earlier text can't fill it */
} Layout;

typedef void (*LayoutImageFn)(void *ctx, Surface *s, int img, int x, int y, int w, int h);

int  layout_build(Layout *L, const char *utf8_text, int width_px, int page_h, int line_h);
void layout_free(Layout *L);
int  layout_page_count(const Layout *L);
/* Text saved before it was UTF-8 counted one byte per character. */
int  layout_legacy_len(const Layout *L);
int  layout_from_legacy(const Layout *L, int off);
int  layout_offset_of_page(const Layout *L, int page);
int  layout_page_for_offset(const Layout *L, int off);
/* Bytes this text comes to in Layout.text. Blocks joined by '\n' add up exactly. */
size_t layout_normal_len(const char *t);
/* The text as layout sees it, malloc'd. Offsets into a book's text are offsets into this. */
char *layout_normal_text(const char *t);
/* The next layout_build starts a page at this offset and fills the pages before it backward, so the
 * page before it is full and adding text earlier leaves them where they are. -1 for none. */
void layout_set_page_anchor(int off);
/* The next layout_build starts part way through a book, after a paragraph: indent its first one, so
 * its lines wrap as they do with the text before it. */
void layout_set_start_indent(int on);
/* Justify lines, or leave them ragged. Takes effect at the next draw, not the next build. */
void layout_set_justify(int on);
int  layout_page_of_line(const Layout *L, int line);
int  layout_page_has_image(const Layout *L, int page);
/* index of the chapter that contains `page`, or -1 */
int  layout_chapter_of_page(const Layout *L, int page);
int  layout_render_page(Surface *s, const Layout *L, int page, int x, int y, uint32_t color,
                        LayoutImageFn fn, void *ctx);

/* Coloured backgrounds behind text ranges, for whatever renders next. Not owned. */
typedef struct { int off, len; uint32_t color; } LayoutMark;
void layout_set_marks(const LayoutMark *m, int n);
/* Byte offset under a screen point on a page, or -1. x, y as given to render. */
int  layout_link(const Layout *L, int off);
int  layout_hit(const Layout *L, int page, int x, int y, int sx, int sy);
/* Bounds of the word around an offset; both -1 if there isn't one. */
void layout_word_at(const Layout *L, int off, int *start, int *end);
/* Chunks of about `target` bytes, ending at block boundaries, whatever the page layout.
 * Fills up to max start offsets, returns the count. */
int  layout_chunks(const Layout *L, int target, int *starts, int max);
/* Search text, ignoring case, accents and marks, and treating a line break as a space. Fills up to
 * max offsets of matches, returns how many. */
int  ink_find(const char *text, size_t n, const char *q, int *out, int max);
/* the folded form of one CP1252 byte, for comparing titles */
unsigned char ink_fold(unsigned char c);
/* Interface or book text -> clean UTF-8: valid UTF-8 stays, other bytes read as CP1252. Terminated. */
void cp1252_to_utf8(const char *in, size_t n, char *out, size_t cap);

#endif /* INK_H */
