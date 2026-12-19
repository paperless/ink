/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "script.h"
#include "font_translate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "stb_truetype.h"
#include <hb.h>
#include <SheenBidi/SheenBidi.h>

/* ---------- characters ---------- */

unsigned sh_cp1252_cp(unsigned char c) {
    static const unsigned short hi[32] = {
        0x20AC,0,0x201A,0x0192,0x201E,0x2026,0x2020,0x2021,0x02C6,0x2030,0x0160,0x2039,0x0152,0,0x017D,0,
        0,0x2018,0x2019,0x201C,0x201D,0x2022,0x2013,0x2014,0x02DC,0x2122,0x0161,0x203A,0x0153,0,0x017E,0x0178 };
    return c >= 0x80 && c < 0xA0 ? hi[c - 0x80] : c;
}

unsigned char sh_atlas_byte(unsigned cp) {
    if (cp >= 32 && cp < 0x7F) return (unsigned char)cp;
    if (cp >= 0xA0 && cp <= 0xFF) return (unsigned char)cp;
    if (cp < 0x100 || cp > 0x2122) return 0;
    for (int b = 0x80; b < 0xA0; b++) if (sh_cp1252_cp((unsigned char)b) == cp) return (unsigned char)b;
    return 0;
}

/* 0 when t[i] doesn't start a valid sequence; -1 when the string ends inside one */
static int seq_len(const unsigned char *t, int n, int i, unsigned *cp) {
    unsigned c = t[i];
    int k = c >= 0xF0 && c <= 0xF4 ? 3 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xC2 && c < 0xE0 ? 1 : 0;
    if (!k) return 0;
    unsigned v = c & (0x3F >> k);
    for (int j = 1; j <= k; j++) {
        if (i + j >= n || !t[i + j]) return -1;
        if ((t[i + j] & 0xC0) != 0x80) return 0;
        v = v << 6 | (t[i + j] & 0x3F);
    }
    if ((k == 2 && v < 0x800) || (k == 3 && (v < 0x10000 || v > 0x10FFFF)) || (v >= 0xD800 && v < 0xE000)) return 0;
    *cp = v;
    return k + 1;
}

int sh_seq_len(const char *s, int n, int i) {
    unsigned cp;
    int l = seq_len((const unsigned char *)s, n, i, &cp);
    return l > 0 ? l : 0;
}

unsigned sh_next(const char *s, int n, int *i) {
    const unsigned char *t = (const unsigned char *)s;
    unsigned c = t[*i], cp = 0;
    if (c < 0x80) { (*i)++; return c; }
    int l = seq_len(t, n, *i, &cp);
    if (l > 0) { *i += l; return cp; }
    /* a lone lead byte at the very end is CP1252 text ("caf\xE9"); sh_shape trims one from cut-off UTF-8 */
    if (l < 0 && *i + 1 < n && t[*i + 1]) { *i = n; return 0; }
    (*i)++;
    return sh_cp1252_cp((unsigned char)c);
}

int sh_has_multibyte(const char *s, int n) {
    const unsigned char *t = (const unsigned char *)s;
    unsigned cp;
    for (int i = 0; i < n && t[i]; i++)
        if (t[i] >= 0x80 && seq_len(t, n, i, &cp) > 0) return 1;
    return 0;
}

static hb_unicode_funcs_t *ucd(void) { return hb_unicode_funcs_get_default(); }

int sh_is_letter(unsigned cp) {
    switch (hb_unicode_general_category(ucd(), cp)) {
    case HB_UNICODE_GENERAL_CATEGORY_LOWERCASE_LETTER: case HB_UNICODE_GENERAL_CATEGORY_UPPERCASE_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_TITLECASE_LETTER: case HB_UNICODE_GENERAL_CATEGORY_OTHER_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_MODIFIER_LETTER:
        return 1;
    default: return 0;
    }
}

int sh_is_mark(unsigned cp) {
    if (cp < 0x300) return 0;
    hb_unicode_general_category_t g = hb_unicode_general_category(ucd(), cp);
    return g == HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK || g == HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK ||
           g == HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK;
}

