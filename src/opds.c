/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "opds.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static char *ndup(const char *s, size_t n) {
    char *d = malloc(n + 1);
    if (d) { memcpy(d, s, n); d[n] = 0; }
    return d;
}

static int put_utf8(char *o, unsigned cp) {
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | cp >> 6); o[1] = (char)(0x80 | (cp & 63)); return 2; }
    if (cp < 0x10000) { o[0] = (char)(0xE0 | cp >> 12); o[1] = (char)(0x80 | (cp >> 6 & 63)); o[2] = (char)(0x80 | (cp & 63)); return 3; }
    o[0] = (char)(0xF0 | cp >> 18); o[1] = (char)(0x80 | (cp >> 12 & 63));
    o[2] = (char)(0x80 | (cp >> 6 & 63)); o[3] = (char)(0x80 | (cp & 63));
    return 4;
}

/* Decode XML entities and strip CDATA markers; the result is never longer. */
static char *xml_text(const char *s, size_t n) {
    char *o = malloc(n + 1);
    if (!o) return 0;
    size_t w = 0;
    for (size_t i = 0; i < n; ) {
        if (n - i >= 9 && !memcmp(s + i, "<![CDATA[", 9)) {
            i += 9;
            while (i < n && !(n - i >= 3 && !memcmp(s + i, "]]>", 3))) o[w++] = s[i++];
            i += 3;
            continue;
        }
        if (s[i] != '&') { o[w++] = s[i++]; continue; }
        const char *semi = memchr(s + i, ';', n - i > 12 ? 12 : n - i);
        if (!semi) { o[w++] = s[i++]; continue; }
        size_t l = (size_t)(semi - (s + i));
        const char *e = s + i + 1;
        if (l == 4 && !memcmp(e, "amp", 3)) o[w++] = '&';
        else if (l == 3 && !memcmp(e, "lt", 2)) o[w++] = '<';
        else if (l == 3 && !memcmp(e, "gt", 2)) o[w++] = '>';
        else if (l == 5 && !memcmp(e, "quot", 4)) o[w++] = '"';
        else if (l == 5 && !memcmp(e, "apos", 4)) o[w++] = '\'';
        else if (e[0] == '#') {
            unsigned cp = (e[1] == 'x' || e[1] == 'X') ? (unsigned)strtoul(e + 2, 0, 16) : (unsigned)strtoul(e + 1, 0, 10);
            if (cp == 0 || cp > 0x10FFFF) { i += l + 1; continue; }
            w += put_utf8(o + w, cp);
        } else { o[w++] = s[i++]; continue; }
        i += l + 1;
    }
    o[w] = 0;
    /* trim */
    size_t a = 0;
    while (a < w && isspace((unsigned char)o[a])) a++;
    while (w > a && isspace((unsigned char)o[w - 1])) w--;
    memmove(o, o + a, w - a);
    o[w - a] = 0;
    return o;
}

/* Find attribute `name` in a tag body, either quote style, any order. */
static char *attr(const char *t, size_t n, const char *name) {
    size_t nl = strlen(name);
    for (size_t i = 0; i + nl < n; i++) {
        if (memcmp(t + i, name, nl)) continue;
        if (i && !isspace((unsigned char)t[i - 1])) continue;
        size_t j = i + nl;
        while (j < n && isspace((unsigned char)t[j])) j++;
        if (j >= n || t[j] != '=') continue;
        j++;
        while (j < n && isspace((unsigned char)t[j])) j++;
        if (j >= n || (t[j] != '"' && t[j] != '\'')) continue;
        const char *q = memchr(t + j + 1, t[j], n - j - 1);
        if (!q) return 0;
        return xml_text(t + j + 1, (size_t)(q - (t + j + 1)));
    }
    return 0;
}

static int has_ci(const char *s, const char *needle) {
    if (!s) return 0;
    size_t l = strlen(needle);
    for (; *s; s++) if (!strncasecmp(s, needle, l)) return 1;
    return 0;
}

static int is_acquisition(const char *rel, const char *type) {
    if (!rel || !type) return 0;
    /* buy, borrow, subscribe and sample are not a free download of the book */
    if (strcmp(rel, "http://opds-spec.org/acquisition") &&
        strcmp(rel, "http://opds-spec.org/acquisition/open-access")) return 0;
    return !strncasecmp(type, "application/epub+zip", 20);
}

