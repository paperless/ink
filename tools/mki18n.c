// SPDX-License-Identifier: GPL-3.0-or-later
/* The interface's translations, from i18n/, into gen/include/i18n_data.h. build.zig builds this for the host and runs
 * it from the project root before anything that includes the header.
 *
 * The English is in the C source, where L("..."), N_("...") or ui_label("...") marks it. i18n/languages.tsv lists the
 * languages, in the order the picker shows them. Each other language has i18n/<tag>.tsv: the English, a tab, and the
 * translation, one per line, in UTF-8, with \n for a new line. Lines starting with # are comments.
 *
 * Stops the build when a translation's printf conversions differ from the English, or when a file translates text the
 * source no longer has. Text a file doesn't translate yet shows in English, and the host tests count it.
 *
 *   mki18n [out.h]        write the header, if it changed
 *   mki18n check <tag>    what i18n/<tag>.tsv lacks, and what's wrong in any file
 *   mki18n keys <file>    the English, one per line, with where it's used: for whoever translates */
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef struct { unsigned char *p; size_t n, cap; } Buf;

__attribute__((noreturn, format(printf, 1, 2))) static void die(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

static void *xrealloc(void *p, size_t n) {
    p = realloc(p, n ? n : 1);
    if (!p) die("mki18n: out of memory");
    return p;
}

static void put(Buf *b, const void *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        while (b->n + n + 1 > b->cap) b->cap = b->cap ? b->cap * 2 : 256;
        b->p = xrealloc(b->p, b->cap);
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = 0;
}
static void putc_(Buf *b, int c) { unsigned char x = (unsigned char)c; put(b, &x, 1); }
static void puts_(Buf *b, const char *s) { put(b, s, strlen(s)); }
__attribute__((format(printf, 2, 3))) static void putf(Buf *b, const char *fmt, ...) {
    char tmp[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n < 0 || n >= (int)sizeof tmp) die("mki18n: line too long");
    put(b, tmp, (size_t)n);
}

static char *dup_n(const void *s, size_t n) {
    char *d = xrealloc(NULL, n + 1);
    memcpy(d, s, n);
    d[n] = 0;
    return d;
}

static int read_file(const char *path, Buf *out) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char tmp[65536];
    size_t n;
    out->n = 0;
    put(out, "", 0);
    while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) put(out, tmp, n);
    if (ferror(f)) die("%s: can't read", path);
    fclose(f);
    return 1;
}

/* ---- text ---- */

/* CP1252 0x80..0x9F; 0 where it has no character. */
static const unsigned short CP1252[32] = {
    0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178,
};

/* The code point at s[*i], strictly as UTF-8, or -1. */
static long utf8_at(const unsigned char *s, size_t n, size_t *i) {
    unsigned c = s[*i];
    int len = c < 0x80 ? 1 : c >= 0xC2 && c <= 0xDF ? 2 : c >= 0xE0 && c <= 0xEF ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
    if (!len || *i + (size_t)len > n) return -1;
    long cp = len == 1 ? c : c & (0x7F >> len);
    for (int k = 1; k < len; k++) {
        if ((s[*i + k] & 0xC0) != 0x80) return -1;
        cp = cp << 6 | (s[*i + k] & 0x3F);
    }
    if ((len == 3 && cp < 0x800) || (len == 4 && (cp < 0x10000 || cp > 0x10FFFF)) || (cp >= 0xD800 && cp <= 0xDFFF))
        return -1;
    *i += (size_t)len;
    return cp;
}

static int valid_utf8(const unsigned char *s, size_t n) {
    for (size_t i = 0; i < n;)
        if (utf8_at(s, n, &i) < 0) return 0;
    return 1;
}

static void put_utf8(Buf *b, long cp) {
    if (cp < 0x80) putc_(b, (int)cp);
    else if (cp < 0x800) { putc_(b, 0xC0 | (int)(cp >> 6)); putc_(b, 0x80 | (int)(cp & 0x3F)); }
    else if (cp < 0x10000) { putc_(b, 0xE0 | (int)(cp >> 12)); putc_(b, 0x80 | (int)(cp >> 6 & 0x3F)); putc_(b, 0x80 | (int)(cp & 0x3F)); }
    else { putc_(b, 0xF0 | (int)(cp >> 18)); putc_(b, 0x80 | (int)(cp >> 12 & 0x3F)); putc_(b, 0x80 | (int)(cp >> 6 & 0x3F)); putc_(b, 0x80 | (int)(cp & 0x3F)); }
}