int sh_is_word(unsigned cp) {
    if (cp < 0x80) return (cp >= '0' && cp <= '9') || (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z');
    if (cp == 0x200C || cp == 0x200D) return 1;
    switch (hb_unicode_general_category(ucd(), cp)) {
    case HB_UNICODE_GENERAL_CATEGORY_LOWERCASE_LETTER: case HB_UNICODE_GENERAL_CATEGORY_UPPERCASE_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_TITLECASE_LETTER: case HB_UNICODE_GENERAL_CATEGORY_MODIFIER_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_OTHER_LETTER: case HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK:
    case HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK: case HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK:
    case HB_UNICODE_GENERAL_CATEGORY_DECIMAL_NUMBER:
        return 1;
    default:
        return 0;
    }
}

int sh_is_ideograph(unsigned cp) {
    return (cp >= 0x3040 && cp <= 0x30FF) || (cp >= 0x3400 && cp <= 0x9FFF) || (cp >= 0xF900 && cp <= 0xFAFF) ||
           (cp >= 0x20000 && cp <= 0x3FFFF) || (cp >= 0x31F0 && cp <= 0x31FF) || (cp >= 0x3100 && cp <= 0x312F);
}

int sh_is_rtl_cp(unsigned cp) {
    return (cp >= 0x590 && cp <= 0x8FF) || (cp >= 0xFB1D && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFF) ||
           (cp >= 0x10800 && cp <= 0x10FFF) || (cp >= 0x1E800 && cp <= 0x1EFFF) ||
           cp == 0x200F || cp == 0x202B || cp == 0x202E || cp == 0x2067;
}

static int script_complex(hb_script_t s) {
    switch (s) {
    case HB_SCRIPT_ARABIC: case HB_SCRIPT_HEBREW: case HB_SCRIPT_SYRIAC: case HB_SCRIPT_DEVANAGARI:
    case HB_SCRIPT_BENGALI: case HB_SCRIPT_GURMUKHI: case HB_SCRIPT_GUJARATI: case HB_SCRIPT_ORIYA:
    case HB_SCRIPT_TAMIL: case HB_SCRIPT_TELUGU: case HB_SCRIPT_KANNADA: case HB_SCRIPT_MALAYALAM:
    case HB_SCRIPT_SINHALA: case HB_SCRIPT_THAI: case HB_SCRIPT_LAO: case HB_SCRIPT_TIBETAN:
    case HB_SCRIPT_MYANMAR: case HB_SCRIPT_KHMER:
        return 1;
    default:
        return 0;
    }
}

int sh_is_complex(unsigned cp) {
    if (cp < 0x300) return 0;
    if (cp >= 0x1100 && cp <= 0x11FF) return 1;     /* conjoining Hangul */
    return sh_is_mark(cp) || script_complex(hb_unicode_script(ucd(), cp));
}

int sh_is_ignorable(unsigned cp) {
    return cp < 32 || cp == 0xAD || cp == 0x34F || cp == 0x61C || (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x202A && cp <= 0x202E) ||
           (cp >= 0x2060 && cp <= 0x206F) || (cp >= 0xFE00 && cp <= 0xFE0F) || cp == 0xFEFF ||
           (cp >= 0xE0100 && cp <= 0xE01EF);
}

unsigned sh_fold(unsigned cp) {
    if (cp == '\n' || cp == '\t' || cp == 0xA0) return ' ';
    if (cp >= 'A' && cp <= 'Z') return cp + 32;
    if (cp < 0x80) return cp;
    if (sh_is_mark(cp) || sh_is_ignorable(cp)) return 0;
    if (cp == 0x2018 || cp == 0x2019) return '\'';
    if (cp == 0x201C || cp == 0x201D) return '"';
    if (cp == 0x2013 || cp == 0x2014) return '-';
    /* The same letter is stored differently across Arabic, Persian and Urdu books, and a reader types
     * one form and means them all. */
    if (cp >= 0x622 && cp <= 0x6FF) {
        switch (cp) {
        case 0x622: case 0x623: case 0x625: case 0x671: return 0x627;   /* alef */
        case 0x624: return 0x648;                                       /* waw */
        case 0x626: case 0x649: case 0x64A: case 0x6CC: case 0x6D0: return 0x6CC;       /* yeh */
        case 0x643: case 0x6A9: case 0x6AA: return 0x6A9;               /* kaf */
        case 0x629: case 0x647: case 0x6C0: case 0x6C1: case 0x6C2: case 0x6C3: case 0x6D5: return 0x6C1;       /* heh */
        case 0x6D3: return 0x6D2;                                       /* barree yeh */
        default: break;
        }
        if (cp >= 0x660 && cp <= 0x669) return cp - 0x660 + '0';
        if (cp >= 0x6F0 && cp <= 0x6F9) return cp - 0x6F0 + '0';
    }
    if (cp >= 0x391 && cp <= 0x3A9) cp += 32;
    else if (cp == 0x3C2) cp = 0x3C3;           /* final sigma */
    else if (cp == 0x386 || cp == 0x3AC) return 0x3B1;
    else if (cp == 0x388 || cp == 0x3AD) return 0x3B5;
    else if (cp == 0x389 || cp == 0x3AE) return 0x3B7;
    else if (cp == 0x38A || cp == 0x3AF || cp == 0x3CA || cp == 0x390) return 0x3B9;
    else if (cp == 0x38C || cp == 0x3CC) return 0x3BF;
    else if (cp == 0x38E || cp == 0x3CD || cp == 0x3CB || cp == 0x3B0) return 0x3C5;
    else if (cp == 0x38F || cp == 0x3CE) return 0x3C9;
    if (cp >= 0x410 && cp <= 0x42F) cp += 32;
    else if (cp >= 0x400 && cp <= 0x40F) cp += 80;
    if (cp == 0x451) return 0x435;              /* yo reads as ye */
    if (cp == 0x439) return 0x438;
    if (cp >= 0x80 && cp < 0x250) {             /* accents, through the same table the atlases fold with */
        unsigned char b = sh_atlas_byte(cp);
        if (!b) {
            int lo = 0, hi = cp_translate_len - 1;
            while (lo <= hi) {
                int m = (lo + hi) / 2;
                if (cp_translate[m].cp == cp) { b = cp_translate[m].byte; break; }
                if (cp_translate[m].cp < cp) lo = m + 1; else hi = m - 1;
            }
        }
        if (b >= 'A' && b <= 'Z') return (unsigned)b + 32;
        if (b >= 'a' && b <= 'z') return b;
        if (b >= 0xC0 || (b >= 0x8A && b <= 0x9F)) {
            static const char lat[] = "aaaaaaaceeeeiiiidnooooo*ouuuuyts";
            if (b == 0xFF) return 'y';
            if (b >= 0xC0) return (unsigned char)lat[(b & 0x1F)];
            if (b == 0x8A || b == 0x9A) return 's';
            if (b == 0x8E || b == 0x9E) return 'z';
            if (b == 0x8C || b == 0x9C) return 'o';
            if (b == 0x9F) return 'y';
        }
    }
    return cp;
}

int sh_first_strong_rtl(const char *t, int n) {
    for (int i = 0; i < n && t[i]; ) {
        unsigned cp = sh_next(t, n, &i);
        if (cp < 32) continue;
        if (sh_is_rtl_cp(cp) && cp != 0xFEFF) return 1;
        if (sh_is_word(cp) && !(cp >= '0' && cp <= '9') && !sh_is_mark(cp)) return 0;
    }
    return 0;
}

/* Kana means Japanese and Hangul means Korean. Chinese is told apart by common characters that only
 * one of its two written forms uses. Han alone defaults to simplified. */
int sh_detect_region(const char *t, size_t n) {
    static const unsigned short SIMP[] = { 0x4EEC,0x8FD9,0x4E2A,0x56FD,0x65F6,0x4E3A,0x6765,0x8BF4,0x5BF9,0x4F1A,0x8FC7,0x53D1,0x7ECF,0x540E,0x957F,0x95E8 };
    static const unsigned short TRAD[] = { 0x5011,0x9019,0x500B,0x570B,0x6642,0x70BA,0x4F86,0x8AAA,0x5C0D,0x6703,0x904E,0x767C,0x7D93,0x5F8C,0x9577,0x9580 };
    long kana = 0, hangul = 0, simp = 0, trad = 0, han = 0;
    if (n > 400000) n = 400000;
    for (int i = 0; (size_t)i < n && t[i]; ) {
        unsigned cp = sh_next(t, (int)n, &i);
        if (cp < 0x3040) continue;
        if (cp <= 0x30FF) kana++;
        else if (cp >= 0xAC00 && cp <= 0xD7AF) hangul++;
        else if (cp >= 0x3400 && cp <= 0x9FFF) {
            han++;
            for (unsigned k = 0; k < sizeof SIMP / sizeof *SIMP; k++) {
                if (cp == SIMP[k]) simp++;
                if (cp == TRAD[k]) trad++;
            }
        }
    }
    if (hangul && hangul * 2 > han) return SH_CJK_KR;
    if (kana && kana * 10 > han) return SH_CJK_JP;
    return trad > simp ? SH_CJK_TC : SH_CJK_SC;
}

/* ---------- fonts ---------- */

enum { F_USER, F_LITERATA, F_NOTOSERIF, F_SANS, F_DEV, F_BEN, F_TAM, F_TEL, F_GUJ, F_GUR, F_KAN, F_MAL, F_ORI,
       F_ARA, F_URD, F_HEB, F_ARM, F_GEO, F_CJK, F_COUNT = F_CJK + 5 };
static const struct { const char *file; int face; } FILES[F_COUNT] = {
    { 0, 0 }, { "Literata-Text.ttf", 0 }, { "NotoSerif-Regular.ttf", 0 }, { "Inter-Medium.ttf", 0 },
    { "NotoSerifDevanagari-Regular.ttf", 0 }, { "NotoSerifBengali-Regular.ttf", 0 }, { "NotoSerifTamil-Regular.ttf", 0 },
    { "NotoSerifTelugu-Regular.ttf", 0 }, { "NotoSerifGujarati-Regular.ttf", 0 }, { "NotoSerifGurmukhi-Regular.ttf", 0 },
    { "NotoSerifKannada-Regular.ttf", 0 }, { "NotoSerifMalayalam-Regular.ttf", 0 }, { "NotoSerifOriya-Regular.ttf", 0 },
    { "NotoNaskhArabic-Regular.ttf", 0 }, { "NotoNastaliqUrdu-Regular.ttf", 0 }, { "NotoSerifHebrew-Regular.ttf", 0 },
    { "NotoSerifArmenian-Regular.ttf", 0 }, { "NotoSerifGeorgian-Regular.ttf", 0 },
    /* one collection, in its own order: JP KR SC TC HK */
    { "NotoSerifCJK-Regular.ttc", 0 }, { "NotoSerifCJK-Regular.ttc", 1 }, { "NotoSerifCJK-Regular.ttc", 2 },
    { "NotoSerifCJK-Regular.ttc", 3 }, { "NotoSerifCJK-Regular.ttc", 4 },
};

typedef struct {
    int tried, ok;
    const unsigned char *data;
    size_t size;
    stbtt_fontinfo info;
    hb_font_t *hb;
    int hb_px;
} Fnt;
static Fnt g_f[F_COUNT];
static int g_region = SH_CJK_SC;
static int g_urdu = 0;              /* Arabic script is set in Nastaliq */
static int g_sans = 0;              /* interface text: Inter for what its atlas lacks, never the reader's own font */

static unsigned char *read_file(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *d = n > 12 ? malloc((size_t)n) : 0;
    if (d && fread(d, 1, (size_t)n, f) != (size_t)n) { free(d); d = 0; }
    fclose(f);
    if (d) *size = (size_t)n;
    return d;
}

/* A file from wherever the fonts are, read into memory. */
unsigned char *sh_read_data(const char *file, size_t *size) {
    const char *env = getenv("INK_SCRIPT_FONTS"), *home = getenv("INK_HOME");
    char dirs[4][300], path[420];
    unsigned char *d = 0;
    snprintf(dirs[0], sizeof dirs[0], "%s", env ? env : "");
    snprintf(dirs[1], sizeof dirs[1], "%s/fonts", home ? home : "/mnt/onboard/.kobo-ng");
    snprintf(dirs[2], sizeof dirs[2], "/mnt/onboard/.kobo-ng/fonts");
    snprintf(dirs[3], sizeof dirs[3], "/usr/local/ink/script-fonts");   /* survives a factory reset */
    for (int k = 0; k < 4 && !d; k++) {
        if (!dirs[k][0]) continue;
        snprintf(path, sizeof path, "%s/%s", dirs[k], file);
        d = read_file(path, size);
    }
    return d;
}

static Fnt *font(int i) {
    Fnt *f = &g_f[i];
    if (f->tried) return f->ok ? f : 0;
    f->tried = 1;
    if (!FILES[i].file) return 0;
    for (int k = F_CJK; k < F_COUNT && i >= F_CJK; k++)
        if (g_f[k].data) { f->data = g_f[k].data; f->size = g_f[k].size; break; }
    if (!f->data) {
        f->data = sh_read_data(FILES[i].file, &f->size);
        if (!f->data) { fprintf(stderr, "script: no font %s\n", FILES[i].file); return 0; }
    }
    int off = stbtt_GetFontOffsetForIndex(f->data, FILES[i].face);
    if (off < 0 || !stbtt_InitFont(&f->info, f->data, off)) { fprintf(stderr, "script: bad font %s\n", FILES[i].file); return 0; }
    f->ok = 1;
    return f;
}

static hb_font_t *hb_of(int i, int px) {
    Fnt *f = font(i);
    if (!f) return 0;
    if (!f->hb) {
        hb_blob_t *b = hb_blob_create((const char *)f->data, (unsigned)f->size, HB_MEMORY_MODE_READONLY, 0, 0);
        hb_face_t *fc = hb_face_create(b, i >= F_CJK ? (unsigned)FILES[i].face : 0);
        f->hb = hb_font_create(fc);
        hb_face_destroy(fc);
        hb_blob_destroy(b);
        f->hb_px = 0;
    }
    if (f->hb_px != px) { hb_font_set_scale(f->hb, px * 64, px * 64); f->hb_px = px; }
    return f->hb;
}

static unsigned gid_of(int i, unsigned cp) {
    Fnt *f = font(i);
    return f ? (unsigned)stbtt_FindGlyphIndex(&f->info, (int)cp) : 0;
}

/* Which font a character uses, kept per character: asking a big font's cmap is slow enough to matter
 * when laying out a whole book. */
#define CP_SLOTS 16384
typedef struct { unsigned cp; short font; unsigned short byte; unsigned gid; } CpSlot;
static CpSlot g_cps[CP_SLOTS];
static unsigned g_word_gen = 1;

static void caches_reset(void) { memset(g_cps, 0, sizeof g_cps); g_word_gen++; }

void sh_set_region(int region) {
    if (region == g_region) return;
    g_region = region;
    caches_reset();
}

static int script_font(hb_script_t s, unsigned cp) {
    if ((cp >= 0x3000 && cp <= 0x30FF) || (cp >= 0xFF00 && cp <= 0xFFEF) || (cp >= 0x3100 && cp <= 0x33FF)) return F_CJK + g_region;
    switch (s) {
    case HB_SCRIPT_DEVANAGARI: return F_DEV;
    case HB_SCRIPT_BENGALI:    return F_BEN;
    case HB_SCRIPT_TAMIL:      return F_TAM;
    case HB_SCRIPT_TELUGU:     return F_TEL;
    case HB_SCRIPT_GUJARATI:   return F_GUJ;
    case HB_SCRIPT_GURMUKHI:   return F_GUR;
    case HB_SCRIPT_KANNADA:    return F_KAN;
    case HB_SCRIPT_MALAYALAM:  return F_MAL;
    case HB_SCRIPT_ORIYA:      return F_ORI;
    case HB_SCRIPT_ARABIC:     return g_urdu ? F_URD : F_ARA;
    case HB_SCRIPT_HEBREW:     return F_HEB;
    case HB_SCRIPT_ARMENIAN:   return F_ARM;
    case HB_SCRIPT_GEORGIAN:   return F_GEO;
    case HB_SCRIPT_HAN: case HB_SCRIPT_HIRAGANA: case HB_SCRIPT_KATAKANA:
    case HB_SCRIPT_HANGUL: case HB_SCRIPT_BOPOMOFO:
        return F_CJK + g_region;
    default: return -1;
    }
}

/* Urdu writes in Nastaliq where Arabic and Persian use Naskh. Letters only Urdu-family languages use
 * tell them apart, from the text itself, like the CJK forms above. Its own name has none of them. */
int sh_detect_urdu(const char *t, size_t n) {
    long arabic = 0, urdu = 0;
    if (n == 8 && !memcmp(t, "\xD8\xA7\xD8\xB1\xD8\xAF\xD9\x88", 8)) return 1;
    if (n > 400000) n = 400000;
    for (int i = 0; (size_t)i < n && t[i]; ) {
        if ((unsigned char)t[i] < 0xD8) { i++; continue; }
        unsigned cp = sh_next(t, (int)n, &i);
        if (cp < 0x620 || cp > 0x6FF) continue;
        arabic++;
        if (cp == 0x679 || cp == 0x688 || cp == 0x691 || cp == 0x6BA || cp == 0x6C1 || cp == 0x6D2) urdu++;
    }
    return urdu * 25 > arabic;
}

void sh_set_sans(int on) { g_sans = on ? 1 : 0; }

void sh_set_urdu(int on) { g_urdu = on && gid_of(F_URD, 0x627) ? 1 : 0; }
int  sh_urdu(void) { return g_urdu; }

/* A byte means: use the atlas, for a character only the folding table knows. */
static const CpSlot *choose(unsigned cp) {
    /* Arabic has two styles, so its answers are kept apart and switching style costs nothing */
    unsigned key = cp | (g_urdu && cp >= 0x600 && cp <= 0x6FF ? 0x80000000u : 0) | (g_sans ? 0x40000000u : 0);
    CpSlot *c = &g_cps[(key * 2654435761u) >> 18];
    if (c->cp == key) return c;
    c->cp = key; c->gid = 0; c->byte = 0; c->font = 0;
    unsigned char b = sh_atlas_byte(cp);
    if (b) { c->font = SH_ATLAS; c->byte = b; return c; }
    int first = script_font(hb_unicode_script(ucd(), cp), cp);
    if (first >= 0 && (c->gid = gid_of(first, cp))) { c->font = (short)first; return c; }
    if (g_sans && (c->gid = gid_of(F_SANS, cp))) { c->font = F_SANS; return c; }
    if (!g_sans && (c->gid = gid_of(F_USER, cp))) { c->font = F_USER; return c; }
    if ((c->gid = gid_of(F_LITERATA, cp))) { c->font = F_LITERATA; return c; }
    if ((c->gid = gid_of(F_NOTOSERIF, cp))) { c->font = F_NOTOSERIF; return c; }
    for (int i = F_DEV; i < F_CJK; i++)         /* punctuation that only one of them has */
        if (g_f[i].ok && (c->gid = gid_of(i, cp))) { c->font = (short)i; return c; }
    int lo = 0, hi = cp_translate_len - 1;      /* no font has it: the old folding table, then a box */
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (cp_translate[m].cp == cp) { if (cp_translate[m].byte) { c->font = SH_ATLAS; c->byte = cp_translate[m].byte; return c; } break; }
        if (cp_translate[m].cp < cp) lo = m + 1; else hi = m - 1;
    }
    c->font = font(F_LITERATA) ? F_LITERATA : font(F_NOTOSERIF) ? F_NOTOSERIF : SH_ATLAS;
    c->gid = 0; c->byte = c->font == SH_ATLAS ? '?' : 0;
    return c;
}