static int is_feed_type(const char *type) {
    return has_ci(type, "atom+xml") || has_ci(type, "opds-catalog");
}

static void add_link(OpdsFeed *f, const char *base, const char *href) {
    char u[1024];
    if (!href || !opds_resolve(base, href, u, sizeof u)) return;
    char **nl = realloc(f->links, sizeof(char *) * (f->nlinks + 1));
    if (!nl) return;
    f->links = nl;
    f->links[f->nlinks++] = ndup(u, strlen(u));
}

char *opds_xml_text(const char *s, size_t n) { return xml_text(s, n); }
char *opds_xml_attr(const char *t, size_t n, const char *name) { return attr(t, n, name); }

/* Servers decorate titles: Kavita prefixes reading-progress glyphs and repeats the
 * series, "X - X". Symbols go; typographic punctuation stays. */
void opds_clean_title(const char *in, char *out, size_t n) {
    size_t w = 0;
    const unsigned char *p = (const unsigned char *)in;
    while (*p && w + 5 < n) {
        if (p[0] == 0xE2 && p[1] && p[2]) {
            unsigned cp = (p[0] & 0x0Fu) << 12 | (p[1] & 0x3Fu) << 6 | (p[2] & 0x3Fu);
            if (!(cp >= 0x2010 && cp <= 0x2027) && !(cp >= 0x2030 && cp <= 0x205E)) { p += 3; continue; }
            out[w++] = (char)*p++; out[w++] = (char)*p++; out[w++] = (char)*p++;
        } else out[w++] = (char)*p++;
    }
    out[w] = 0;
    char *a = out;
    while (*a == ' ') a++;
    if (!strncasecmp(a, "Continue Reading from ", 22)) a += 22;   /* Kavita's On Deck feed */
    memmove(out, a, strlen(a) + 1);
    w = strlen(out);
    while (w && out[w - 1] == ' ') out[--w] = 0;
    char *sep = strstr(out, " - ");
    if (sep && !strcmp(sep + 3, (*sep = 0, out))) { /* "X - X": keep X */ }
    else if (sep) *sep = ' ';
}

/* Comparison key, so one book from two sources is recognised: case and punctuation
 * dropped, and only the part before a subtitle. */
void opds_title_key(const char *in, char *out, size_t n) {
    size_t w = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p && w + 1 < n; p++) {
        if (*p == ':' || *p == '(' || *p == '[' ) break;
        if (p[0] == ' ' && p[1] == '-' && p[2] == ' ') break;
        if (*p >= 0x80) out[w++] = (char)*p;
        else if (isalnum(*p)) out[w++] = (char)tolower(*p);
    }
    out[w] = 0;
}

