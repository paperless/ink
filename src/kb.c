/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "kb.h"
#include "script.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *rows[3], *upper[3], *label;
} KbPage;
typedef struct {
    const char *name, *en;
    int ime, region, rtl, urdu;
    const char *top;
    int npages;
    KbPage pages[8];
} KbDef;


#include "kb_tables.h"

#define NKB ((int)(sizeof KB_DEFS / sizeof *KB_DEFS))
int kb_at(int pos) { return pos >= 0 && pos < NKB ? KB_ORDER[pos] : 0; }
static const KbDef *def(int kb) { return &KB_DEFS[kb >= 0 && kb < NKB ? kb : 0]; }

int kb_count(void) { return NKB; }
const char *kb_name(int kb) { return def(kb)->name; }
const char *kb_en(int kb) { return def(kb)->en; }
int kb_rtl(int kb) { return def(kb)->rtl; }
int kb_urdu(int kb) { return def(kb)->urdu; }
int kb_region(int kb) { return def(kb)->region; }
int kb_ime(int kb) { return def(kb)->ime; }
int kb_pages(int kb) { return def(kb)->npages; }

static const KbPage *page_of(int kb, int page) {
    const KbDef *d = def(kb);
    return &d->pages[page >= 0 && page < d->npages ? page : 0];
}

int kb_has_shift(int kb, int page) { return page_of(kb, page)->upper[0] != 0; }
int kb_has_accents(int kb) { return def(kb)->npages > 3; }

int kb_next_accent(int kb, int page) {
    int n = def(kb)->npages;
    if (n <= 3) return page;
    return page >= 3 && page + 1 < n ? page + 1 : 3;
}

const char *kb_accent_label(int kb, int page) {
    return page_of(kb, kb_next_accent(kb, page))->label;
}

int kb_row(int kb, int page, int shift, int row, const char *keys[KB_MAX_ROW]) {
    static char store[4][400];
    const KbPage *p = page_of(kb, page);
    const char *src = row < 0 ? def(kb)->top : shift && p->upper[0] ? p->upper[row] : p->rows[row];
    if (!src || !*src) return 0;
    char *b = store[row < 0 ? 3 : row];
    snprintf(b, sizeof store[0], "%s", src);
    int n = 0;
    for (char *t = strtok(b, " "); t && n < KB_MAX_ROW; t = strtok(0, " ")) keys[n++] = t;
    return n;
}

const char *kb_label(const char *key) {
    if (!strcmp(key, "\xE2\x80\x8C")) return "ZWNJ";
    if (!strcmp(key, "\xE2\x80\x8D")) return "ZWJ";
    /* A mark alone is nearly invisible, so it shows on a letter of its own script. Indian fonts
     * put a dotted circle under theirs. */
    int i = 0;
    unsigned cp = sh_next(key, (int)strlen(key), &i);
    if (sh_is_mark(cp) && !(cp >= 0x900 && cp <= 0xDFF)) {
        static char b[2][48];
        static int w;
        w = !w;
        const char *on = cp >= 0x591 && cp <= 0x5C7 ? "\xD7\x90" : cp >= 0x610 && cp <= 0x6FF ? "\xD8\xA8" : "a";
        snprintf(b[w], sizeof b[w], "%s%s", on, key);
        return b[w];
    }
    return key;
}

/* ---------- the buffer ---------- */

static void append(char *buf, size_t n, const char *s) {
    size_t l = strlen(buf), a = strlen(s);
    if (l + a + 1 > n) return;          /* never half a character */
    memcpy(buf + l, s, a + 1);
}

static void put_cp(char *o, unsigned u) {
    if (u < 0x80) { o[0] = (char)u; o[1] = 0; }
    else if (u < 0x800) { o[0] = (char)(0xC0 | u >> 6); o[1] = (char)(0x80 | (u & 63)); o[2] = 0; }
    else if (u < 0x10000) { o[0] = (char)(0xE0 | u >> 12); o[1] = (char)(0x80 | (u >> 6 & 63)); o[2] = (char)(0x80 | (u & 63)); o[3] = 0; }
    else { o[0] = (char)(0xF0 | u >> 18); o[1] = (char)(0x80 | (u >> 12 & 63)); o[2] = (char)(0x80 | (u >> 6 & 63)); o[3] = (char)(0x80 | (u & 63)); o[4] = 0; }
}

/* ---------- composing ---------- */

static int  g_ime;                  /* what's composing belongs to this input method */
static char g_raw[96];              /* letters for pinyin and romaji */
static int  g_rawn;
static unsigned g_jamo[16];         /* Hangul: what was typed, so backspace undoes one key */
static int  g_njamo;
static char g_pre[300];             /* what the screen shows */