/* The font for a character that must be drawn from an outline, because a mark sits on it. */
static int outline_font(unsigned cp) {
    if (g_sans && gid_of(F_SANS, cp)) return F_SANS;
    if (!g_sans && gid_of(F_USER, cp)) return F_USER;
    if (gid_of(F_LITERATA, cp)) return F_LITERATA;
    if (gid_of(F_NOTOSERIF, cp)) return F_NOTOSERIF;
    return -1;
}

static int outline_adv(int i, unsigned gid, int px) {
    Fnt *f = font(i);
    if (!f) return 0;
    int a = 0;
    stbtt_GetGlyphHMetrics(&f->info, (int)gid, &a, 0);
    return (int)lround(a * stbtt_ScaleForMappingEmToPixels(&f->info, (float)px));
}

/* ---------- runs of one font ---------- */

typedef struct { int a, b, font, complex_; hb_script_t script; } Sub;
static Sub *g_subs; static int g_nsubs, g_capsubs;

static int sub_add(int a, int b, int font_i, int cx, hb_script_t sc) {
    if (g_nsubs == g_capsubs) {
        int c = g_capsubs ? g_capsubs * 2 : 64;
        Sub *n = realloc(g_subs, sizeof(Sub) * (size_t)c);
        if (!n) return 0;
        g_subs = n; g_capsubs = c;
    }
    g_subs[g_nsubs++] = (Sub){ a, b, font_i, cx, sc };
    return 1;
}

