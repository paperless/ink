/* SPDX-License-Identifier: GPL-3.0-or-later */
/* hyph.c -- see hyph.h. */
#include "hyph.h"
#include "script.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>

#define HY_MAXWORD 64
#define HY_LEFT    2        /* letters kept before a break */
#define HY_RIGHT   3        /* and carried after it */
#define HY_MINWORD 6

typedef struct { uint32_t key, lev; uint16_t n; uint16_t used; } Ent;
typedef struct {
    char code[16];
    Ent *tab; uint32_t mask;
    uint32_t *keys; unsigned char *levs;
    int maxlen;
} Set;

/* Two: the book and its translation, so the pill doesn't reload anything. */
static Set g_sets[2];
static Set *g_cur_set;

static void set_free(Set *s) { free(s->tab); free(s->keys); free(s->levs); memset(s, 0, sizeof *s); }

static uint32_t hash_step(uint32_t h, uint32_t c) { return (h ^ c) * 16777619u; }

static int set_load(Set *s, const char *code) {
    char file[48];
    size_t size = 0;
    snprintf(file, sizeof file, "hyph-%s.txt", code);
    unsigned char *d = sh_read_data(file, &size);
    if (!d) return 0;
    size_t lines = 1;
    for (size_t i = 0; i < size; i++) if (d[i] == '\n') lines++;
    uint32_t cap = 16;
    while (cap < lines * 2) cap <<= 1;
    s->tab = calloc(cap, sizeof *s->tab);
    s->keys = malloc(sizeof(uint32_t) * (size + 1));     /* never more letters than bytes */
    s->levs = malloc(size + lines + 1);
    if (!s->tab || !s->keys || !s->levs) { free(d); set_free(s); return 0; }
    s->mask = cap - 1;
    uint32_t nk = 0, nl = 0;
    int i = 0;
    while ((size_t)i < size) {
        uint32_t k0 = nk, l0 = nl, h = 2166136261u;
        s->levs[nl] = 0;
        while ((size_t)i < size && d[i] != '\n') {
            if (d[i] >= '0' && d[i] <= '9') { s->levs[nl] = (unsigned char)(d[i] - '0'); i++; continue; }
            unsigned cp = sh_next((const char *)d, (int)size, &i);
            if (!cp) break;
            s->keys[nk++] = cp;
            h = hash_step(h, cp);
            s->levs[++nl] = 0;
        }
        i++;
        int n = (int)(nk - k0);
        nl++;
        if (n <= 0 || n >= 0xFFFF) { nk = k0; nl = l0; continue; }
        if (n > s->maxlen) s->maxlen = n;
        uint32_t at = h & s->mask;
        while (s->tab[at].used) at = (at + 1) & s->mask;
        s->tab[at] = (Ent){ k0, l0, (uint16_t)n, 1 };
    }
    free(d);
    return 1;
}

int hy_set(const char *code) {
    if (!code || !code[0]) { g_cur_set = 0; return 0; }
    for (int i = 0; i < 2; i++)
        if (!strcmp(g_sets[i].code, code)) { g_cur_set = g_sets[i].tab ? &g_sets[i] : 0; return g_cur_set != 0; }
    /* keep whichever is in use now */
    Set *s = g_cur_set == &g_sets[0] ? &g_sets[1] : &g_sets[0];
    set_free(s);
    snprintf(s->code, sizeof s->code, "%s", code);      /* remembered even if missing, so it isn't retried */
    g_cur_set = set_load(s, code) ? s : 0;
    if (!g_cur_set) fprintf(stderr, "hyph: no patterns for %s\n", code);
    return g_cur_set != 0;
}

int hy_active(void) { return g_cur_set != 0; }

