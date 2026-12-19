/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * opds.h -- OPDS 1.x catalog parsing. Pure: no I/O, host tested.
 * Feed content comes from a server, so it is untrusted: nothing parsed here may
 * reach a shell, and only http(s) URLs are ever returned.
 */
#ifndef OPDS_H
#define OPDS_H
#include <stddef.h>

/* The device's C library (zig's) makes strchr and strstr measure the whole string first, so in a loop
 * over a large buffer they go quadratic: a 3 MB chapter took minutes. Use these there. */
static inline const char *ink_scan(const char *p, char c) {
    while (*p && *p != c) p++;
    return *p ? p : 0;
}
static inline const char *ink_scan_str(const char *p, const char *needle) {
    for (; (p = ink_scan(p, needle[0])); p++) {
        size_t k = 1;
        while (needle[k] && p[k] == needle[k]) k++;
        if (!needle[k]) return p;
    }
    return 0;
}


typedef struct { char *id, *title, *url; } OpdsBook;
typedef struct {
    OpdsBook *books; int nbooks;
    char **links; int nlinks;       /* more feeds to crawl: next page, subsections */
} OpdsFeed;

int  opds_parse(const char *xml, const char *base_url, OpdsFeed *out);
void opds_free(OpdsFeed *f);

/* Resolve href against base. Returns 1 only for a usable http(s) URL. */
int  opds_resolve(const char *base, const char *href, char *out, size_t n);
/* 1 if both URLs have the same scheme, host and port. */
int  opds_same_origin(const char *a, const char *b);
/* Turn a title into a safe file name, no path separators or leading dots. */
void opds_safe_name(const char *title, char *out, size_t n);
/* Standard base64, for the Authorization header. */
void opds_b64(const char *in, char *out, size_t n);

/* XML helpers, shared with the EPUB reader. Both return malloc'd text. */
char *opds_xml_text(const char *s, size_t n);
char *opds_xml_attr(const char *t, size_t n, const char *name);
void opds_clean_title(const char *in, char *out, size_t n);
void opds_title_key(const char *in, char *out, size_t n);

/* Background worker: `ink opds-sync`. */
int  opds_sync_main(const char *home);
#define OPDS_CONF   "/etc/ink-opds.conf"
#define OPDS_STATUS "/tmp/ink-opds.status"
/* What the sync worker is doing, for the interface to say in its own language. The order is the file's. */
enum { OPDS_MSG_NONE, OPDS_MSG_NO_SERVER, OPDS_MSG_CHECKING, OPDS_MSG_AUTH, OPDS_MSG_UNREACHABLE, OPDS_MSG_NOT_OPDS,
       OPDS_MSG_FULL, OPDS_MSG_DOWNLOADING, OPDS_MSG_FAILED, OPDS_MSG_DONE, OPDS_MSG_COUNT };
#define OPDS_DIR    "/mnt/onboard/OPDS"

#endif