/* Punctuation that Chinese and Japanese set wide, in their own font, when it's among their characters. */
static int cjk_punct(unsigned c) {
    return c == 0x2018 || c == 0x2019 || c == 0x201C || c == 0x201D || c == 0x2026 || c == 0x2014 || c == 0xB7;
}

/* Split t[a..b) into pieces with one font and one script. Spaces and ASCII always come from the atlas,
 * and other punctuation stays in a shaped run if its font has it. sh_unit measures by these same rules,
 * or lines would overrun the margin. */
static void itemize(const char *t, int n, int a, int b) {
    int i = a, st = a, cur = -2, cx = 0;
    hb_script_t cur_s = HB_SCRIPT_COMMON;
    g_nsubs = 0;
    while (i < b) {
        int at = i;
        unsigned cp = sh_next(t, b, &i);
        if (!cp) break;
        hb_script_t s = hb_unicode_script(ucd(), cp);
        int common = s == HB_SCRIPT_COMMON || s == HB_SCRIPT_INHERITED;
        int f, c = 0;
        if (cur >= 0 && cx && common && cp >= 0x80 && (sh_is_ignorable(cp) || sh_is_mark(cp) || gid_of(cur, cp))) {
            f = cur;
            s = cur_s;
            c = cx;
        } else {
            f = choose(cp)->font;
            c = script_complex(s) || (cp >= 0x1100 && cp <= 0x11FF) || sh_is_mark(cp);
            /* a letter with a mark on it needs its outline and shaping, not the atlas */
            int j = i;
            unsigned nx = j < b ? sh_next(t, b, &j) : 0;
            if (nx && sh_is_mark(nx)) {
                c = 1;
                if (f == SH_ATLAS) {
                    int o = outline_font(cp);
                    if (o >= 0) f = o; else c = 0;
                }
            } else if (f == SH_ATLAS && cjk_punct(cp) && (cur >= F_CJK || (nx && sh_is_ideograph(nx))) &&
                       gid_of(F_CJK + g_region, cp)) {
                f = F_CJK + g_region;
            }
        }
        if (cur == -2) { cur = f; cur_s = s; cx = c; st = at; continue; }
        if (f != cur || (s != cur_s && !common) || c != cx) {
            sub_add(st, at, cur, cx, cur_s);
            st = at; cur = f; cur_s = s; cx = c;
        }
    }
    if (cur != -2 && st < b) sub_add(st, b, cur, cx, cur_s);
    (void)n;
}