static unsigned lower(unsigned c) {
    if (c < 0x80) return c >= 'A' && c <= 'Z' ? c + 32 : c;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
    if (c == 0x130) return 'i';
    if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177) || (c >= 0x218 && c <= 0x21B)) return c | 1;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return c & 1 ? c + 1 : c;
    if (c == 0x178) return 0xFF;
    if (c >= 0x391 && c <= 0x3A9) return c + 32;
    if (c == 0x386) return 0x3AC;
    if (c >= 0x388 && c <= 0x38A) return c + 37;
    if (c == 0x38C) return 0x3CC;
    if (c == 0x38E || c == 0x38F) return c + 63;
    if (c >= 0x400 && c <= 0x40F) return c + 80;
    if (c >= 0x410 && c <= 0x42F) return c + 32;
    if (c >= 0x460 && c <= 0x481) return c | 1;
    if (c >= 0x48A && c <= 0x4BF) return c | 1;
    if (c >= 0x531 && c <= 0x556) return c + 48;
    return c;
}

int hy_points(const unsigned *cp, int n, unsigned char *brk) {
    const Set *s = g_cur_set;
    memset(brk, 0, (size_t)n);
    if (!s || n < HY_MINWORD || n > HY_MAXWORD) return 0;
    uint32_t w[HY_MAXWORD + 2];
    unsigned char lev[HY_MAXWORD + 3];
    int caps = 0;
    for (int i = 0; i < n; i++) {
        unsigned l = lower(cp[i]);
        if (l != cp[i]) caps++;
        w[i + 1] = l;
    }
    if (caps > 1) return 0;
    w[0] = w[n + 1] = '.';
    int m = n + 2, any = 0;
    memset(lev, 0, sizeof lev);
    for (int a = 0; a < m; a++) {
        uint32_t h = 2166136261u;
        for (int b = a; b < m && b - a < s->maxlen; b++) {
            h = hash_step(h, w[b]);
            int len = b - a + 1;
            for (uint32_t at = h & s->mask; s->tab[at].used; at = (at + 1) & s->mask) {
                const Ent *e = &s->tab[at];
                if (e->n != len || memcmp(&s->keys[e->key], &w[a], sizeof(uint32_t) * (size_t)len)) continue;
                const unsigned char *lv = &s->levs[e->lev];
                for (int k = 0; k <= len; k++) if (lv[k] > lev[a + k]) lev[a + k] = lv[k];
                break;
            }
        }
    }
    /* lev[p] sits between w[p - 1] and w[p]; w[p] is letter p - 1 */
    for (int i = HY_LEFT; i <= n - HY_RIGHT; i++)
        if (lev[i + 1] & 1) { brk[i] = 1; any = 1; }
    return any;
}

/* ---------- which patterns a book needs ---------- */