#define CAND_MAX 64
static struct { char text[64]; int use; } g_cands[CAND_MAX];  /* use: how much of what's composing it takes */
static int g_ncand;

static unsigned char *g_dict;
static size_t g_dictn;
static int g_dict_ime;

/* ---- Hangul ---- */

static const unsigned short CHO[19] = { 0x3131,0x3132,0x3134,0x3137,0x3138,0x3139,0x3141,0x3142,0x3143,0x3145,0x3146,0x3147,0x3148,0x3149,0x314A,0x314B,0x314C,0x314D,0x314E };
static const unsigned short JONG[28] = { 0,0x3131,0x3132,0x3133,0x3134,0x3135,0x3136,0x3137,0x3139,0x313A,0x313B,0x313C,0x313D,0x313E,0x313F,0x3140,0x3141,0x3142,0x3144,0x3145,0x3146,0x3147,0x3148,0x314A,0x314B,0x314C,0x314D,0x314E };
/* vowels run 0x314F.. in the same order as the syllable block */
static int is_vowel(unsigned j) { return j >= 0x314F && j <= 0x3163; }
static int cho_of(unsigned j) { for (int i = 0; i < 19; i++) if (CHO[i] == j) return i; return -1; }
static int jong_of(unsigned j) { for (int i = 1; i < 28; i++) if (JONG[i] == j) return i; return -1; }
static unsigned vowel_pair(unsigned a, unsigned b) {
    static const unsigned short P[][3] = { {0x3157,0x314F,0x3158},{0x3157,0x3150,0x3159},{0x3157,0x3163,0x315A},
        {0x315C,0x3153,0x315D},{0x315C,0x3154,0x315E},{0x315C,0x3163,0x315F},{0x3161,0x3163,0x3162} };
    for (unsigned i = 0; i < sizeof P / sizeof *P; i++) if (P[i][0] == a && P[i][1] == b) return P[i][2];
    return 0;
}
static unsigned final_pair(unsigned a, unsigned b) {
    static const unsigned short P[][3] = { {0x3131,0x3145,0x3133},{0x3134,0x3148,0x3135},{0x3134,0x314E,0x3136},
        {0x3139,0x3131,0x313A},{0x3139,0x3141,0x313B},{0x3139,0x3142,0x313C},{0x3139,0x3145,0x313D},
        {0x3139,0x314C,0x313E},{0x3139,0x314D,0x313F},{0x3139,0x314E,0x3140},{0x3142,0x3145,0x3144} };
    for (unsigned i = 0; i < sizeof P / sizeof *P; i++) if (P[i][0] == a && P[i][1] == b) return P[i][2];
    return 0;
}

/* One syllable from the front of jamo[], as many keys as belong to it. */
static unsigned hangul_syllable(const unsigned *j, int n, int *used) {
    int i = 0;
    if (is_vowel(j[0])) {
        unsigned v = j[0];
        i = 1;
        if (n > 1 && vowel_pair(v, j[1])) { v = vowel_pair(v, j[1]); i = 2; }
        *used = i;
        return v;
    }
    int c = cho_of(j[0]);
    if (c < 0 || n < 2 || !is_vowel(j[1])) { *used = 1; return j[0]; }
    unsigned v = j[1];
    i = 2;
    if (i < n && vowel_pair(v, j[i])) v = vowel_pair(v, j[i++]);
    int jong = 0;
    /* a consonant before a vowel starts the next syllable */
    if (i < n && !is_vowel(j[i]) && jong_of(j[i]) > 0 && !(i + 1 < n && is_vowel(j[i + 1]))) {
        jong = jong_of(j[i]);
        unsigned first = j[i++];
        if (i < n && !is_vowel(j[i]) && final_pair(first, j[i]) && !(i + 1 < n && is_vowel(j[i + 1]))) {
            jong = jong_of(final_pair(first, j[i]));
            i++;
        }
    }
    *used = i;
    return 0xAC00 + (unsigned)c * 588 + (v - 0x314F) * 28 + (unsigned)jong;
}

/* Finished syllables go to the buffer; the last stays composing. */
static void hangul_settle(char *buf, size_t n) {
    char o[8];
    g_pre[0] = 0;
    while (g_njamo > 0) {
        int used = 0;
        unsigned s = hangul_syllable(g_jamo, g_njamo, &used);
        put_cp(o, s);
        if (used >= g_njamo) { snprintf(g_pre, sizeof g_pre, "%s", o); return; }
        if (buf) append(buf, n, o);
        memmove(g_jamo, g_jamo + used, sizeof(unsigned) * (size_t)(g_njamo - used));
        g_njamo -= used;
    }
}