/* ---------- shaping ---------- */

static hb_buffer_t *g_buf;
static ShGlyph *g_gl; static int g_ngl, g_capgl;

static ShGlyph *gl_push(void) {
    if (g_ngl == g_capgl) {
        int c = g_capgl ? g_capgl * 2 : 512;
        ShGlyph *n = realloc(g_gl, sizeof(ShGlyph) * (size_t)c);
        if (!n) return 0;
        g_gl = n; g_capgl = c;
    }
    return &g_gl[g_ngl++];
}

static hb_direction_t shape_buf(const char *t, int n, const Sub *s, int rtl, int px, hb_font_t *hb) {
    if (!g_buf) g_buf = hb_buffer_create();
    hb_buffer_clear_contents(g_buf);
    hb_buffer_add_utf8(g_buf, t, n, (unsigned)s->a, s->b - s->a);
    hb_direction_t d = rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR;
    hb_buffer_set_direction(g_buf, d);
    hb_buffer_set_script(g_buf, s->script == HB_SCRIPT_COMMON ? HB_SCRIPT_LATIN : s->script);
    if (g_urdu && s->script == HB_SCRIPT_ARABIC) hb_buffer_set_language(g_buf, hb_language_from_string("ur", -1));
    hb_shape(hb, g_buf, 0, 0);
    (void)px;
    return d;
}