/* Interface text is CP1252, or UTF-8 where it needs characters CP1252 lacks. This is it as UTF-8, as the files
 * write it. */
static char *text_of(const char *key, const char *where) {
    const unsigned char *s = (const unsigned char *)key;
    size_t n = strlen(key);
    if (valid_utf8(s, n)) return dup_n(s, n);
    Buf b = {0};
    put(&b, "", 0);
    for (size_t i = 0; i < n; i++) {
        long cp = s[i] >= 0x80 && s[i] < 0xA0 ? CP1252[s[i] - 0x80] : s[i];
        if (!cp) die("%s: byte 0x%02X is neither UTF-8 nor CP1252", where, s[i]);
        put_utf8(&b, cp);
    }
    return (char *)b.p;
}

/* Would src/script.c read any of this as UTF-8? Then a CP1252 string would turn into other letters. */
static int looks_multibyte(const unsigned char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        int len = s[i] >= 0xC2 && s[i] <= 0xDF ? 2 : s[i] >= 0xE0 && s[i] <= 0xEF ? 3 : s[i] >= 0xF0 && s[i] <= 0xF4 ? 4 : 0;
        if (!len || i + (size_t)len > n) continue;
        int k = 1;
        while (k < len && (s[i + k] & 0xC0) == 0x80) k++;
        if (k == len) return 1;
    }
    return 0;
}

/* UTF-8 text as the interface stores it: CP1252 when every character has a byte there and the result can't be
 * mistaken for UTF-8, else UTF-8. */
static void encode(Buf *out, const char *text) {
    const unsigned char *s = (const unsigned char *)text;
    size_t n = strlen(text);
    Buf b = {0};
    put(&b, "", 0);
    for (size_t i = 0; i < n;) {
        long cp = utf8_at(s, n, &i);
        if (cp < 0) die("not UTF-8: %s", text);
        int byte = -1;
        if (cp < 0x80 || (cp >= 0xA0 && cp <= 0xFF)) byte = (int)cp;
        else
            for (int k = 0; k < 32; k++)
                if (CP1252[k] && CP1252[k] == cp) byte = 0x80 + k;
        if (byte < 0) { free(b.p); put(out, s, n); return; }
        putc_(&b, byte);
    }
    if (looks_multibyte(b.p, b.n)) put(out, s, n);
    else put(out, b.p, b.n);
    free(b.p);
}

/* A C string literal of these bytes. ? as an escape, so no trigraphs. */
static void c_literal(Buf *o, const unsigned char *s, size_t n) {
    int prev_hex = 0;
    putc_(o, '"');
    for (size_t i = 0; i < n; i++) {
        unsigned c = s[i];
        if (c == '\\') { puts_(o, "\\\\"); prev_hex = 0; }
        else if (c == '"') { puts_(o, "\\\""); prev_hex = 0; }
        else if (c == '\n') { puts_(o, "\\n"); prev_hex = 0; }
        else if (c >= 32 && c < 127 && c != '?') {
            if (prev_hex && strchr("0123456789abcdefABCDEF", (int)c)) puts_(o, "\"\"");
            putc_(o, (int)c);
            prev_hex = 0;
        } else { putf(o, "\\x%02X", c); prev_hex = 1; }
    }
    putc_(o, '"');
}

/* The printf conversions in s, each ending in a newline, and whether a % is left over that starts none. */
static char *conversions(const char *s, int *stray) {
    Buf b = {0};
    put(&b, "", 0);
    *stray = 0;
    for (size_t i = 0; s[i];) {
        if (s[i] != '%') { i++; continue; }
        size_t j = i + 1;
        if (s[j] == '%') j++;
        else {
            while (s[j] && strchr("-+ #0", s[j])) j++;
            if (s[j] == '*') j++;
            else while (s[j] >= '0' && s[j] <= '9') j++;
            if (s[j] == '.' && (s[j + 1] == '*' || (s[j + 1] >= '0' && s[j + 1] <= '9'))) {
                j++;
                if (s[j] == '*') j++;
                else while (s[j] >= '0' && s[j] <= '9') j++;
            }
            if ((s[j] == 'h' && s[j + 1] == 'h') || (s[j] == 'l' && s[j + 1] == 'l')) j += 2;
            else if (s[j] && strchr("hljztL", s[j])) j++;
            if (!s[j] || !strchr("diouxXeEfFgGaAcspn", s[j])) { *stray = 1; i++; continue; }
            j++;
        }
        put(&b, s + i, j - i);
        putc_(&b, '\n');
        i = j;
    }
    return (char *)b.p;
}

