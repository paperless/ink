/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * epub.h -- EPUB -> ink's cached book format. EPUB content is untrusted (books can
 * arrive from a server): archive paths are confined to the work directory, an archive
 * holding a link is refused, unzip is bounded, and nothing from a book reaches a shell.
 *
 * Cached format: UTF-8, one block per line. A line beginning with:
 *   \x01  image: "<n> <w> <h>", stored as <imgdir>/<n>.img
 *   \x02  major heading, starts a new page
 *   \x04  minor heading
 *   \x03  table-of-contents entry, invisible: the chapter starts at the next block
 *   anything else is a paragraph
 * Inline controls are removed before layout. 5/7 and 6/8 delimit bold and italic.
 * 14 and 15 introduce a 16-digit hex anchor or link ID. 16 ends a link.
 */
#ifndef EPUB_H
#define EPUB_H
#include <stddef.h>
/* 0 if an archive is one ink will unpack: no symbolic links, and a sane unpacked size. */
int epub_zip_check(const char *path);
int epub_extract(const char *epub, const char *out_txt, const char *imgdir, const char *workdir);

/* Find a book's cover and copy it to out_img, reading only what it needs from the
 * archive. Returns COVER_DECLARED when the book says this is its cover, COVER_GUESS for
 * the image opening the book (check it looks like a cover), COVER_NONE otherwise. It
 * never falls back to "any image": a typeset cover beats a random diagram. */
enum { COVER_DECLARED = 0, COVER_NONE = 1, COVER_GUESS = 3 };
int epub_cover(const char *epub, const char *out_img, const char *workdir);
/* The language the book declares, such as "bg" or "en-GB", or "" */
typedef struct { char publisher[200], language[48], series[200], synopsis[2048]; } EpubInfo;
void epub_info(const char *file, const char *work, EpubInfo *info);
void epub_language(const char *epub, const char *workdir, char *out, size_t cap);
#endif