static int opp_after(const char *t, int n, int cluster) {
    int i = cluster;
    if (i < 0 || i >= n) return 0;
    unsigned cp = sh_next(t, n, &i);
    if (cp == ' ' || cp == 0x3000) return 1;
    if (!sh_is_ideograph(cp)) return 0;
    if (i >= n) return 0;
    unsigned nx = sh_next(t, n, &i);
    return sh_can_break(cp, nx);
}

/* Append one piece in visual order, advancing a 26.6 pen. */
static void emit_sub(const char *t, int n, const Sub *s, int rtl, int px, long *pen) {
    if (s->font >= 0 && (s->complex_ || rtl)) {
        hb_font_t *hb = hb_of(s->font, px);
        if (hb) {
            shape_buf(t, n, s, rtl, px, hb);
            unsigned cnt = 0;
            hb_glyph_info_t *in = hb_buffer_get_glyph_infos(g_buf, &cnt);
            hb_glyph_position_t *po = hb_buffer_get_glyph_positions(g_buf, 0);
            for (unsigned k = 0; k < cnt; k++) {
                ShGlyph *g = gl_push();
                if (!g) return;
                g->font = s->font; g->gid = in[k].codepoint; g->cluster = (int)in[k].cluster;
                g->x = (int)((*pen + po[k].x_offset + 32) >> 6);
                g->y = (po[k].y_offset + 32) >> 6;
                g->adv = po[k].x_advance >> 6;
                *pen += po[k].x_advance;
                g->opp = po[k].x_advance > 0 && opp_after(t, n, g->cluster);
            }
            return;
        }
    }
    /* simple: one character, one glyph */
    int order_start = g_ngl, i = s->a;
    while (i < s->b) {
        int at = i;
        unsigned cp = sh_next(t, s->b, &i);
        if (!cp) break;
        if (sh_is_ignorable(cp)) continue;
        if (rtl) cp = hb_unicode_mirroring(ucd(), cp);
        ShGlyph *g = gl_push();
        if (!g) return;
        const CpSlot *c = s->font >= 0 ? 0 : choose(cp);
        g->cluster = at; g->y = 0; g->opp = opp_after(t, n, at);
        if (c && c->font == SH_ATLAS) {
            g->font = SH_ATLAS; g->gid = c->byte;
            g->adv = ink_atlas_adv((unsigned char)c->byte);
        } else {
            int f = s->font >= 0 ? s->font : c->font;
            unsigned gi = s->font >= 0 ? gid_of(f, cp) : c->gid;
            g->font = f; g->gid = gi;
            g->adv = outline_adv(f, gi, px);
        }
    }
    int m = g_ngl - order_start;
    if (rtl) for (int a = 0; a < m / 2; a++) {
        ShGlyph tmp = g_gl[order_start + a];
        g_gl[order_start + a] = g_gl[order_start + m - 1 - a];
        g_gl[order_start + m - 1 - a] = tmp;
    }
    for (int k = order_start; k < g_ngl; k++) {
        g_gl[k].x = (int)((*pen + 32) >> 6);
        *pen += (long)g_gl[k].adv << 6;
    }
}

static void emit_range(const char *t, int n, int a, int b, int rtl, int px, long *pen) {
    itemize(t, n, a, b);
    int ns = g_nsubs;
    if (!ns) return;
    if (rtl) for (int k = ns - 1; k >= 0; k--) emit_sub(t, n, &g_subs[k], 1, px, pen);
    else for (int k = 0; k < ns; k++) emit_sub(t, n, &g_subs[k], 0, px, pen);
}