/* ---- the source ---- */

typedef struct { char *key, *text, *file; int line; } Key;
static Key *g_keys;
static size_t g_nkeys;

static int is_ident(int c) { return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

/* Past a C string literal that starts at s[i], appending its bytes to out when given. */
static size_t literal(const char *s, size_t n, size_t i, Buf *out, const char *file, int line) {
    for (i++; i < n && s[i] != '"'; i++) {
        if (s[i] == '\n') die("src/%s:%d: a string runs past the end of the line", file, line);
        if (s[i] != '\\') { if (out) putc_(out, s[i]); continue; }
        if (++i >= n) break;
        int c = (unsigned char)s[i];
        if (c == '\n') { line++; continue; }
        if (c == 'x') {
            unsigned v = 0;
            while (i + 1 < n && s[i + 1] && strchr("0123456789abcdefABCDEF", s[i + 1])) {
                int d = s[++i];
                v = v * 16 + (unsigned)(d <= '9' ? d - '0' : (d | 32) - 'a' + 10);
            }
            c = (int)(v & 0xFF);
        } else if (c >= '0' && c <= '7') {
            unsigned v = (unsigned)(c - '0');
            for (int k = 0; k < 2 && i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '7'; k++) v = v * 8 + (unsigned)(s[++i] - '0');
            c = (int)(v & 0xFF);
        } else {
            const char *from = "ntr\\\"'?abfv", *to = "\n\t\r\\\"'?\a\b\f\v";
            const char *p = strchr(from, c);
            if (!p || !c) die("src/%s:%d: unknown escape \\%c", file, line, c);
            c = (unsigned char)to[p - from];
        }
        if (out) putc_(out, c);
    }
    return i + 1;
}

static void add_key(char *key, const char *file, int line) {
    for (size_t k = 0; k < g_nkeys; k++)
        if (!strcmp(g_keys[k].key, key)) { free(key); return; }
    g_keys = xrealloc(g_keys, (g_nkeys + 1) * sizeof *g_keys);
    char where[300];
    snprintf(where, sizeof where, "src/%s:%d", file, line);
    g_keys[g_nkeys++] = (Key){ key, text_of(key, where), dup_n(file, strlen(file)), line };
}

/* L("..."), N_("...") and ui_label("...") with literals only, outside comments and other literals. */
static void scan(const char *file, const char *s, size_t n) {
    int line = 1;
    for (size_t i = 0; i < n;) {
        char c = s[i];
        if (c == '\n') { line++; i++; }
        else if (c == '/' && i + 1 < n && s[i + 1] == '*') {
            const char *e = strstr(s + i + 2, "*/");
            size_t end = e ? (size_t)(e - s) + 2 : n;
            for (; i < end; i++) line += s[i] == '\n';
        } else if (c == '/' && i + 1 < n && s[i + 1] == '/') {
            while (i < n && s[i] != '\n') i++;
        } else if (c == '"') {
            size_t a = i;
            i = literal(s, n, i, NULL, file, line);
            for (; a < i && a < n; a++) line += s[a] == '\n';
        }
        else if (c == '\'') {
            for (i++; i < n && s[i] != '\''; i++) if (s[i] == '\\') i++;
            i++;
        } else if (is_ident((unsigned char)c)) {
            size_t a = i;
            while (i < n && is_ident((unsigned char)s[i])) i++;
            size_t len = i - a;
            if (!((len == 1 && s[a] == 'L') || (len == 2 && !memcmp(s + a, "N_", 2)) || (len == 8 && !memcmp(s + a, "ui_label", 8))))
                continue;
            if (i >= n || s[i] != '(') continue;
            size_t j = i + 1;
            int at = line;
            Buf b = {0};
            put(&b, "", 0);
            int lits = 0;
            for (;;) {
                while (j < n && strchr(" \t\r\n", s[j])) j++;
                if (j < n && s[j] == '"') { j = literal(s, n, j, &b, file, at); lits++; continue; }
                break;
            }
            if (lits && j < n && s[j] == ')' && b.n) {
                add_key((char *)b.p, file, at);
                for (; i < j; i++) line += s[i] == '\n';
            } else free(b.p);
        } else i++;
    }
}

static int cmp_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static int cmp_key(const void *a, const void *b) { return strcmp(((const Key *)a)->key, ((const Key *)b)->key); }
static int cmp_where(const void *a, const void *b) {
    const Key *x = a, *y = b;
    int d = strcmp(x->file, y->file);
    return d ? d : x->line - y->line;
}

static void keys_in_source(void) {
    DIR *d = opendir("src");
    if (!d) die("mki18n: run it from the project root");
    char **names = NULL;
    size_t nn = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l < 3 || strcmp(e->d_name + l - 2, ".c") || !strcmp(e->d_name, "hosttest.c") || !strcmp(e->d_name, "uitest.c"))
            continue;
        names = xrealloc(names, (nn + 1) * sizeof *names);
        names[nn++] = dup_n(e->d_name, l);
    }
    closedir(d);
    qsort(names, nn, sizeof *names, cmp_name);
    Buf src = {0};
    for (size_t k = 0; k < nn; k++) {
        char path[300];
        snprintf(path, sizeof path, "src/%s", names[k]);
        if (!read_file(path, &src)) die("%s: %s", path, strerror(errno));
        scan(names[k], (const char *)src.p, src.n);
        free(names[k]);
    }
    free(names);
    free(src.p);
}