int opds_parse(const char *xml, const char *base, OpdsFeed *f) {
    memset(f, 0, sizeof *f);
    int in_entry = 0;
    char *e_id = 0, *e_title = 0, *e_url = 0;
    char **e_nav = 0; int e_nnav = 0;
    const char *p = xml;

    while ((p = ink_scan(p, '<'))) {
        if (!strncmp(p, "<!--", 4)) { const char *q = ink_scan_str(p, "-->"); if (!q) break; p = q + 3; continue; }
        if (!strncmp(p, "<![CDATA[", 9)) { const char *q = ink_scan_str(p, "]]>"); if (!q) break; p = q + 3; continue; }
        if (p[1] == '?' || p[1] == '!') { const char *q = ink_scan(p, '>'); if (!q) break; p = q + 1; continue; }
        const char *gt = ink_scan(p, '>');
        if (!gt) break;
        int closing = p[1] == '/';
        const char *nm = p + 1 + closing, *ne = nm;
        while (ne < gt && !isspace((unsigned char)*ne) && *ne != '/') ne++;
        const char *colon = memchr(nm, ':', (size_t)(ne - nm));
        if (colon) nm = colon + 1;          /* atom:link and friends */
        size_t nl = (size_t)(ne - nm);
        const char *body = ne;
        size_t bl = (size_t)(gt - ne);

        if (nl == 5 && !memcmp(nm, "entry", 5)) {
            if (!closing) {
                in_entry = 1;
                free(e_id); free(e_title); free(e_url);
                e_id = e_title = e_url = 0;
                for (int i = 0; i < e_nnav; i++) free(e_nav[i]);
                free(e_nav); e_nav = 0; e_nnav = 0;
            } else if (in_entry) {
                in_entry = 0;
                if (e_url) {
                    /* An entry with a book is a book, whatever else it links to. */
                    OpdsBook *nb = realloc(f->books, sizeof(OpdsBook) * (f->nbooks + 1));
                    if (nb) {
                        f->books = nb;
                        OpdsBook *b = &f->books[f->nbooks++];
                        b->url = e_url; e_url = 0;
                        b->id = e_id ? e_id : ndup(b->url, strlen(b->url)); e_id = 0;
                        char clean[512];
                        opds_clean_title(e_title ? e_title : "Untitled", clean, sizeof clean);
                        b->title = ndup(clean, strlen(clean));
                    }
                } else {
                    for (int i = 0; i < e_nnav; i++) add_link(f, base, e_nav[i]);
                }
            }
        } else if (nl == 4 && !memcmp(nm, "link", 4) && !closing) {
            char *rel = attr(body, bl, "rel"), *type = attr(body, bl, "type"), *href = attr(body, bl, "href");
            if (href && in_entry) {
                if (is_acquisition(rel, type)) {
                    char u[1024];
                    if (!e_url && opds_resolve(base, href, u, sizeof u)) e_url = ndup(u, strlen(u));
                } else if (is_feed_type(type) &&
                           (!rel || !strcmp(rel, "subsection") || !strcmp(rel, "alternate") ||
                            !strcmp(rel, "http://opds-spec.org/crawlable") || !strncmp(rel, "http://opds-spec.org/sort", 25))) {
                    char **nn = realloc(e_nav, sizeof(char *) * (e_nnav + 1));
                    if (nn) { e_nav = nn; e_nav[e_nnav++] = ndup(href, strlen(href)); }
                }
            } else if (href && rel && (!strcmp(rel, "next") || !strcmp(rel, "http://opds-spec.org/crawlable"))) {
                add_link(f, base, href);
            }
            free(rel); free(type); free(href);
        } else if (in_entry && !closing && gt[-1] != '/' &&
                   ((nl == 5 && !memcmp(nm, "title", 5)) || (nl == 2 && !memcmp(nm, "id", 2)))) {
            const char *start = gt + 1, *end = start;
            for (;;) {
                end = (char *)ink_scan(end, '<');
                if (!end) break;
                if (!strncmp(end, "<![CDATA[", 9)) { const char *q = ink_scan_str(end, "]]>"); if (!q) { end = 0; break; } end = q + 3; continue; }
                break;
            }
            if (!end) break;
            char *txt = xml_text(start, (size_t)(end - start));
            if (nl == 5) { if (!e_title) e_title = txt; else free(txt); }
            else         { if (!e_id) e_id = txt; else free(txt); }
            p = end;
            continue;
        }
        p = gt + 1;
    }
    free(e_id); free(e_title); free(e_url);
    for (int i = 0; i < e_nnav; i++) free(e_nav[i]);
    free(e_nav);
    return 0;
}

void opds_free(OpdsFeed *f) {
    for (int i = 0; i < f->nbooks; i++) { free(f->books[i].id); free(f->books[i].title); free(f->books[i].url); }
    for (int i = 0; i < f->nlinks; i++) free(f->links[i]);
    free(f->books); free(f->links);
    memset(f, 0, sizeof *f);
}

static int is_http(const char *u) {
    return !strncasecmp(u, "http://", 7) || !strncasecmp(u, "https://", 8);
}

static int url_is_clean(const char *u) {
    for (; *u; u++) if ((unsigned char)*u <= 0x20 || *u == 0x7f) return 0;
    return 1;
}