int sh_shape(const char *t, int n, int rtl, int px, ShGlyph **out, int *width) {
    long pen = 0;
    g_ngl = 0;
    /* cut off mid-character by a fixed-size buffer */
    if (n > 0 && (unsigned char)t[n - 1] >= 0xC2 && (unsigned char)t[n - 1] <= 0xF4) n--;
    int needs_bidi = rtl;
    for (int i = 0; !needs_bidi && i < n && t[i]; ) {
        if ((unsigned char)t[i] < 0x80) { i++; continue; }
        if (sh_is_rtl_cp(sh_next(t, n, &i))) needs_bidi = 1;
    }
    if (!needs_bidi) {
        emit_range(t, n, 0, n, 0, px, &pen);
    } else {
        SBCodepointSequence seq = { SBStringEncodingUTF8, (void *)t, (SBUInteger)n };
        SBAlgorithmRef al = SBAlgorithmCreate(&seq);
        SBParagraphRef p = al ? SBAlgorithmCreateParagraph(al, 0, (SBUInteger)n, rtl ? 1 : 0) : 0;
        SBLineRef ln = p ? SBParagraphCreateLine(p, 0, (SBUInteger)n) : 0;
        if (ln) {
            SBUInteger cnt = SBLineGetRunCount(ln);
            const SBRun *r = SBLineGetRunsPtr(ln);
            for (SBUInteger k = 0; k < cnt; k++)
                emit_range(t, n, (int)r[k].offset, (int)(r[k].offset + r[k].length), r[k].level & 1, px, &pen);
            SBLineRelease(ln);
        } else {
            emit_range(t, n, 0, n, rtl, px, &pen);
        }
        if (p) SBParagraphRelease(p);
        if (al) SBAlgorithmRelease(al);
    }
    *out = g_gl;
    *width = (int)((pen + 32) >> 6);
    return g_ngl;
}

/* ---------- measuring ---------- */

/* Books repeat their words, so a word needs shaping once. Width by hash of its bytes and size. */
#define WORD_SLOTS 32768
typedef struct { unsigned long long h; int w; unsigned gen; } WordSlot;
static WordSlot *g_words;

static int word_width(const char *t, int a, int b, int px) {
    unsigned long long h = 0xcbf29ce484222325ull ^ (unsigned)px ^ ((unsigned long long)g_urdu << 40) ^ ((unsigned long long)g_sans << 41);
    for (int i = a; i < b; i++) { h ^= (unsigned char)t[i]; h *= 0x100000001b3ull; }
    if (!g_words) g_words = calloc(WORD_SLOTS, sizeof *g_words);
    WordSlot *s = g_words ? &g_words[h % WORD_SLOTS] : 0;
    if (s && s->h == h && s->gen == g_word_gen) return s->w;
    long pen = 0;
    int save = g_ngl;
    int rtl = 0;
    { int i = a; while (i < b) { unsigned cp = sh_next(t, b, &i); if (sh_is_rtl_cp(cp)) { rtl = 1; break; } } }
    /* shape in the word's own direction; the width doesn't depend on where it's drawn */
    emit_range(t, b, a, b, rtl, px, &pen);
    g_ngl = save;
    int w = (int)((pen + 32) >> 6);
    if (s) { s->h = h; s->w = w; s->gen = g_word_gen; }
    return w;
}

int sh_width(const char *t, int a, int b, int px) { return word_width(t, a, b, px); }

int sh_grapheme_end(const char *t, int a, int end) {
    int i = a;
    unsigned cp = sh_next(t, end, &i), prev = cp;
    while (i < end) {
        int j = i;
        unsigned nx = sh_next(t, end, &j);
        /* a virama joins the next consonant into one cluster */
        int virama = prev == 0x94D || prev == 0x9CD || prev == 0xA4D || prev == 0xACD || prev == 0xB4D ||
                     prev == 0xBCD || prev == 0xC4D || prev == 0xCCD || prev == 0xD4D;
        if (!(sh_is_mark(nx) || nx == 0x200C || nx == 0x200D || prev == 0x200D || virama)) break;
        prev = nx; i = j;
    }
    return i;
}

int sh_unit(const char *t, int a, int end, int px, int *cjk_ctx, int *next, unsigned *cpo) {
    int i = a;
    unsigned cp = sh_next(t, end, &i);
    *cpo = cp;
    if (!cp) { *next = end > a ? (i > a ? i : a + 1) : a; return 0; }
    int mark_next = 0;
    if (i < end && (unsigned char)t[i] >= 0xCC) {
        int j = i;
        mark_next = sh_is_mark(sh_next(t, end, &j));
    }
    if (sh_is_complex(cp) || mark_next) {
        *cjk_ctx = 0;
        /* a whole word: up to a space or the next plain ASCII */
        int e = i;
        while (e < end) {
            int j = e;
            unsigned c = sh_next(t, end, &j);
            if (!c || c == ' ' || c == 0x200B || (c < 0x80 && c != '-')) break;
            if (c == '-' ) { e = j; break; }
            if (sh_is_ideograph(c)) break;
            e = j;
        }
        *next = e;
        return word_width(t, a, e, px);
    }
    *next = i;
    if (sh_is_ignorable(cp)) return 0;
    const CpSlot *c = choose(cp);
    if (c->font == SH_ATLAS) {
        int j = i;
        unsigned nx = i < end ? sh_next(t, end, &j) : 0;
        if (cjk_punct(cp) && (*cjk_ctx || (nx && sh_is_ideograph(nx)))) {
            unsigned g = gid_of(F_CJK + g_region, cp);
            if (g) { *cjk_ctx = 1; return outline_adv(F_CJK + g_region, g, px); }
        }
        *cjk_ctx = 0;
        return ink_atlas_adv((unsigned char)c->byte);
    }
    *cjk_ctx = c->font >= F_CJK;
    return outline_adv(c->font, c->gid, px);
}