/* ---- the translations ---- */

/* The lines of a TSV file that aren't blank or comments, split at their tabs. Returns the field count. */
static int fields(char *line, char **f, int max) {
    int n = 0;
    f[n++] = line;
    for (char *p = line; *p; p++)
        if (*p == '\t') {
            *p = 0;
            if (n < max) f[n] = p + 1;
            n++;
        }
    return n;
}

static char *unescape(const char *s) {
    Buf b = {0};
    put(&b, "", 0);
    for (; *s; s++) {
        if (*s == '\\' && s[1]) {
            char e = *++s;
            if (e == 'n') putc_(&b, '\n');
            else if (e == 't') putc_(&b, '\t');
            else if (e == '\\') putc_(&b, '\\');
            else { putc_(&b, '\\'); putc_(&b, e); }
        } else putc_(&b, *s);
    }
    return (char *)b.p;
}

typedef struct { char *tag, *name; int region; char kind[16]; } Lang;

static int region_of(const char *r, const char *where) {
    static const char *const names[] = { "JP", "KR", "SC", "TC", "HK" };   /* SH_CJK_* in src/script.h */
    if (!strcmp(r, "-")) return -1;
    for (int k = 0; k < 5; k++)
        if (!strcmp(r, names[k])) return k;
    die("%s: unknown region %s", where, r);
}

static void quoted(FILE *f, const char *s) {
    fputc('\'', f);
    for (; *s; s++)
        if (*s == '\n') fputs("\\n", f);
        else if (*s == '\\' || *s == '\'') fprintf(f, "\\%c", *s);
        else fputc(*s, f);
    fputc('\'', f);
}

/* The offset of s in the pool, adding it the first time: each translation is stored once. */
static unsigned pool_add(Buf *pool, const unsigned char *s, size_t n) {
    static unsigned *slots;
    static size_t nslots, used;
    if (2 * (used + 1) > nslots) {
        unsigned *old = slots;
        size_t was = nslots;
        nslots = nslots ? nslots * 2 : 4096;
        slots = calloc(nslots, sizeof *slots);
        if (!slots) die("mki18n: out of memory");
        for (size_t k = 0; k < was; k++)
            if (old[k]) {
                const char *t = (const char *)pool->p + old[k];
                unsigned long h = 5381;
                for (; *t; t++) h = h * 33 + (unsigned char)*t;
                size_t at = h & (nslots - 1);
                while (slots[at]) at = (at + 1) & (nslots - 1);
                slots[at] = old[k];
            }
        free(old);
    }
    unsigned long h = 5381;
    for (size_t k = 0; k < n; k++) h = h * 33 + s[k];
    size_t at = h & (nslots - 1);
    for (; slots[at]; at = (at + 1) & (nslots - 1)) {
        const char *t = (const char *)pool->p + slots[at];
        if (strlen(t) == n && !memcmp(t, s, n)) return slots[at];
    }
    if (pool->n > 0xFFFFFFF0u) die("mki18n: too much text");
    slots[at] = (unsigned)pool->n;
    used++;
    put(pool, s, n);
    putc_(pool, 0);
    return slots[at];
}