enum { SCR_NONE, SCR_LATIN, SCR_CYRL, SCR_GREEK, SCR_ARMN, SCR_GEOR };
typedef struct { const char *code; int script; const char *tags; const char *words; } Lang;
/* tags: ISO 639-1 and -2. words: its commonest short words, to tell a mislabelled book. */
static const Lang LANGS[] = {
    { "en-us", SCR_LATIN, "en eng", "the and of to in that was his with for" },
    { "de-1996", SCR_LATIN, "de deu ger", "der die und das nicht ist ein sie mit auf" },
    { "fr", SCR_LATIN, "fr fra fre", "le la les des et une dans que est pour" },
    { "es", SCR_LATIN, "es spa", "el los las del que una por con para como" },
    { "pt", SCR_LATIN, "pt por", "os as dos que uma com para não em um" },
    { "it", SCR_LATIN, "it ita", "il che di della per una con non gli sono" },
    { "nl", SCR_LATIN, "nl nld dut", "de het een van en dat niet zijn met voor" },
    { "sv", SCR_LATIN, "sv swe", "och att det som för inte med han på är" },
    { "da", SCR_LATIN, "da dan", "og det at en af til er ikke med han" },
    { "nb", SCR_LATIN, "nb nob no nor nn nno", "og det som en av til er ikke på jeg" },
    { "fi", SCR_LATIN, "fi fin", "ja on ei että oli se hän mutta niin kun" },
    { "ro", SCR_LATIN, "ro ron rum", "și în de la cu care nu să un pe" },
    { "pl", SCR_LATIN, "pl pol", "się nie na to że jest jak do po ale" },
    { "cs", SCR_LATIN, "cs ces cze", "se je to že na ale jako byl jsem pro" },
    { "sk", SCR_LATIN, "sk slk slo", "sa je to že na ako ale som by aj" },
    { "sl", SCR_LATIN, "sl slv", "je in se na da so ki za ne bi" },
    { "hr", SCR_LATIN, "hr hrv", "je se da na su ali što kao za od" },
    { "sh-latn", SCR_LATIN, "sh bs bos srp-latn", "je se da na su ali što kao za od" },
    { "hu", SCR_LATIN, "hu hun", "az és hogy nem egy ez de volt meg csak" },
    { "lt", SCR_LATIN, "lt lit", "ir kad su iš bet jis tai buvo į yra" },
    { "lv", SCR_LATIN, "lv lav", "un ir kas ar uz bet no tas par viņš" },
    { "et", SCR_LATIN, "et est", "ja on ei see et oli kui aga ta ka" },
    { "tr", SCR_LATIN, "tr tur", "bir ve bu için ile ne gibi çok daha sonra" },
    { "sq", SCR_LATIN, "sq sqi alb", "të në dhe një për me që nga është si" },
    { "is", SCR_LATIN, "is isl ice", "og að í á er það við sem en með" },
    { "ga", SCR_LATIN, "ga gle", "agus an na ar is go ag le sé bhí" },
    { "cy", SCR_LATIN, "cy cym wel", "yn a y ac yr i o ar am ei" },
    { "ca", SCR_LATIN, "ca cat", "el la els les i que amb per una és" },
    { "eu", SCR_LATIN, "eu eus baq", "eta da ez zen bat du baina ere bere zuen" },
    { "gl", SCR_LATIN, "gl glg", "o a os as que unha con para non e" },
    { "oc", SCR_LATIN, "oc oci", "e los las de la que amb per un es" },
    { "la", SCR_LATIN, "la lat", "et in est non ut cum ad sed quod qui" },
    { "eo", SCR_LATIN, "eo epo", "la kaj de en al estas mi ne por kiu" },
    { "rm", SCR_LATIN, "rm roh", "e il la da en che per ina ha cun" },
    { "af", SCR_LATIN, "af afr", "die en van het nie dat is om vir te" },
    { "ru", SCR_CYRL, "ru rus", "и в не на что он я с как это" },
    { "uk", SCR_CYRL, "uk ukr", "і в не на що він та до як це" },
    { "bg", SCR_CYRL, "bg bul", "и на да се в е че за не от" },
    { "sr-cyrl", SCR_CYRL, "sr srp", "и у да је на се не за од као" },
    { "mk", SCR_CYRL, "mk mkd mac", "и на да се во не ќе од што со" },
    { "be", SCR_CYRL, "be bel", "і ў не на што з як гэта а ён" },
    { "el-monoton", SCR_GREEK, "el ell gre", "και το η να του της την με σε από" },
    { "hy", SCR_ARMN, "hy hye arm", "և է որ իր էր այդ մի նա են ու" },
    { "ka", SCR_GEOR, "ka kat geo", "და რომ არ ის იყო ეს მე თუ კი მას" },
};
#define NLANGS ((int)(sizeof LANGS / sizeof *LANGS))

static int tag_in(const char *tags, const char *tag) {
    size_t n = strlen(tag);
    for (const char *p = tags; *p; ) {
        const char *e = strchr(p, ' ');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == n && !strncasecmp(p, tag, n)) return 1;
        p += l + (e ? 1 : 0);
    }
    return 0;
}

static int is_in_words(const char *words, const char *w, size_t n) {
    for (const char *p = words; *p; ) {
        const char *e = strchr(p, ' ');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == n && !memcmp(p, w, n)) return 1;
        p += l + (e ? 1 : 0);
    }
    return 0;
}