/* Closing marks can't start a line and opening marks can't end one (kinsoku). */
static int no_start(unsigned c) {
    static const unsigned short L[] = { 0x3001,0x3002,0xFF0C,0xFF0E,0xFF1A,0xFF1B,0xFF01,0xFF1F,0xFF09,0xFF3D,0xFF5D,0x3009,0x300B,0x300D,0x300F,0x3011,0x3015,0x30FC,0x3005,
        0x3041,0x3043,0x3045,0x3047,0x3049,0x3063,0x3083,0x3085,0x3087,0x308E,0x30A1,0x30A3,0x30A5,0x30A7,0x30A9,0x30C3,0x30E3,0x30E5,0x30E7,0x30EE,0x2026,0x2025,0x2019,0x201D,'.',',',')','!','?',':',';' };
    for (unsigned k = 0; k < sizeof L / sizeof *L; k++) if (L[k] == c) return 1;
    return 0;
}
static int no_end(unsigned c) {
    static const unsigned short L[] = { 0xFF08,0xFF3B,0xFF5B,0x3008,0x300A,0x300C,0x300E,0x3010,0x3014,0x2018,0x201C,'(' };
    for (unsigned k = 0; k < sizeof L / sizeof *L; k++) if (L[k] == c) return 1;
    return 0;
}

static int cjk_wide(unsigned c) {
    return sh_is_ideograph(c) || (c >= 0x3000 && c <= 0x303F) || (c >= 0xFF00 && c <= 0xFFEF);
}

int sh_can_break(unsigned before, unsigned after) {
    if (before == 0x200B) return 1;
    if (!cjk_wide(before) && !cjk_wide(after)) return 0;
    if (no_start(after) || no_end(before) || sh_is_mark(after)) return 0;
    return 1;
}

/* ---------- glyph bitmaps ---------- */

#define GLYPH_SLOTS 8192
#define GLYPH_BYTES (16u << 20)
typedef struct { int font, px; unsigned gid; ShBitmap b; } GlyphSlot;
static GlyphSlot *g_glyphs;
static size_t g_glyph_used;
static unsigned char g_curve[256], g_curve_ok;

static void glyphs_flush(void) {
    if (!g_glyphs) return;
    for (int i = 0; i < GLYPH_SLOTS; i++) free((void *)g_glyphs[i].b.bmp);
    memset(g_glyphs, 0, sizeof(GlyphSlot) * GLYPH_SLOTS);
    g_glyph_used = 0;
}

int sh_bitmap(int fi, unsigned gid, int px, ShBitmap *b) {
    if (!g_glyphs && !(g_glyphs = calloc(GLYPH_SLOTS, sizeof *g_glyphs))) return 0;
    if (!g_curve_ok) {
        for (int i = 0; i < 256; i++) g_curve[i] = (unsigned char)(pow(i / 255.0, 0.82) * 255.0 + 0.5);    /* as fontgen */
        g_curve_ok = 1;
    }
    unsigned h = (gid * 2654435761u) ^ ((unsigned)fi * 40503u) ^ ((unsigned)px * 2053u);
    GlyphSlot *s = &g_glyphs[h % GLYPH_SLOTS];
    if (s->px == px && s->font == fi && s->gid == gid) { *b = s->b; return 1; }
    Fnt *f = font(fi);
    if (!f) return 0;
    if (g_glyph_used > GLYPH_BYTES) glyphs_flush();
    free((void *)s->b.bmp);
    memset(s, 0, sizeof *s);
    float sc = stbtt_ScaleForMappingEmToPixels(&f->info, (float)px);
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    stbtt_GetGlyphBitmapBox(&f->info, (int)gid, sc, sc, &x0, &y0, &x1, &y1);
    int w = x1 - x0, ht = y1 - y0;
    s->px = px; s->font = fi; s->gid = gid;
    if (w > 0 && ht > 0 && w < 2000 && ht < 2000) {
        unsigned char *m = malloc((size_t)w * ht);
        if (m) {
            stbtt_MakeGlyphBitmap(&f->info, m, w, ht, w, sc, sc, (int)gid);
            for (size_t k = 0; k < (size_t)w * ht; k++) m[k] = g_curve[m[k]];
            s->b = (ShBitmap){ w, ht, x0, y0, m };
            g_glyph_used += (size_t)w * ht + 64;
        }
    }
    *b = s->b;
    return 1;
}

void sh_set_user_font(const unsigned char *data, unsigned long size) {
    Fnt *f = &g_f[F_USER];
    if (f->hb) { hb_font_destroy(f->hb); f->hb = 0; }
    memset(f, 0, sizeof *f);
    f->tried = 1;
    if (data && stbtt_InitFont(&f->info, data, stbtt_GetFontOffsetForIndex(data, 0))) {
        f->data = data; f->size = size; f->ok = 1;
    }
    caches_reset();
    glyphs_flush();
}
