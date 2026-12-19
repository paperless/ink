/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "notes.h"
#include <stdlib.h>
#include <string.h>

static char *dupn(const char *s, size_t n) {
    char *d = malloc(n + 1);
    if (d) { memcpy(d, s, n); d[n] = 0; }
    return d;
}

static void append(char **dst, const char *s, size_t n, const char *sep) {
    size_t a = *dst ? strlen(*dst) : 0, sl = a ? strlen(sep) : 0;
    char *d = realloc(*dst, a + sl + n + 1);
    if (!d) return;
    if (sl) memcpy(d + a, sep, sl);
    memcpy(d + a + sl, s, n);
    d[a + sl + n] = 0;
    *dst = d;
}

int notes_parse(const char *txt, Mark **out) {
    Mark *v = 0;
    int n = 0, in_block = 0;
    const char *p = txt;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        size_t tl = len;
        while (tl && (p[tl - 1] == '\r' || p[tl - 1] == ' ')) tl--;
        if (tl >= 3 && !strncmp(p, "## ", 3)) {
            in_block = 0;
            char line[256];
            snprintf(line, sizeof line, "%.*s", (int)tl, p);
            const char *at = strrchr(line, '@');
            int off = -1, ln = 0, pct = 0, is_u8 = at && at[1] == 'u';
            int type = !strncmp(line + 3, "bookmark", 8) ? MARK_BOOKMARK :
                       !strncmp(line + 3, "note", 4) ? MARK_NOTE :
                       !strncmp(line + 3, "highlight", 9) ? MARK_HIGHLIGHT : -1;
            if (type >= 0 && at && sscanf(at + (is_u8 ? 2 : 1), "%d+%d", &off, &ln) == 2 && off >= 0 && ln > 0 && ln <= 0x7fffffff - off && n < 10000) {
                Mark *nv = realloc(v, sizeof(Mark) * (n + 1));
                if (nv) {
                    v = nv;
                    Mark *m = &v[n++];
                    memset(m, 0, sizeof *m);
                    m->type = type; m->off = off; m->len = ln; m->utf8 = is_u8;
                    const char *b1 = strchr(line, '|');
                    if (b1) {
                        b1++;
                        while (*b1 == ' ') b1++;
                        size_t w = strcspn(b1, "|");
                        while (w && b1[w - 1] == ' ') w--;
                        snprintf(m->when, sizeof m->when, "%.*s", (int)w, b1);
                        const char *b2 = strchr(b1, '|');
                        if (b2 && sscanf(b2 + 1, " %d%%", &pct) == 1) m->pct = pct;
                    }
                    in_block = 1;
                }
            }
        } else if (in_block && tl) {
            Mark *m = &v[n - 1];
            if (tl >= 2 && p[0] == '>' && p[1] == ' ') append(&m->quote, p + 2, tl - 2, " ");
            else append(&m->note, p, tl, "\n");
        }
        p = nl ? nl + 1 : 0;
    }
    /* a block with no quote is still a place in the book */
    for (int i = 0; i < n; i++) if (!v[i].quote) v[i].quote = dupn("", 0);
    *out = v;
    return n;
}

void notes_write(FILE *f, const char *title, const Mark *m, int n) {
    fprintf(f, "# %s\n", title);
    for (int i = 0; i < n; i++) {
        fprintf(f, "\n## %s | %s | %d%% | @%s%d+%d\n", m[i].type == MARK_BOOKMARK ? "bookmark" : m[i].type == MARK_NOTE ? "note" : "highlight",
                m[i].when, m[i].pct, m[i].utf8 ? "u" : "", m[i].off, m[i].len);
        if (m[i].quote && *m[i].quote) fprintf(f, "> %s\n", m[i].quote);
        if (m[i].note && *m[i].note) fprintf(f, "%s\n", m[i].note);
    }
}

void notes_free(Mark *m, int n) {
    for (int i = 0; i < n; i++) { free(m[i].quote); free(m[i].note); }
    free(m);
}