/* ---- word lists ---- */

static void dict_load(int ime) {
    if (g_dict && g_dict_ime == ime) return;
    free(g_dict);
    g_dict = 0; g_dictn = 0;
    g_dict_ime = ime;
    const char *f = ime == KB_IME_PINYIN ? "ime-zh.txt" : ime == KB_IME_PINYIN_T ? "ime-zht.txt" : "ime-ja.txt";
    g_dict = sh_read_data(f, &g_dictn);
    if (!g_dict) fprintf(stderr, "kb: no word list %s\n", f);
}

/* The candidates for exactly this key. Sorted file: binary search over byte positions. */
static const char *dict_find(const char *key, int klen, int *len) {
    size_t lo = 0, hi = g_dictn;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2, a = mid;
        while (a > lo && g_dict[a - 1] != '\n') a--;
        size_t t = a;
        while (t < g_dictn && g_dict[t] != '\t' && g_dict[t] != '\n') t++;
        size_t e = t;
        while (e < g_dictn && g_dict[e] != '\n') e++;
        int ln = (int)(t - a), m = ln < klen ? ln : klen;
        int c = memcmp(g_dict + a, key, (size_t)m);
        if (!c) c = ln - klen;
        if (!c) { *len = (int)(e - t - 1); return (const char *)g_dict + t + 1; }
        if (c < 0) lo = e + 1; else hi = a;
    }
    return 0;
}

static void cand_add(const char *t, int len, int use) {
    if (g_ncand >= CAND_MAX || len <= 0 || len >= (int)sizeof g_cands[0].text) return;
    for (int i = 0; i < g_ncand; i++)
        if ((int)strlen(g_cands[i].text) == len && !memcmp(g_cands[i].text, t, (size_t)len)) return;
    memcpy(g_cands[g_ncand].text, t, (size_t)len);
    g_cands[g_ncand].text[len] = 0;
    g_cands[g_ncand++].use = use;
}

static void cands_from(const char *key, int klen, int use) {
    int n = 0;
    const char *c = dict_find(key, klen, &n);
    if (!c) return;
    for (int i = 0; i < n; ) {
        int e = i;
        while (e < n && c[e] != ' ') e++;
        cand_add(c + i, e - i, use);
        i = e + 1;
    }
}

/* ---- romaji ---- */

#define NROMAJI ((int)(sizeof ROMAJI / sizeof *ROMAJI))
static int g_kana_end[96];          /* for each kana character, how many raw letters it took */
static char g_kana[300];
static int g_nkana, g_kana_done;    /* g_kana_done: raw letters that became kana */

static void romaji_convert(void) {
    int i = 0;
    g_kana[0] = 0; g_nkana = 0;
    while (i < g_rawn) {
        const char *k = 0;
        int use = 0;
        for (int l = 4; l >= 1 && !k; l--) {
            if (i + l > g_rawn) continue;
            for (int r = 0; r < NROMAJI; r++)
                if ((int)strlen(ROMAJI[r].r) == l && !strncmp(ROMAJI[r].r, g_raw + i, (size_t)l)) { k = ROMAJI[r].k; use = l; break; }
        }
        char c = g_raw[i], nx = i + 1 < g_rawn ? g_raw[i + 1] : 0;
        if (!k && c == nx && c != 'n' && strchr("bcdfghjkmpqrstvwyz", c)) { k = "\xE3\x81\xA3"; use = 1; }   /* small tsu */
        if (!k && c == 'n' && nx && !strchr("aiueoy'", nx)) { k = "\xE3\x82\x93"; use = 1; }                   /* ん */
        if (!k) break;                  /* letters still being typed */
        i += use;
        strncat(g_kana, k, sizeof g_kana - strlen(g_kana) - 1);
        /* a table entry can be two kana; both end where it ends */
        for (int b = 0; k[b]; b++)
            if (((unsigned char)k[b] & 0xC0) != 0x80 && g_nkana < 96) g_kana_end[g_nkana++] = i;
    }
    g_kana_done = i;
}

static void katakana_of(const char *h, char *o, size_t n) {
    size_t w = 0;
    for (int i = 0; h[i] && w + 4 < n; ) {
        unsigned cp = sh_next(h, (int)strlen(h), &i);
        if (cp >= 0x3041 && cp <= 0x3096) cp += 0x60;
        put_cp(o + w, cp);
        w += strlen(o + w);
    }
    o[w] = 0;
}

