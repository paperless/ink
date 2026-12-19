/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef INK_DOCUMENT_H
#define INK_DOCUMENT_H
#include <stdio.h>
enum { DOC_UNKNOWN, DOC_EPUB, DOC_KEPUB, DOC_TEXT, DOC_MARKDOWN, DOC_PDF, DOC_CBZ };
int doc_format(const char *file);
int doc_valid(const char *relative);
int doc_fixed(const char *file);
int doc_legacy_name(const char *relative, char *out, size_t cap);
void doc_id(const char *relative, char out[33]);
int doc_digest(const char *file, char out[65]);
char *doc_text(const char *file);
char *doc_markdown(const char *text);
int doc_pages(const char *worker, const char *path);
unsigned char *doc_render(const char *worker, const char *path, int page, int width, int height, int *w, int *h);
int doc_define(FILE *f, int sorted, const char *word, char *out, size_t cap);
#endif