const char *hy_choose(const char *tag, const char *text, size_t n) {
    /* a sample from a third of the way in, past any front matter in another language */
    size_t from = n / 3, len = n - from > 150000 ? 150000 : n - from;
    while (from < n && ((unsigned char)text[from] & 0xC0) == 0x80) from++, len = len ? len - 1 : 0;
    const char *t = text + from;
    long count[6] = { 0 }, other = 0, score[NLANGS], total = 0;
    memset(score, 0, sizeof score);
    char word[24]; int wl = 0;
    for (int i = 0; (size_t)i <= len; ) {
        unsigned cp = 0; int st = i;
        if ((size_t)i < len) { cp = sh_next(t, (int)len, &i); if (!cp) { i = st + 1; continue; } } else i++;
        int letter = cp && sh_is_letter(cp);
        if (letter) {
            int sc = cp < 0x250 ? SCR_LATIN : cp >= 0x400 && cp < 0x530 ? SCR_CYRL : cp >= 0x370 && cp < 0x400 ? SCR_GREEK :
                     cp >= 0x530 && cp < 0x590 ? SCR_ARMN : cp >= 0x10A0 && cp < 0x1100 ? SCR_GEOR : SCR_NONE;
            if (sc) count[sc]++; else other++;
            unsigned l = lower(cp);
            if (wl + 4 < (int)sizeof word) {
                if (l < 0x80) word[wl++] = (char)l;
                else if (l < 0x800) { word[wl++] = (char)(0xC0 | l >> 6); word[wl++] = (char)(0x80 | (l & 63)); }
                else { word[wl++] = (char)(0xE0 | l >> 12); word[wl++] = (char)(0x80 | ((l >> 6) & 63)); word[wl++] = (char)(0x80 | (l & 63)); }
            } else wl = sizeof word;
        } else {
            if (wl > 0 && wl < (int)sizeof word) {
                total++;
                for (int k = 0; k < NLANGS; k++) if (is_in_words(LANGS[k].words, word, (size_t)wl)) score[k]++;
            }
            wl = 0;
        }
    }
    int dom = SCR_NONE; long most = other;
    for (int s = 1; s < 6; s++) if (count[s] > most) { most = count[s]; dom = s; }
    if (dom == SCR_NONE) return "";

    int best = -1, second = -1;
    for (int k = 0; k < NLANGS; k++) {
        if (LANGS[k].script != dom) continue;
        if (best < 0 || score[k] > score[best]) { second = best; best = k; }
        else if (second < 0 || score[k] > score[second]) second = k;
    }
    int sure = best >= 0 && total > 20 && score[best] * 100 >= total * 8 && (second < 0 || score[best] * 10 >= score[second] * 12);

    /* the tag, unless it's in the wrong script or the words plainly say otherwise */
    char lang[16]; int li = 0;
    int british = 0;
    if (tag) {
        while (tag[li] && tag[li] != '-' && tag[li] != '_' && li < 15) { lang[li] = tag[li]; li++; }
        british = tag[li] && (!strcasecmp(tag + li + 1, "gb") || !strcasecmp(tag + li + 1, "uk"));
    }
    lang[li] = 0;
    int tagged = -1;
    for (int k = 0; li && k < NLANGS; k++) if (LANGS[k].script == dom && tag_in(LANGS[k].tags, lang)) { tagged = k; break; }
    if (tagged < 0 && li && dom == SCR_LATIN && (!strcasecmp(lang, "sr") || !strcasecmp(lang, "srp"))) tagged = -2;
    if (tagged == -2) return "sh-latn";
    if (tagged >= 0 && !(sure && best != tagged && score[best] > score[tagged] * 3)) {
        if (!strcmp(LANGS[tagged].code, "en-us") && british) return "en-gb";
        return LANGS[tagged].code;
    }
    if (li && tagged < 0 && !sure) return "";       /* says a language we have no patterns for */
    /* a language tag with no patterns, like Maltese, stays unhyphenated unless the text is sure otherwise */
    return sure ? LANGS[best].code : "";
}