/* Everything the screen shows, from what's been typed. */
static void refresh(void) {
    g_ncand = 0;
    g_pre[0] = 0;
    if (g_ime == KB_IME_PINYIN || g_ime == KB_IME_PINYIN_T) {
        g_raw[g_rawn] = 0;
        snprintf(g_pre, sizeof g_pre, "%s", g_raw);
        if (!g_rawn) return;
        dict_load(g_ime);
        if (!g_dict) return;
        for (int l = g_rawn; l >= 1; l--) cands_from(g_raw, l, l);
    } else if (g_ime == KB_IME_ROMAJI) {
        g_raw[g_rawn] = 0;
        romaji_convert();
        snprintf(g_pre, sizeof g_pre, "%s%s", g_kana, g_raw + g_kana_done);
        if (!g_nkana) return;
        dict_load(g_ime);
        /* the longest stretch of kana that is a word, then shorter ones */
        int offs[97], ko = 0, kl = (int)strlen(g_kana);
        for (int i = 0; i <= kl; i++)
            if (i == kl || ((unsigned char)g_kana[i] & 0xC0) != 0x80) { if (ko < 97) offs[ko++] = i; }
        if (g_dict)
            for (int c = g_nkana; c >= 1; c--) cands_from(g_kana, offs[c], g_kana_end[c - 1]);
        /* the kana themselves, always */
        cand_add(g_kana, kl, g_kana_done);
        char kata[300];
        katakana_of(g_kana, kata, sizeof kata);
        cand_add(kata, (int)strlen(kata), g_kana_done);
    }
}

void kb_reset(void) {
    g_rawn = 0; g_raw[0] = 0; g_njamo = 0; g_pre[0] = 0; g_ncand = 0; g_ime = KB_IME_NONE;
    free(g_dict); g_dict = 0; g_dictn = 0;
}

void kb_commit(char *buf, size_t n) {
    if (g_pre[0]) append(buf, n, g_pre);
    g_rawn = 0; g_raw[0] = 0; g_njamo = 0; g_pre[0] = 0; g_ncand = 0;
}

const char *kb_preedit(void) { return g_pre; }
int kb_cand_count(void) { return g_ncand; }
const char *kb_cand(int i) { return i >= 0 && i < g_ncand ? g_cands[i].text : ""; }

void kb_pick(int i, char *buf, size_t n) {
    if (i < 0 || i >= g_ncand) return;
    append(buf, n, g_cands[i].text);
    int use = g_cands[i].use;
    memmove(g_raw, g_raw + use, (size_t)(g_rawn - use) + 1);
    g_rawn -= use;
    refresh();
}

void kb_type(int kb, const char *key, char *buf, size_t n) {
    int ime = kb_ime(kb);
    if (ime != g_ime) { kb_commit(buf, n); g_ime = ime; }
    unsigned char c0 = (unsigned char)key[0];
    if (ime == KB_IME_HANGUL) {
        int i = 0;
        unsigned cp = sh_next(key, (int)strlen(key), &i);
        if (cp >= 0x3131 && cp <= 0x3163 && !key[i]) {
            if (g_njamo == (int)(sizeof g_jamo / sizeof *g_jamo)) kb_commit(buf, n);
            g_jamo[g_njamo++] = cp;
            hangul_settle(buf, n);
            return;
        }
    } else if ((ime == KB_IME_PINYIN || ime == KB_IME_PINYIN_T || ime == KB_IME_ROMAJI) && g_rawn < (int)sizeof g_raw - 1) {
        int letter = c0 >= 'a' && c0 <= 'z' && !key[1];
        /* the long vowel mark belongs to the word being typed */
        int dash = ime == KB_IME_ROMAJI && g_rawn && (!strcmp(key, "-") || !strcmp(key, "\xE3\x83\xBC"));
        if (letter || dash) {
            g_raw[g_rawn++] = dash ? '-' : (char)c0;
            refresh();
            return;
        }
    }
    /* punctuation or a capital ends the word */
    if (g_ncand && (ime == KB_IME_PINYIN || ime == KB_IME_PINYIN_T)) while (g_ncand) kb_pick(0, buf, n);
    kb_commit(buf, n);
    append(buf, n, key);
}

void kb_space(int kb, char *buf, size_t n) {
    int ime = kb_ime(kb);
    if (g_pre[0] && ime == g_ime) {
        if (g_ncand) kb_pick(0, buf, n);
        else kb_commit(buf, n);
        return;
    }
    append(buf, n, " ");
}

void kb_backspace(char *buf) {
    if (g_njamo) {
        g_njamo--;
        hangul_settle(0, 0);
        return;
    }
    if (g_rawn) {
        g_raw[--g_rawn] = 0;
        refresh();
        return;
    }
    size_t l = strlen(buf);
    while (l && ((unsigned char)buf[l - 1] & 0xC0) == 0x80) buf[--l] = 0;
    if (l) buf[l - 1] = 0;
}