static int run(const char *out_path, const char *check) {
    keys_in_source();
    qsort(g_keys, g_nkeys, sizeof *g_keys, cmp_key);     /* strcmp order, for the binary search in ui.c */

    Buf file = {0};
    if (!read_file("i18n/languages.tsv", &file)) die("i18n/languages.tsv: %s", strerror(errno));
    Lang *langs = NULL;
    size_t nl = 0;
    int ln = 0;
    for (char *line = (char *)file.p, *next; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        ln++;
        if (!*line || *line == '#') continue;
        char *f[4], where[64];
        snprintf(where, sizeof where, "i18n/languages.tsv:%d", ln);
        if (fields(line, f, 4) != 4) die("%s: needs tag, name, region and kind, split by tabs", where);
        if (strlen(f[3]) >= sizeof langs->kind) die("%s: unknown kind", where);
        langs = xrealloc(langs, (nl + 1) * sizeof *langs);
        Lang *l = &langs[nl++];
        l->tag = dup_n(f[0], strlen(f[0]));
        l->name = dup_n(f[1], strlen(f[1]));
        l->region = region_of(f[2], where);
        strcpy(l->kind, f[3]);
    }
    if (!nl || strcmp(langs[0].kind, "source")) die("i18n/languages.tsv: the first language is the source, the English in the code");

    Buf pool = {0}, bad = {0}, enc = {0};
    putc_(&pool, 0);
    unsigned *at = calloc(nl * g_nkeys ? nl * g_nkeys : 1, sizeof *at);
    int *missing = calloc(nl, sizeof *missing);
    if (!at || !missing) die("mki18n: out of memory");
    int nbad_check = 0;
    for (size_t li = 1; li < nl; li++) {
        Lang *l = &langs[li];
        unsigned *row = at + li * g_nkeys;
        char path[300];
        snprintf(path, sizeof path, "i18n/%s.tsv", l->tag);
        int have = read_file(path, &file), done = 0;
        char **seen = NULL;
        size_t nseen = 0;
        ln = 0;
        for (char *line = have ? (char *)file.p : NULL, *next; line && *line; line = next) {
            next = strchr(line, '\n');
            if (next) *next++ = 0;
            ln++;
            if (!*line || *line == '#') continue;
            char *f[2];
            if (fields(line, f, 2) != 2) die("%s:%d: needs the English, one tab, then the translation", path, ln);
            char *en = unescape(f[0]), *tr = unescape(f[1]);
            for (size_t k = 0; k < nseen; k++)
                if (!strcmp(seen[k], en)) die("%s:%d: translated twice", path, ln);
            seen = xrealloc(seen, (nseen + 1) * sizeof *seen);
            seen[nseen++] = en;
            done++;
            size_t before = bad.n;
            size_t key = g_nkeys;
            for (size_t k = 0; k < g_nkeys; k++)
                if (!strcmp(g_keys[k].text, en)) { key = k; break; }
            int s1, s2;
            char *c1 = conversions(en, &s1), *c2 = conversions(tr, &s2);
            const char *p = tr;
            while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
            if (key == g_nkeys) putf(&bad, "%s:%d: the source no longer has this English\n", path, ln);
            else if (strcmp(c1, c2) || s2) putf(&bad, "%s:%d: the %% conversions differ from the English\n", path, ln);
            else if ((en[0] == '*') != (tr[0] == '*')) putf(&bad, "%s:%d: AI actions start with *\n", path, ln);
            else if (!*p) putf(&bad, "%s:%d: empty\n", path, ln);
            free(c1);
            free(c2);
            if (bad.n != before) {
                if (check && !strcmp(check, l->tag)) nbad_check++;
                free(tr);
                continue;
            }
            enc.n = 0;
            encode(&enc, tr);
            free(tr);
            row[key] = pool_add(&pool, enc.p, enc.n);
        }
        for (size_t k = 0; k < nseen; k++) free(seen[k]);
        free(seen);
        int gaps = 0;
        if (!strcmp(l->kind, "full"))
            for (size_t k = 0; k < g_nkeys; k++)
                if (!row[k]) {
                    gaps++;
                    if (check && !strcmp(check, l->tag)) { fputs("missing: ", stdout); quoted(stdout, g_keys[k].text); fputc('\n', stdout); }
                }
        missing[li] = gaps;
        if (check && !strcmp(check, l->tag)) printf("%s: %d translated, %d missing, %d wrong\n", l->tag, done, gaps, nbad_check);
    }
    if (bad.n) { fputs((char *)bad.p, stderr); return 1; }
    if (check) return 0;

    Buf o = {0};
    puts_(&o, "/* Generated by tools/mki18n.c from i18n/ and the text the source marks. Don't edit. */\n");
    putf(&o, "#define I18N_NLANGS %zu\n#define I18N_NKEYS %zu\n", nl, g_nkeys);
    puts_(&o, "static const struct { const char *tag, *name; int region, missing; } i18n_langs[I18N_NLANGS] = {\n");
    for (size_t li = 0; li < nl; li++) {
        puts_(&o, "    { ");
        c_literal(&o, (unsigned char *)langs[li].tag, strlen(langs[li].tag));
        puts_(&o, ", ");
        enc.n = 0;
        encode(&enc, langs[li].name);
        c_literal(&o, enc.p, enc.n);
        putf(&o, ", %d, %d },\n", langs[li].region, missing[li]);
    }
    puts_(&o, "};\nstatic const char *const i18n_keys[I18N_NKEYS] = {\n");
    for (size_t k = 0; k < g_nkeys; k++) {
        puts_(&o, "    ");
        c_literal(&o, (unsigned char *)g_keys[k].key, strlen(g_keys[k].key));
        puts_(&o, ",\n");
    }
    puts_(&o, "};\nstatic const char i18n_pool[] =\n");
    for (size_t i = 0; i < pool.n; i += 2048) {
        puts_(&o, "    ");
        c_literal(&o, pool.p + i, pool.n - i < 2048 ? pool.n - i : 2048);
        putc_(&o, '\n');
    }
    puts_(&o, ";\n/* An offset into i18n_pool for each language and text; 0 shows the English. */\n");
    puts_(&o, "static const unsigned i18n_at[I18N_NLANGS][I18N_NKEYS] = {\n");
    for (size_t li = 0; li < nl; li++) {
        puts_(&o, "    {");
        for (size_t k = 0; k < g_nkeys; k++) putf(&o, k ? ",%u" : "%u", at[li * g_nkeys + k]);
        puts_(&o, "},\n");
    }
    puts_(&o, "};\n");

    Buf old = {0};
    if (read_file(out_path, &old) && old.n == o.n && !memcmp(old.p, o.p, o.n)) return 0;
    char tmp[600];
    snprintf(tmp, sizeof tmp, "%s.tmp", out_path);
    FILE *f = fopen(tmp, "wb");
    if (!f) die("%s: %s", tmp, strerror(errno));
    if (fwrite(o.p, 1, o.n, f) != o.n || fclose(f)) die("%s: can't write", tmp);
    if (rename(tmp, out_path)) die("%s: %s", out_path, strerror(errno));
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "check")) return run(NULL, argv[2]);
    if (argc == 3 && !strcmp(argv[1], "keys")) {
        keys_in_source();
        qsort(g_keys, g_nkeys, sizeof *g_keys, cmp_where);
        FILE *f = fopen(argv[2], "wb");
        if (!f) die("%s: %s", argv[2], strerror(errno));
        for (size_t k = 0; k < g_nkeys; k++) {
            for (const char *s = g_keys[k].text; *s; s++)
                if (*s == '\\') fputs("\\\\", f);
                else if (*s == '\n') fputs("\\n", f);
                else fputc(*s, f);
            fprintf(f, "\tsrc/%s:%d\n", g_keys[k].file, g_keys[k].line);
        }
        return fclose(f) ? 1 : 0;
    }
    if (argc > 2) die("usage: mki18n [out.h] | check <tag> | keys <file>");
    const char *out = argc == 2 ? argv[1] : "gen/include/i18n_data.h";
    mkdir("gen", 0755);
    mkdir("gen/include", 0755);
    return run(out, NULL);
}