int opds_resolve(const char *base, const char *href, char *out, size_t n) {
    out[0] = 0;
    if (!href || !*href || !url_is_clean(href)) return 0;
    int r;
    const char *colon = strchr(href, ':'), *sl = strchr(href, '/');
    int has_scheme = colon && (!sl || colon < sl) && colon > href;
    if (has_scheme) {
        for (const char *c = href; c < colon; c++)
            if (!isalnum((unsigned char)*c) && *c != '+' && *c != '-' && *c != '.') has_scheme = 0;
    }
    if (has_scheme) {
        if (!is_http(href)) return 0;           /* file:, javascript: and so on */
        r = snprintf(out, n, "%s", href);
    } else {
        if (!is_http(base)) return 0;
        const char *hs = strstr(base, "://") + 3;
        const char *path = strchr(hs, '/');
        size_t origin = path ? (size_t)(path - base) : strlen(base);
        size_t scheme = (size_t)(hs - base);
        if (href[0] == '/' && href[1] == '/') {
            r = snprintf(out, n, "%.*s%s", (int)scheme - 2, base, href);
        } else if (href[0] == '/') {
            r = snprintf(out, n, "%.*s%s", (int)origin, base, href);
        } else {
            size_t bl = strcspn(base, "?#");
            if (href[0] == '?') {
                r = snprintf(out, n, "%.*s%s", (int)bl, base, href);
            } else {
                size_t dir = bl;
                while (dir > origin && base[dir - 1] != '/') dir--;
                if (dir <= origin) r = snprintf(out, n, "%.*s/%s", (int)origin, base, href);
                else r = snprintf(out, n, "%.*s%s", (int)dir, base, href);
            }
        }
    }
    if (r < 0 || (size_t)r >= n) { out[0] = 0; return 0; }

    /* collapse ./ and ../ in the path */
    char *hs = strstr(out, "://");
    if (!hs) return 0;
    char *path = strchr(hs + 3, '/');
    if (path) {
        char *qs = path + strcspn(path, "?#");
        char tail[1024];
        snprintf(tail, sizeof tail, "%s", qs);
        *qs = 0;
        char *w = path, *rd = path;
        while (*rd) {
            if (!strncmp(rd, "/./", 3)) { rd += 2; }
            else if (!strcmp(rd, "/.")) { rd[1] = 0; }
            else if (!strncmp(rd, "/../", 4) || !strcmp(rd, "/..")) {
                while (w > path && *--w != '/') { }
                rd += 3;
                if (!*rd) { *w++ = '/'; }
            } else {
                *w++ = *rd++;
            }
        }
        *w = 0;
        size_t used = strlen(out);
        snprintf(out + used, n - used, "%s", tail);
    }
    return 1;
}

static size_t origin_len(const char *u) {
    const char *hs = strstr(u, "://");
    if (!hs) return 0;
    return (size_t)(hs + 3 - u) + strcspn(hs + 3, "/?#");
}

int opds_same_origin(const char *a, const char *b) {
    size_t la = origin_len(a), lb = origin_len(b);
    return la && la == lb && !strncasecmp(a, b, la);
}

void opds_safe_name(const char *title, char *out, size_t n) {
    size_t w = 0;
    int sp = 1;
    for (const unsigned char *p = (const unsigned char *)title; *p && w + 5 < n && w < 100; p++) {
        unsigned char c = *p;
        if (c < 0x20 || strchr("/\\:*?\"<>|'`$", c)) c = ' ';
        if (c == ' ') { if (sp) continue; sp = 1; } else sp = 0;
        if (w == 0 && (c == '.' || c == '-')) continue;
        out[w++] = (char)c;
    }
    if (w && w >= 100) {
        size_t first=w-1;
        while (first && ((unsigned char)out[first]&0xc0)==0x80) first--;
        unsigned char lead=(unsigned char)out[first];
        size_t need=lead>=0xf0 ? 4 : lead>=0xe0 ? 3 : lead>=0xc0 ? 2 : 1;
        if (w-first<need) w=first;
    }
    while (w > 0 && (out[w - 1] == ' ' || out[w - 1] == '.')) w--;
    if (!w) { snprintf(out, n, "Untitled"); return; }
    out[w] = 0;
}

void opds_b64(const char *in, char *out, size_t n) {
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t l = strlen(in), w = 0;
    const unsigned char *s = (const unsigned char *)in;
    for (size_t i = 0; i < l && w + 5 < n; i += 3) {
        unsigned v = s[i] << 16 | (i + 1 < l ? s[i + 1] << 8 : 0) | (i + 2 < l ? s[i + 2] : 0);
        out[w++] = T[v >> 18]; out[w++] = T[v >> 12 & 63];
        out[w++] = i + 1 < l ? T[v >> 6 & 63] : '=';
        out[w++] = i + 2 < l ? T[v & 63] : '=';
    }
    out[w] = 0;
}
