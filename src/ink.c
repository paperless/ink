/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ink.h"
#include "script.h"
#include "hyph.h"
#include "ico_atlas.h"
#include "font_b34.h"
#include "font_b38.h"
#include "font_b42.h"
#include "font_b48.h"
#include "font_b54.h"
#include "font_b60.h"
#include "font_display.h"
#include "font_title.h"
#include "font_ui.h"
#include "font_small.h"
#include "font_strong.h"
#include "font_translate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#pragma GCC diagnostic pop


typedef struct {
    const FontGlyph     *glyphs;
    const unsigned char *blob;
    int px, line_h, ascent;
} FontFace;

#define FACE(p, P) { p##_glyphs, p##_blob, P##_PX, P##_LINE_H, P##_ASCENT }
static FontFace faces[] = {
    FACE(b34, B34), FACE(b38, B38), FACE(b42, B42),
    FACE(b48, B48), FACE(b54, B54), FACE(b60, B60),      /* reading sizes */
    FACE(display, DISPLAY), FACE(title, TITLE),
    FACE(ui, UI), FACE(small, SMALL), FACE(strong, STRONG), /* chrome */
};
#define NFACES ((int)(sizeof(faces)/sizeof(faces[0])))
static int cur_face = 0;

int  ink_font_count(void) { return INK_BODY_FACES; }
int  ink_font_current(void) { return cur_face; }

/* ---------- the reading typeface: baked on first use, per size ---------- */
static FontFace builtin_body[INK_BODY_FACES];
static int builtin_saved = 0;
static unsigned char *ttf_data = 0;
static stbtt_fontinfo ttf_info;
static int ttf_on = 0;
#define NGLYPHS 224             /* bytes 32..255, as in the baked atlases */

static unsigned int cp1252_cp(unsigned char c) {
    static const unsigned short hi[32] = {
        0x20AC,0,0x201A,0x0192,0x201E,0x2026,0x2020,0x2021,0x02C6,0x2030,0x0160,0x2039,0x0152,0,0x017D,0,
        0,0x2018,0x2019,0x201C,0x201D,0x2022,0x2013,0x2014,0x02DC,0x2122,0x0161,0x203A,0x0153,0,0x017E,0x0178 };
    return c >= 0x80 && c < 0xA0 ? hi[c - 0x80] : c;
}

static void ttf_bake(int face) {
    FontFace *f = &faces[face];
    float scale = stbtt_ScaleForMappingEmToPixels(&ttf_info, (float)f->px);
    FontGlyph *g = calloc(NGLYPHS, sizeof *g);
    size_t cap = (size_t)f->px * f->px * 90, used = 0;
    unsigned char *blob = malloc(cap);
    unsigned char curve[256];
    for (int i = 0; i < 256; i++) curve[i] = (unsigned char)(pow(i / 255.0, 0.82) * 255.0 + 0.5);  /* as fontgen */
    if (!g || !blob) { free(g); free(blob); *f = builtin_body[face]; return; }
    int sp = stbtt_FindGlyphIndex(&ttf_info, ' '), spadv = 0;
    stbtt_GetGlyphHMetrics(&ttf_info, sp, &spadv, 0);
    for (int c = 32; c < 256; c++) {
        FontGlyph *o = &g[c - 32];
        unsigned int cp = cp1252_cp((unsigned char)c);
        int gi = cp ? stbtt_FindGlyphIndex(&ttf_info, (int)cp) : 0, adv = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        if (!gi) { o->adv = (unsigned char)lround(spadv * scale); continue; }
        stbtt_GetGlyphHMetrics(&ttf_info, gi, &adv, 0);
        stbtt_GetGlyphBitmapBox(&ttf_info, gi, scale, scale, &x0, &y0, &x1, &y1);
        int w = x1 - x0, h = y1 - y0, a = (int)lround(adv * scale);
        o->adv = (unsigned char)(a > 255 ? 255 : a < 0 ? 0 : a);
        if (w <= 0 || h <= 0 || w > 255 || h > 255) continue;
        if (used + (size_t)w * h > cap) {
            size_t nc = (cap + (size_t)w * h) * 2;
            unsigned char *nb = realloc(blob, nc);
            if (!nb) continue;
            blob = nb; cap = nc;
        }
        stbtt_MakeGlyphBitmap(&ttf_info, blob + used, w, h, w, scale, scale, gi);
        for (size_t k = 0; k < (size_t)w * h; k++) blob[used + k] = curve[blob[used + k]];
        o->off = (unsigned int)used; o->w = (unsigned char)w; o->h = (unsigned char)h;
        o->left = (signed char)(x0 < -127 ? -127 : x0 > 127 ? 127 : x0);
        int top = f->ascent + y0;
        o->top = (signed char)(top < -127 ? -127 : top > 127 ? 127 : top);
        used += (size_t)w * h;
    }
    f->glyphs = g; f->blob = blob;
}

void ink_font_select(int i) {
    if (i < 0 || i >= NFACES) return;
    cur_face = i;
    sh_set_sans(i >= FACE_UI);
    if (i < INK_BODY_FACES && !faces[i].glyphs) ttf_bake(i);
}

int ink_font_px_of(int i) { return i >= 0 && i < INK_BODY_FACES ? faces[i].px : 0; }

int ink_typeface_load(const char *ttf) {
    if (!builtin_saved) { memcpy(builtin_body, faces, sizeof builtin_body); builtin_saved = 1; }
    unsigned char *data = 0;
    unsigned long data_n = 0;
    stbtt_fontinfo info;
    if (ttf) {
        FILE *f = fopen(ttf, "rb");
        if (!f) return 0;
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (n < 12 || n > 32 * 1024 * 1024 || !(data = malloc((size_t)n))) { fclose(f); return 0; }
        data_n = (unsigned long)n;
        size_t got = fread(data, 1, (size_t)n, f);
        fclose(f);
        int off = got == (size_t)n ? stbtt_GetFontOffsetForIndex(data, 0) : -1;
        if (off < 0 || !stbtt_InitFont(&info, data, off) || !stbtt_FindGlyphIndex(&info, 'e')) { free(data); return 0; }
    }
    for (int i = 0; i < INK_BODY_FACES; i++) {
        if (ttf_on && faces[i].glyphs) { free((void *)faces[i].glyphs); free((void *)faces[i].blob); }
        faces[i] = builtin_body[i];
    }
    sh_set_user_font(0, 0);      /* it still points at the old file */
    free(ttf_data);
    ttf_data = data;
    ttf_on = data != 0;
    sh_set_user_font(data, data_n);
    if (ttf_on) {
        ttf_info = info;
        int asc = 0, desc = 0, gap = 0;
        stbtt_GetFontVMetrics(&ttf_info, &asc, &desc, &gap);
        for (int i = 0; i < INK_BODY_FACES; i++) {
            float sc = stbtt_ScaleForMappingEmToPixels(&ttf_info, (float)faces[i].px);
            faces[i].ascent = (int)lround(asc * sc);
            faces[i].line_h = (int)lround((asc - desc + gap) * sc);
            faces[i].glyphs = 0;        /* baked when selected */
            faces[i].blob = 0;
        }
    }
    ink_font_select(cur_face);
    return 1;
}

/* ---------- search ---------- */
unsigned char ink_fold(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return (unsigned char)(c + 32);
    if (c == '\n' || c == '\t' || c == 0xA0) return ' ';
    if (c < 0x80) return c;
    switch (c) {
    case 0x8A: case 0x9A: return 's';
    case 0x8E: case 0x9E: return 'z';
    case 0x8C: case 0x9C: return 'o';
    case 0x9F: return 'y';
    case 0x91: case 0x92: return '\'';
    case 0x93: case 0x94: return '"';
    case 0x96: case 0x97: return '-';
    default: break;
    }
    if (c >= 0xC0 && c <= 0xC6) return 'a';
    if (c == 0xC7) return 'c';
    if (c >= 0xC8 && c <= 0xCB) return 'e';
    if (c >= 0xCC && c <= 0xCF) return 'i';
    if (c == 0xD1) return 'n';
    if ((c >= 0xD2 && c <= 0xD6) || c == 0xD8) return 'o';
    if (c >= 0xD9 && c <= 0xDC) return 'u';
    if (c == 0xDD) return 'y';
    if (c >= 0xE0 && c <= 0xE6) return 'a';
    if (c == 0xE7) return 'c';
    if (c >= 0xE8 && c <= 0xEB) return 'e';
    if (c >= 0xEC && c <= 0xEF) return 'i';
    if (c == 0xF1) return 'n';
    if ((c >= 0xF2 && c <= 0xF6) || c == 0xF8) return 'o';
    if (c >= 0xF9 && c <= 0xFC) return 'u';
    if (c == 0xFD || c == 0xFF) return 'y';
    return c;
}

/* The next character that counts for a search; marks don't. Moves *i past it. 0 at the end. */
static unsigned find_next(const char *t, int n, int *i) {
    while (*i < n) {
        unsigned cp = sh_next(t, n, i);
        if (!cp) return 0;
        unsigned f = sh_fold(cp);
        if (f) return f;
    }
    return 0;
}

int ink_find(const char *text, size_t n, const char *q, int *out, int max) {
    int qn = q ? (int)strlen(q) : 0, tn = (int)n, found = 0, qi = 0;
    if (!qn) return 0;
    unsigned first = find_next(q, qn, &qi);
    if (!first) return 0;
    int after_first = qi;
    for (int i = 0; i < tn && found < max; ) {
        int at = i;
        unsigned c = find_next(text, tn, &i);
        if (!c) break;
        if (c != first) continue;
        /* find_next skipped any marks before c: report c itself */
        int k = i, q2 = after_first, ok = 1;
        for (;;) {
            unsigned b = find_next(q, qn, &q2);
            if (!b) break;
            if (k >= tn || find_next(text, tn, &k) != b) { ok = 0; break; }
        }
        if (!ok) continue;
        for (;;) {
            int nx = at;
            if (sh_fold(sh_next(text, tn, &nx))) break;
            at = nx;
        }
        out[found++] = at;
        i = k;
    }
    return found;
}

/* ---------- font metrics ---------- */

static const FontFace *F(void) { return &faces[cur_face]; }
int         ink_font_px(void)     { return F()->px; }
int         ink_line_height(void) { return F()->line_h; }
int         ink_ascent(void)      { return F()->ascent; }

/* ---------- surface primitives ---------- */

void surf_init(Surface *s, int w, int h, uint32_t *px, int stride) {
    s->w = w; s->h = h; s->px = px; s->stride = stride;
}

void surf_fill(Surface *s, int x, int y, int w, int h, uint32_t color) {
    int y0 = y < 0 ? 0 : y;
    int y1 = y + h > s->h ? s->h : y + h;
    int x0 = x < 0 ? 0 : x;
    int x1 = x + w > s->w ? s->w : x + w;
    for (int yy = y0; yy < y1; yy++) {
        uint32_t *row = s->px + (size_t)yy * s->stride;
        for (int xx = x0; xx < x1; xx++) row[xx] = color;
    }
}

void surf_clear(Surface *s, uint32_t color) {
    surf_fill(s, 0, 0, s->w, s->h, color);
}

void surf_hline(Surface *s, int x, int y, int w, uint32_t color) {
    surf_fill(s, x, y, w, 1, color);
}

void surf_vline(Surface *s, int x, int y, int h, uint32_t color) {
    surf_fill(s, x, y, 1, h, color);
}

void surf_line(Surface *s, int x0, int y0, int x1, int y1, uint32_t color) {
    int dx = x1 - x0, dy = y1 - y0;
    int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
    int err = adx - ady;
    for (;;) {
        if (x0 >= 0 && x0 < s->w && y0 >= 0 && y0 < s->h)
            s->px[(size_t)y0 * s->stride + x0] = color;
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 > -ady) { err -= ady; x0 += sx; }
        if (e2 <  adx) { err += adx; y0 += sy; }
    }
}

void surf_disc(Surface *s, int cx, int cy, int r, uint32_t color) {
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++)
            if (x*x + y*y <= r*r) {
                int px = cx + x, py = cy + y;
                if (px >= 0 && px < s->w && py >= 0 && py < s->h)
                    s->px[(size_t)py * s->stride + px] = color;
            }
}

void surf_frame(Surface *s, int x, int y, int w, int h, int t, uint32_t color) {
    for (int i = 0; i < t; i++)
        surf_rect(s, x + i, y + i, w - 2*i, h - 2*i, color);
}

void surf_rect(Surface *s, int x, int y, int w, int h, uint32_t color) {
    surf_hline(s, x, y, w, color);
    surf_hline(s, x, y + h - 1, w, color);
    surf_vline(s, x, y, h, color);
    surf_vline(s, x + w - 1, y, h, color);
}

/* ---------- glyph drawing ---------- */

/* Returns 0 for a byte outside the atlas. A space is a valid entry with no
 * ink: test g->w before drawing it, and use its real advance. */
static const FontGlyph *glyph_for(unsigned char c) {
    if (c < 32) return 0;
    const FontGlyph *g = &F()->glyphs[c - 32];
    return g->adv ? g : 0;
}

static int adv_of(unsigned char c) {
    const FontGlyph *g = glyph_for(c);
    if (g) return g->adv;
    const FontGlyph *sp = glyph_for(' ');
    return sp ? sp->adv : F()->px / 3;
}

int ink_atlas_adv(unsigned char byte) { return adv_of(byte); }

static inline uint32_t blend(uint32_t dst, uint32_t col, int a) {
    /* a in 0..255; blend col over dst */
    int inv = 255 - a;
    uint32_t dr = (dst >> 16) & 0xFF, dg = (dst >> 8) & 0xFF, db = dst & 0xFF;
    uint32_t cr = (col >> 16) & 0xFF, cg = (col >> 8) & 0xFF, cb = col & 0xFF;
    uint32_t r = (dr * inv + cr * a) / 255;
    uint32_t g = (dg * inv + cg * a) / 255;
    uint32_t b = (db * inv + cb * a) / 255;
    return (r << 16) | (g << 8) | b;
}

/* Text weight: book text's edges darkened through a curve. Same shapes and widths, so nothing reflows. */
static unsigned char g_cov[256];
static int g_weight, g_cov_on, g_italic;
void ink_set_text_weight(int w) {
    g_weight = w;
    double gamma = w == 2 ? 1.9 : w == 1 ? 1.4 : 1.0;
    for (int i = 0; i < 256; i++) g_cov[i] = (unsigned char)(255.0 * pow(i / 255.0, 1.0 / gamma) + 0.5);
}

/* y is the top of the glyph cell for this line (i.e. the line's ascent top). */
static void draw_glyph(Surface *s, int pen_x, int line_top, const FontGlyph *g,
                       uint32_t color) {
    int gx = pen_x + g->left;
    int gy = line_top + g->top;
    if (!g->w || !g->h) return;
    const unsigned char *bmp = F()->blob + g->off;
    for (int yy = 0; yy < g->h; yy++) {
        int dy = gy + yy;
        if (dy < 0 || dy >= s->h) continue;
        uint32_t *row = s->px + (size_t)dy * s->stride;
        const unsigned char *src = bmp + (size_t)yy * g->w;
        for (int xx = 0; xx < g->w; xx++) {
            int dx = gx + xx + (g_italic ? (line_top + F()->ascent - dy)/5 : 0);
            if (dx < 0 || dx >= s->w) continue;
            int a = g_cov_on ? g_cov[src[xx]] : src[xx];
            if (a) row[dx] = blend(row[dx], color, a);
        }
    }
}

/* A glyph from the shaper at (pen, line top), on the baseline of the selected face. */
static void draw_shaped(Surface *s, int x, int y, const ShGlyph *g, uint32_t color) {
    if (g->font == SH_ATLAS) {
        const FontGlyph *a = glyph_for((unsigned char)g->gid);
        if (a) draw_glyph(s, x + g->x, y, a, color);
        return;
    }
    ShBitmap b;
    if (!sh_bitmap(g->font, g->gid, F()->px, &b) || !b.bmp) return;
    int gx = x + g->x + b.left, gy = y + F()->ascent + b.top - g->y;
    for (int yy = 0; yy < b.h; yy++) {
        int dy = gy + yy;
        if (dy < 0 || dy >= s->h) continue;
        uint32_t *row = s->px + (size_t)dy * s->stride;
        const unsigned char *src = b.bmp + (size_t)yy * b.w;
        for (int xx = 0; xx < b.w; xx++) {
            int dx = gx + xx + (g_italic ? (y + F()->ascent - dy)/5 : 0);
            if (dx < 0 || dx >= s->w) continue;
            int a = g_cov_on ? g_cov[src[xx]] : src[xx];
            if (a) row[dx] = blend(row[dx], color, a);
        }
    }
}

static int draw_text_n(Surface *s, int x, int y, const char *t, int len,
                       uint32_t color) {
    if (sh_has_multibyte(t, len)) {
        ShGlyph *g;
        int w = 0, n = sh_shape(t, len, sh_first_strong_rtl(t, len), F()->px, &g, &w);
        for (int k = 0; k < n; k++) draw_shaped(s, x, y, &g[k], color);
        return w;
    }
    int pen = x;
    for (int i = 0; i < len; i++) {
        unsigned char c = (unsigned char)t[i];
        if (c == '\n') continue;
        const FontGlyph *g = glyph_for(c);
        if (g) draw_glyph(s, pen, y, g, color);
        pen += adv_of(c);
    }
    return pen - x;
}

int draw_text(Surface *s, int x, int y, const char *t, uint32_t color) {
    return draw_text_n(s, x, y, t, (int)strlen(t), color);
}

int text_width(const char *t) {
    int len = (int)strlen(t);
    if (sh_has_multibyte(t, len)) {
        ShGlyph *g;
        int w = 0;
        sh_shape(t, len, sh_first_strong_rtl(t, len), F()->px, &g, &w);
        return w;
    }
    int pen = 0;
    for (const unsigned char *p = (const unsigned char *)t; *p; p++) pen += adv_of(*p);
    return pen;
}

/* Draw one icon glyph with its ink centred at (cx, cy). */
void draw_icon(Surface *s, int icon, int cx, int cy, uint32_t color) {
    if (icon < 0 || icon >= ICO_COUNT) return;
    const FontGlyph *g = &ico_glyphs[icon];
    if (!g->w || !g->h) return;
    const unsigned char *bmp = ico_blob + g->off;
    int ox = cx - g->w / 2;
    int oy = cy - g->h / 2;
    for (int yy = 0; yy < g->h; yy++) {
        int dy = oy + yy;
        if (dy < 0 || dy >= s->h) continue;
        uint32_t *row = s->px + (size_t)dy * s->stride;
        const unsigned char *src = bmp + (size_t)yy * g->w;
        for (int xx = 0; xx < g->w; xx++) {
            int dx = ox + xx;
            if (dx < 0 || dx >= s->w) continue;
            int a = g_cov_on ? g_cov[src[xx]] : src[xx];
            if (a) row[dx] = blend(row[dx], color, a);
        }
    }
}

/* Downscaled icon by area averaging, for list rows and small chrome. */
void draw_icon_scaled(Surface *s, int icon, int cx, int cy, int target_h,
                      uint32_t color) {
    if (icon < 0 || icon >= ICO_COUNT) return;
    const FontGlyph *g = &ico_glyphs[icon];
    if (!g->w || !g->h || target_h < 4) return;
    float sc = (float)target_h / g->h;
    int dw = (int)(g->w * sc), dh = target_h;
    if (dw < 1) dw = 1;
    const unsigned char *bmp = ico_blob + g->off;
    int ox = cx - dw / 2, oy = cy - dh / 2;
    for (int y = 0; y < dh; y++) {
        int sy0 = y * g->h / dh, sy1 = (y + 1) * g->h / dh;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        for (int x = 0; x < dw; x++) {
            int sx0 = x * g->w / dw, sx1 = (x + 1) * g->w / dw;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            unsigned int sum = 0, n = 0;
            for (int yy = sy0; yy < sy1 && yy < g->h; yy++)
                for (int xx = sx0; xx < sx1 && xx < g->w; xx++) {
                    sum += bmp[(size_t)yy * g->w + xx]; n++;
                }
            int a = n ? (int)(sum / n) : 0;
            if (!a) continue;
            int dx = ox + x, dy = oy + y;
            if (dx < 0 || dx >= s->w || dy < 0 || dy >= s->h) continue;
            s->px[(size_t)dy * s->stride + dx] = blend(s->px[(size_t)dy * s->stride + dx], color, a);
        }
    }
}

/* Night mode inverts the whole screen as it goes out. Images are inverted going in, so they come out as they are. */
static uint32_t g_img_xor;
void ink_set_image_invert(int on) { g_img_xor = on ? 0xFFFFFFu : 0; }

int surf_has_colour(const uint32_t *px, int stride, int x0, int y0, int x1, int y1) {
    for (int y = y0; y <= y1; y++) {
        const uint32_t *row = px + (size_t)y * stride;
        for (int x = x0; x <= x1; x++) {
            uint32_t p = row[x];
            if (!((p ^ p >> 8) & 0xFFFF)) continue;   /* grey, nearly always */
            int r = p & 255, g = p >> 8 & 255, b = p >> 16 & 255;
            int hi = r > g ? r : g, lo = r < g ? r : g;
            if (b > hi) hi = b;
            if (b < lo) lo = b;
            if (hi - lo >= 24) return 1;
        }
    }
    return 0;
}

void blit_rgb(Surface *s, int x, int y, const unsigned char *rgb, int w, int h) {
    for (int yy = 0; yy < h; yy++) {
        int dy = y + yy;
        if (dy < 0 || dy >= s->h) continue;
        uint32_t *row = s->px + (size_t)dy * s->stride;
        const unsigned char *src = rgb + (size_t)yy * w * 3;
        for (int xx = 0; xx < w; xx++) {
            int dx = x + xx;
            if (dx < 0 || dx >= s->w) continue;
            /* framebuffer memory order is R,G,B,A -> low byte is red */
            row[dx] = ((uint32_t)src[xx*3] | ((uint32_t)src[xx*3+1] << 8) |
                      ((uint32_t)src[xx*3+2] << 16)) ^ g_img_xor;
        }
    }
}

int draw_text_ellipsis(Surface *s, int x, int y, const char *t, int max_w,
                       uint32_t color) {
    if (text_width(t) <= max_w) return draw_text(s, x, y, t, color);
    int tl = (int)strlen(t);
    if (sh_has_multibyte(t, tl)) {
        char *b = malloc((size_t)tl + 8);
        if (!b) return 0;
        int lo = 0, hi = tl;
        while (hi - lo > 1) {
            int m = (lo + hi) / 2;
            while (m > lo && ((unsigned char)t[m] & 0xC0) == 0x80) m--;
            if (m <= lo) { lo = hi; break; }
            memcpy(b, t, (size_t)m); memcpy(b + m, "\xE2\x80\xA6", 4);
            if (text_width(b) <= max_w) lo = m; else hi = m;
        }
        while (lo > 0 && t[lo - 1] == ' ') lo--;
        memcpy(b, t, (size_t)lo); memcpy(b + lo, "\xE2\x80\xA6", 4);
        int w = draw_text(s, x, y, b, color);
        free(b);
        return w;
    }
    const char *dots = "\x85";
    int budget = max_w - text_width(dots);
    if (budget <= 0) return draw_text(s, x, y, dots, color);
    int n = 0, pen = 0;
    while (t[n]) {
        int cw = adv_of((unsigned char)t[n]);
        if (pen + cw > budget) break;
        pen += cw; n++;
    }
    while (n > 0 && t[n - 1] == ' ') { n--; pen -= adv_of(' '); }
    draw_text_n(s, x, y, t, n, color);
    draw_text(s, x + pen, y, dots, color);
    return pen + text_width(dots);
}

/* ---------- shapes with soft edges ---------- */

static inline void put_a(Surface *s, int x, int y, uint32_t c, int a) {
    if (x < 0 || y < 0 || x >= s->w || y >= s->h || a <= 0) return;
    uint32_t *p = &s->px[(size_t)y * s->stride + x];
    *p = a >= 255 ? c : blend(*p, c, a);
}

void surf_rrect(Surface *s, int x, int y, int w, int h, int r, uint32_t c) {
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    surf_fill(s, x, y + r, w, h - 2 * r, c);
    for (int yy = 0; yy < r; yy++) {
        for (int xx = 0; xx < r; xx++) {
            /* 4x4 supersample of the corner */
            int hit = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) {
                    int dx = 4 * (r - xx) - sx * 1 - 2, dy = 4 * (r - yy) - sy * 1 - 2;
                    if (dx * dx + dy * dy <= 16 * r * r) hit++;
                }
            int a = hit * 255 / 16;
            put_a(s, x + xx, y + yy, c, a);
            put_a(s, x + w - 1 - xx, y + yy, c, a);
            put_a(s, x + xx, y + h - 1 - yy, c, a);
            put_a(s, x + w - 1 - xx, y + h - 1 - yy, c, a);
        }
        surf_fill(s, x + r, y + yy, w - 2 * r, 1, c);
        surf_fill(s, x + r, y + h - 1 - yy, w - 2 * r, 1, c);
    }
}

void surf_shade(Surface *s, int x, int y, int w, int h, int alpha, uint32_t c) {
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++) put_a(s, xx, yy, c, alpha);
}

void surf_disc_aa(Surface *s, int cx, int cy, int r, uint32_t c) {
    surf_rrect(s, cx - r, cy - r, 2 * r + 1, 2 * r + 1, r, c);
}

/* ---------- UTF-8 -> ASCII ---------- */

/* 1 and *out = byte when cp has an entry; byte 0 means "drop it" */
static int cp_lookup(unsigned int cp, unsigned char *out) {
    int lo = 0, hi = cp_translate_len - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (cp_translate[m].cp == cp) { *out = cp_translate[m].byte; return 1; }
        if (cp_translate[m].cp < cp) lo = m + 1; else hi = m - 1;
    }
    return 0;
}

/* UTF-8 -> the one-byte (CP1252) repertoire of the atlases. */
char *utf8_to_ascii(const char *in, size_t *out_len) {
    size_t n = strlen(in);
    char *out = (char *)malloc(n + 8);
    if (!out) return 0;
    size_t o = 0;
    const unsigned char *p = (const unsigned char *)in;
    while (*p) {
        unsigned char c = *p;
        unsigned int cp = 0;
        int used = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0 && p[1]) {
            cp = ((c & 0x1F) << 6) | (p[1] & 0x3F); used = 2;
        } else if ((c & 0xF0) == 0xE0 && p[1] && p[2]) {
            cp = ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); used = 3;
        } else if ((c & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
            cp = ((c & 0x07) << 18) | ((p[1] & 0x3F) << 12) |
                 ((p[2] & 0x3F) << 6) | (p[3] & 0x3F); used = 4;
        } else {
            p++; continue; /* malformed: drop */
        }
        p += used;

        if (cp == '\t' || cp == '\r') { out[o++] = ' '; continue; }
        if (cp < 0x80) { out[o++] = (char)cp; continue; }
        unsigned char b;
        if (cp_lookup(cp, &b)) { if (b) out[o++] = (char)b; continue; }
        out[o++] = (cp >= 0xA0 && cp <= 0xFF) ? (char)cp : '?';
    }
    out[o] = 0;
    if (out_len) *out_len = o;
    return out;
}

char *utf8_for_display(const char *in) {
    int n = (int)strlen(in);
    for (int i = 0; i < n; ) {
        unsigned cp = sh_next(in, n, &i);
        if (cp >= 0x100 && !sh_atlas_byte(cp) && !(cp >= 0x2000 && cp <= 0x2BFF) && !(cp >= 0xFB00 && cp <= 0xFB06) && cp != 0xFEFF) {
            char *d = malloc((size_t)n + 1);
            if (d) memcpy(d, in, (size_t)n + 1);
            return d;
        }
    }
    return utf8_to_ascii(in, 0);
}

/* Offsets saved before text was UTF-8 counted one byte per character, and some characters not at all.
 * Walks the text counting as that code did. */
static int legacy_bytes(unsigned cp) {
    if (cp < 0x80) return 1;
    unsigned char b;
    if (cp_lookup(cp, &b)) return b ? 1 : 0;
    return 1;
}

int layout_legacy_len(const Layout *L) {
    int n = (int)L->text_len, old = 0;
    for (int i = 0; i < n; ) old += legacy_bytes(sh_next(L->text, n, &i));
    return old;
}

int layout_from_legacy(const Layout *L, int off) {
    int n = (int)L->text_len, old = 0, i = 0;
    while (i < n && old < off) old += legacy_bytes(sh_next(L->text, n, &i));
    return i;
}

/* ---------- layout / pagination ---------- */

void layout_free(Layout *L) {
    if (!L) return;
    free(L->runs); free(L->text); free(L->line_off); free(L->line_len); free(L->line_h);
    free(L->line_img); free(L->line_flags); free(L->page_first);
    for (int i = 0; i < L->nchapters; i++) free(L->chapters[i].title);
    free(L->chapters);
    memset(L, 0, sizeof *L);
}

typedef struct { int *off, *len, *h, *img; unsigned char *flags; int n, cap; } Lines;

static int emit_line(Lines *l, int o, int n, int h, int img, unsigned char f) {
    if (l->n == l->cap) {
        int c = l->cap * 2;
        int *a;
        if (!(a = realloc(l->off, sizeof(int) * c))) return 0; l->off = a;
        if (!(a = realloc(l->len, sizeof(int) * c))) return 0; l->len = a;
        if (!(a = realloc(l->h, sizeof(int) * c))) return 0; l->h = a;
        if (!(a = realloc(l->img, sizeof(int) * c))) return 0; l->img = a;
        unsigned char *nf = realloc(l->flags, c);
        if (!nf) return 0;
        l->flags = nf;
        l->cap = c;
    }
    l->off[l->n] = o; l->len[l->n] = n; l->h[l->n] = h; l->img[l->n] = img; l->flags[l->n] = f;
    l->n++;
    return 1;
}

/* The furthest place in the word at ws that still fits with its hyphen, or 0. before: the line's width up
 * to ws. On a line that starts part way through a word, the patterns need all of that word. */
static size_t hy_break(const char *t, size_t ls, size_t ws, size_t pend, int before, int avail, int px, int may_be_last) {
    size_t we = ws;
    while (we < pend && t[we] != ' ') we++;
    if (we >= pend && !may_be_last) return 0;
    size_t a = ws;
    if (ws == ls) while (a > 0 && ws - a < 400 && t[a - 1] != ' ' && t[a - 1] != '\n') a--;
    unsigned cps[64]; int offs[65], n = 0, over = 0, cands[64], nc = 0;
    unsigned char brk[64];
    for (int i = (int)a; ; ) {
        int st = i;
        unsigned cp = (size_t)i < we ? sh_next(t, (int)we, &i) : 0;
        if (cp && (sh_is_mark(cp) || sh_is_complex(cp))) return 0;    /* the patterns don't know these forms */
        if (cp && sh_is_letter(cp)) {
            if (n < 64) { cps[n] = cp; offs[n] = st; n++; } else over = 1;
            continue;
        }
        if (n && !over && hy_points(cps, n, brk))
            for (int k = 0; k < n && nc < 64; k++) if (brk[k]) cands[nc++] = offs[k];
        n = 0; over = 0;
        if ((size_t)st >= we) break;
        if (i <= st) i = st + 1;
    }
    /* the hyphen drawn here is the one line_glyphs draws: this is only for its width */
    int hw = adv_of('-');
    for (int k = nc - 1; k >= 0; k--) {
        size_t p = (size_t)cands[k];
        if (p <= ls || p <= ws) continue;
        if (before + sh_width(t, (int)ws, (int)p, px) + hw <= avail) return p;
    }
    return 0;
}

/* One line from t[i..pend): where its text ends and where the next line starts. hy_run, if given, is how
 * many lines in a row have ended in a hyphen, and hyphenation is allowed; *hy says this one does. */
static void next_line(const char *t, size_t i, size_t pend, int avail, size_t *le, size_t *nx, int *last, int hy_run, int *hy) {
    size_t ls = i, j = i, brk_end = 0, brk_next = 0;
    int width = 0, px = F()->px, cjk = 0, w_end = 0, w_next = 0, spaces = 0;
    if (hy) *hy = 0;
    unsigned prev = 0;
    while (j < pend) {
        unsigned char c = (unsigned char)t[j];
        unsigned cp = c;
        int cw, unit_end = (int)j + 1;
        if (c < 0x80) { cw = adv_of(c); cjk = 0; }
        else {
            cw = sh_unit(t, (int)j, (int)pend, px, &cjk, &unit_end, &cp);
            if ((size_t)unit_end <= j) unit_end = (int)j + 1;
            /* a word wider than the whole line goes letter by letter */
            if (cw > avail) {
                unit_end = sh_grapheme_end(t, (int)j, (int)pend);
                cw = sh_width(t, (int)j, unit_end, px);
            }
        }
        if (j > ls && (cp >= 0x80 || prev >= 0x80) && sh_can_break(prev, cp)) { brk_end = j; brk_next = j; w_end = width; w_next = width; }
        if (width + cw > avail && j > ls) break;
        if (c == ' ') { brk_end = j; brk_next = j + 1; w_end = width; w_next = width + cw; spaces++; }
        else if ((c == '-' || cp == 0x2013 || cp == 0x2014) && j > ls) { brk_end = (size_t)unit_end; brk_next = (size_t)unit_end; w_end = w_next = width + cw; }
        width += cw;
        prev = cp;
        j = (size_t)unit_end;
    }
    *last = j >= pend;
    if (hy && !*last) {
        /* Only for a line that would look loose, and not ladders of hyphens, unless the line
         * would otherwise be left unjustified as too gappy. */
        int has = brk_end > ls, gaps = spaces > 0 ? spaces - 1 : 0, slack = avail - (has ? w_end : 0);
        int ragged = !has || gaps == 0 || slack / gaps > px * 2 / 3;
        int loose = ragged || slack > gaps * px / 4;
        if (loose && (hy_run < 2 || ragged)) {
            size_t p = hy_break(t, ls, has ? brk_next : ls, pend, has ? w_next : 0, avail, px, ragged);
            if (p) { *le = p; *nx = p; *hy = 1; return; }
        }
    }
    if (*last) { *le = pend; *nx = pend; }
    else if (brk_end > ls) { *le = brk_end; *nx = brk_next; }
    else { *le = j; *nx = j; }
    while (*le > ls && t[*le - 1] == ' ') (*le)--;
}

int ink_next_line(const char *t, int n, int avail, int *next) {
    size_t le, nx;
    int last;
    next_line(t, 0, (size_t)n, avail, &le, &nx, &last, 0, 0);
    *next = (int)nx;
    return (int)le;
}

int ink_is_unicode(const char *t) { return sh_has_multibyte(t, (int)strlen(t)); }

int ink_text_rtl(const char *t) { return sh_first_strong_rtl(t, (int)strlen(t)); }

/* Scripts that stack above and below the line get room for it, whatever the spacing setting. */
static int block_line_h(const char *t, size_t pos, size_t pend, int line_h) {
    int floor_h = 0, px = F()->px;
    for (int i = (int)pos; (size_t)i < pend; ) {
        if ((unsigned char)t[i] < 0xCC) { i++; continue; }
        unsigned cp = sh_next(t, (int)pend, &i);
        if (sh_is_complex(cp)) {
            /* Nastaliq slopes down through each word, and needs far more height */
            floor_h = px * (sh_urdu() && cp >= 0x600 && cp <= 0x6FF ? 215 : 145) / 100;
            break;
        }
        if (sh_is_ideograph(cp)) floor_h = px * 130 / 100;
    }
    return line_h > floor_h ? line_h : floor_h;
}

/* Wrap [pos,pend) into lines in the selected face. */
static int wrap_block(Lines *l, const char *t, size_t pos, size_t pend, int width_px, int indent,
                      int line_h, unsigned char extra, unsigned char first_extra) {
    size_t i = pos;
    int first = 1, hy_run = 0;
    line_h = block_line_h(t, pos, pend, line_h);
    if (sh_first_strong_rtl(t + pos, (int)(pend - pos))) extra |= LINE_RTL;
    int may_hy = hy_active() && !(extra & (LINE_HEAD | LINE_RTL));
    while (i < pend) {
        int use_indent = first && indent > 0, last;
        int avail = width_px - (use_indent ? indent : 0);
        size_t ls = i, le, nx;
        int hy = 0;
        next_line(t, i, pend, avail, &le, &nx, &last, hy_run, may_hy ? &hy : 0);
        hy_run = hy ? hy_run + 1 : 0;
        i = nx > i ? nx : pend;
        unsigned char f = (use_indent ? LINE_INDENT : 0) | (last ? LINE_END : 0) | extra |
                          (first ? first_extra : 0) | (hy ? LINE_HYPHEN : 0);
        if (!emit_line(l, (int)ls, (int)(le - ls), line_h, -1, f)) return 0;
        first = 0;
    }
    return 1;
}

static void add_chapter(LayoutChapter **c, int *n, int line, const char *t, size_t len) {
    LayoutChapter *nc = realloc(*c, sizeof(LayoutChapter) * (*n + 1));
    if (!nc) return;
    *c = nc;
    char *title = malloc(len + 1);
    if (!title) return;
    memcpy(title, t, len);
    title[len] = 0;
    (*c)[*n].line = line;
    (*c)[*n].title = title;
    (*n)++;
}

/* Normalise spaces; blocks are separated by exactly one '\n'. Bytes that aren't UTF-8 go, as do
 * characters that only ever affected word processors. Joiners and direction marks stay: Indian
 * scripts and Persian change shape without them. out holds at least strlen(in) + 1. */
/* Inline changes are indexed in plain UTF-8 bytes. They never enter quotations,
 * searches, AI prompts or the offsets used in existing notes. */
static size_t layout_normalise(const char *utf8_text, char *n2, Layout *L) {
    size_t len = strlen(utf8_text);
    size_t w = 0;
    int prev_space = 1, style = 0, cap = 0, lost = 0;
    uint64_t link = 0;
    for (size_t i = 0; i < len; ) {
        unsigned char c = (unsigned char)utf8_text[i];
        if ((c >= 5 && c <= 8) || (c >= 14 && c <= 16)) {
            uint64_t anchor = 0;
            i++;
            if (c <= 6) style |= 1 << (c-5);
            else if (c <= 8) style &= ~(1 << (c-7));
            else if (c == 16) link = 0;
            else if (len-i >= 16) {
                char hex[17]; memcpy(hex,utf8_text+i,16); hex[16]=0;
                uint64_t id = strtoull(hex,NULL,16);
                i += 16;
                if (c == 14) anchor=id; else link=id;
            }
            /* A run lasts until the next one, so a lost run would stretch the one before over
             * the rest of the book: a link would take every tap. Past the limit, show it plain. */
            if (L && !lost) {
                if (L->nruns == cap) {
                    int next = cap ? cap*2 : 128;
                    InlineRun *r = next <= 262144 ? realloc(L->runs,(size_t)next*sizeof *r) : NULL;
                    if (!r) {
                        free(L->runs); L->runs=NULL; L->nruns=0; lost=1;
                        fprintf(stderr, "layout: too many inline changes, showing plain text\n");
                        continue;
                    }
                    L->runs=r; cap=next;
                }
                L->runs[L->nruns++] = (InlineRun){(int)w,style,link,anchor};
            }
            continue;
        }
        int sl = 1;
        unsigned cp = c;
        if (c >= 0x80) {
            sl = sh_seq_len(utf8_text, (int)len, (int)i);
            if (!sl) { i++; continue; }
            int k = (int)i;
            cp = sh_next(utf8_text, (int)len, &k);
            if (cp < 0xA0 || cp == 0xAD || cp == 0xFEFF || cp == 0x2060) { i += (size_t)sl; continue; }
            if (cp == 0x2002 || cp == 0x2003 || cp == 0x2007 || cp == 0x2009 || cp == 0x200A || cp == 0x202F ||
                cp == 0x2028 || cp == 0x2029) cp = ' ';
        }
        if (cp == '\t' || cp == '\r') cp = ' ';
        if (cp == '\n') {
            while (w > 0 && n2[w - 1] == ' ') w--;
            if (w > 0 && n2[w - 1] != '\n') n2[w++] = '\n';
            prev_space = 1;
        } else if (cp == ' ') {
            if (!prev_space && w > 0) n2[w++] = ' ';
            prev_space = 1;
        } else {
            memcpy(n2 + w, utf8_text + i, (size_t)sl);
            w += (size_t)sl;
            prev_space = 0;
        }
        i += (size_t)sl;
    }
    while (w > 0 && (n2[w - 1] == ' ' || n2[w - 1] == '\n')) w--;
    n2[w] = 0;
    return w;
}

static int g_page_anchor = -1, g_start_indent;
void layout_set_page_anchor(int off) { g_page_anchor = off; }
void layout_set_start_indent(int on) { g_start_indent = on; }

size_t layout_normal_len(const char *t) {
    char *n = malloc(strlen(t) + 8);
    if (!n) return 0;
    size_t w = layout_normalise(t, n, NULL);
    free(n);
    return w;
}

char *layout_normal_text(const char *t) {
    char *n = malloc(strlen(t) + 8);
    if (n) layout_normalise(t, n, NULL);
    return n;
}

/* A page opening at line a must not leave a heading above it with under two lines of its text. */
static int keep_with_heading(const Lines *l, int a, int end, int seg) {
    int text = 0, k = a - 1;
    while (k >= seg && text < 2) {
        if (l->flags[k] & LINE_HEAD) break;
        if (!(l->flags[k] & LINE_SPACER)) text++;
        k--;
    }
    if (k < seg || text >= 2) return a;
    int need = 2 - text;
    while (need > 0 && a < end - 1) { if (!(l->flags[a] & LINE_SPACER)) need--; a++; }
    return a;
}

/* Refill lines seg..J from the bottom up, in place of the pages they were given going forward. */
static void fill_backward(Layout *L, const Lines *l, int J, int seg, int page_h, int line_h) {
    int idx_j = 0, idx_s = 0;
    for (int p = 0; p < L->npages; p++) {
        if (L->page_first[p] <= J) idx_j = p;
        if (L->page_first[p] <= seg) idx_s = p;
    }
    J = L->page_first[idx_j];
    seg = L->page_first[idx_s];
    if (J <= seg) return;
    int *b = malloc(sizeof(int) * (size_t)(J - seg + 1));
    if (!b) return;
    int nb = 0, end = J, y = 0, pending = 0, fill = 0;
    for (int i = J - 1; i >= seg; i--) {
        int h = l->h[i];
        if (l->flags[i] & LINE_SPACER) { if (y > 0) pending += h; continue; }
        if (y > 0 && y + pending + h > page_h) {
            int a = keep_with_heading(l, i + 1, end, seg);
            fill = y;
            b[nb++] = a;
            end = a;
            y = 0; pending = 0;
            i = a;      /* lines the heading took come back round, on to the page above */
            continue;
        }
        y += pending + h;
        pending = 0;
    }
    if (y > 0 || !nb) { b[nb++] = seg; fill = y; }
    int tail = L->npages - idx_j;
    memmove(L->page_first + idx_s + nb, L->page_first + idx_j, sizeof(int) * (size_t)tail);
    for (int k = 0; k < nb; k++) L->page_first[idx_s + k] = b[nb - 1 - k];
    L->npages = idx_s + nb + tail;
    free(b);
    if (page_h - fill >= line_h && L->page_first[idx_s] == seg) {
        L->short_page = idx_s;
        L->short_chapter = seg > 0 ||
            (l->n > 1 && (l->flags[0] & LINE_SPACER) && (l->flags[1] & LINE_BREAK));
    }
}

int layout_build(Layout *L, const char *utf8_text, int width_px, int page_h, int line_h) {
    memset(L, 0, sizeof *L);
    L->short_page = -1;
    size_t len = strlen(utf8_text);
    char *n2 = (char *)malloc(len + 8);
    if (!n2) return -1;
    size_t w = layout_normalise(utf8_text, n2, L);
    L->cjk_region = sh_detect_region(n2, w);
    sh_set_region(L->cjk_region);
    L->urdu = sh_detect_urdu(n2, w);
    sh_set_urdu(L->urdu);

    Lines l; memset(&l, 0, sizeof l);
    l.cap = 1024;
    l.off = malloc(sizeof(int) * l.cap); l.len = malloc(sizeof(int) * l.cap);
    l.h = malloc(sizeof(int) * l.cap); l.img = malloc(sizeof(int) * l.cap);
    l.flags = malloc(l.cap);
    LayoutChapter *toc = 0, *heads = 0;
    int ntoc = 0, nheads = 0;
    if (!l.off || !l.len || !l.h || !l.img || !l.flags) goto fail;

    int indent = F()->px * 13 / 10, body_face = cur_face;
    int want_indent = g_start_indent;
    size_t pos = 0;
    while (pos < w) {
        size_t pend = pos;
        while (pend < w && n2[pend] != '\n') pend++;
        unsigned char k = (unsigned char)n2[pos];

        if (k == 17) {
            /* A fixed page occupies exactly one screen, independent of font and margins. */
            if (!emit_line(&l,(int)pos,width_px,page_h,l.n,LINE_IMAGE)) goto fail;
        } else if (k == 3) {
            add_chapter(&toc, &ntoc, l.n, n2 + pos + 1, pend - pos - 1);
        } else if (k == 1) {
            int im = -1, iw = 0, ih = 0;
            sscanf(n2 + pos + 1, "%d %d %d", &im, &iw, &ih);
            if (im >= 0 && iw > 0 && ih > 0) {
                /* fit, never enlarge */
                int avail_h = page_h - line_h, dw = iw, dh = ih;
                if (dw > width_px) { dh = (int)((long long)dh * width_px / dw); dw = width_px; }
                if (dh > avail_h)  { dw = (int)((long long)dw * avail_h / dh); dh = avail_h; }
                if (dw < 1) dw = 1;
                if (dh < 1) dh = 1;
                if (!emit_line(&l, (int)pos, 0, line_h / 2, -1, LINE_SPACER)) goto fail;
                if (!emit_line(&l, (int)pos, dw, dh, im, LINE_IMAGE)) goto fail;
                if (!emit_line(&l, (int)pos, 0, line_h / 2, -1, LINE_SPACER)) goto fail;
                want_indent = 0;
            }
        } else if (k == 2 || k == 4) {
            int start = l.n;
            ink_font_select(FACE_TITLE);
            int hl = F()->px * 13 / 10;
            ink_font_select(body_face);
            if (!emit_line(&l, (int)pos, 0, line_h, -1, LINE_SPACER)) goto fail;
            ink_font_select(FACE_TITLE);
            int ok = wrap_block(&l, n2, pos + 1, pend, width_px, 0, hl, LINE_HEAD | LINE_END,
                                k == 2 ? LINE_BREAK : 0);
            ink_font_select(body_face);
            if (!ok) goto fail;
            if (!emit_line(&l, (int)pend, 0, line_h / 2, -1, LINE_SPACER)) goto fail;
            if (k == 2) add_chapter(&heads, &nheads, start, n2 + pos + 1, pend - pos - 1);
            want_indent = 0;
        } else if (pend > pos) {
            if (!wrap_block(&l, n2, pos, pend, width_px, want_indent ? indent : 0, line_h, 0, 0)) goto fail;
            want_indent = 1;
        }
        pos = pend + 1;
    }

    /* Build pages by height. A spacer at the top of a page is dropped when drawn;
     * a heading keeps at least two lines of text after it. */
    L->page_first = malloc(sizeof(int) * (l.n + 1));
    if (!L->page_first) goto fail;
    {
        int y = 0, np = 0, body = 0;    /* body: this page has more than headings on it */
        int anchor = -1, seg = 0, anchor_chapter = 0;
        for (int i = 0; i < l.n; i++) {
            int h = l.h[i];
            if (np == 0) { L->page_first[np++] = i; y = 0; }
            int brk = 0;
            /* a chapter starts a page, but a run of headings stays together */
            int chapter = (l.flags[i] & LINE_SPACER) && i + 1 < l.n && (l.flags[i + 1] & LINE_BREAK) && y > 0 && body;
            if (chapter) {
                brk = 1;
                if (g_page_anchor >= 0 && g_page_anchor <= l.off[i]) anchor_chapter = anchor < 0;
                else seg = i;
            }
            if (g_page_anchor >= 0 && anchor < 0 && g_page_anchor <= l.off[i]) { brk = 1; anchor = i; }
            if (y + h > page_h) brk = 1;
            if ((l.flags[i] & LINE_HEAD) && y + h + 2 * line_h > page_h) brk = 1;
            /* a spacer that would end a page just disappears into the page break */
            if (brk && y > 0) { L->page_first[np++] = i; y = 0; body = 0; }
            if (y == 0 && (l.flags[i] & LINE_SPACER)) continue;
            if (!(l.flags[i] & (LINE_SPACER | LINE_HEAD))) body = 1;
            y += h;
        }
        L->npages = np ? np : 1;
        if (!np) L->page_first[0] = 0;
        /* a chapter landing there already ends the one before where it naturally ends */
        if (anchor > 0 && !anchor_chapter) fill_backward(L, &l, anchor, seg, page_h, line_h);
    }

    L->text = n2; L->text_len = w;
    L->line_off = l.off; L->line_len = l.len; L->line_h = l.h; L->line_img = l.img;
    L->line_flags = l.flags; L->nlines = l.n;
    L->width_px = width_px;
    L->indent_px = indent;
    {   /* a right-to-left book turns its pages the other way */
        long r = 0, o = 0;
        int lim = w > 300000 ? 300000 : (int)w;
        for (int i = 0; i < lim; ) {
            if ((unsigned char)n2[i] < 0x41) { i++; continue; }
            unsigned cp = sh_next(n2, lim, &i);
            if (sh_is_rtl_cp(cp)) r++; else if (sh_is_word(cp)) o++;
        }
        L->rtl = r > o;
    }
    /* the book's own contents if it has a real one, else its headings */
    if (ntoc >= 2) {
        L->chapters = toc; L->nchapters = ntoc;
        for (int i = 0; i < nheads; i++) free(heads[i].title);
        free(heads);
    } else {
        L->chapters = heads; L->nchapters = nheads;
        for (int i = 0; i < ntoc; i++) free(toc[i].title);
        free(toc);
    }
    return l.n;
fail:
    free(L->runs); free(n2); free(l.off); free(l.len); free(l.h); free(l.img); free(l.flags);
    for (int i = 0; i < ntoc; i++) free(toc[i].title);
    for (int i = 0; i < nheads; i++) free(heads[i].title);
    free(toc); free(heads); free(L->page_first);
    memset(L, 0, sizeof *L);
    return -1;
}

int layout_page_count(const Layout *L) { return L->npages; }

int layout_offset_of_page(const Layout *L, int page) {
    if (!L->nlines) return 0;
    if (page < 0) page = 0;
    if (page >= L->npages) page = L->npages - 1;
    return L->line_off[L->page_first[page]];
}

int layout_page_of_line(const Layout *L, int line) {
    int lo = 0, hi = L->npages - 1;
    if (hi < 0) return 0;
    while (lo < hi) {
        int m = (lo + hi + 1) / 2;
        if (L->page_first[m] <= line) lo = m; else hi = m - 1;
    }
    return lo;
}

int layout_page_for_offset(const Layout *L, int off) {
    if (!L->nlines) return 0;
    int lo = 0, hi = L->nlines - 1;
    while (lo < hi) {
        int m = (lo + hi + 1) / 2;
        if (L->line_off[m] <= off) lo = m; else hi = m - 1;
    }
    return layout_page_of_line(L, lo);
}

static int page_end(const Layout *L, int page) {
    return page + 1 < L->npages ? L->page_first[page + 1] : L->nlines;
}

int layout_page_has_image(const Layout *L, int page) {
    if (page < 0 || page >= L->npages || !L->nlines) return 0;
    for (int i = L->page_first[page]; i < page_end(L, page); i++)
        if (L->line_flags[i] & LINE_IMAGE) return 1;
    return 0;
}

int layout_chapter_of_page(const Layout *L, int page) {
    int found = -1;
    for (int i = 0; i < L->nchapters; i++) {
        if (layout_page_of_line(L, L->chapters[i].line) <= page) found = i;
        else break;
    }
    return found;
}

static int g_justify = 1;
void layout_set_justify(int on) { g_justify = on; }

static const LayoutMark *g_marks; static int g_nmarks;
void layout_set_marks(const LayoutMark *m, int n) { g_marks = m; g_nmarks = n; }

/* A line's glyphs in screen order with final positions: justified unless it ends a paragraph or would
 * look gappy, and right-aligned in a right-to-left paragraph. x is the left of the text column. */
static int line_glyphs(const Layout *L, int i, int x, ShGlyph **out) {
    unsigned char f = L->line_flags[i];
    int avail = L->width_px, width = 0, rtl = (f & LINE_RTL) != 0;
    if (f & LINE_INDENT) avail -= L->indent_px;
    ShGlyph *g;
    const char *tx = L->text + L->line_off[i];
    int txn = L->line_len[i];
    char *withhy = 0;
    if (f & LINE_HYPHEN) {
        /* Armenian has its own */
        int k = txn;
        while (k > 0 && ((unsigned char)tx[k - 1] & 0xC0) == 0x80) k--;
        int at = k > 0 ? k - 1 : 0;
        unsigned lastcp = txn > 0 ? sh_next(tx, txn, &at) : 0;
        const char *h = lastcp >= 0x530 && lastcp < 0x590 ? "\xD6\x8A" : "-";
        size_t hl = strlen(h);
        withhy = malloc((size_t)txn + hl + 1);
        if (withhy) { memcpy(withhy, tx, (size_t)txn); memcpy(withhy + txn, h, hl + 1); tx = withhy; txn += (int)hl; }
    }
    int n = sh_shape(tx, txn, rtl, F()->px, &g, &width);
    free(withhy);
    int opps = 0, last_vis = n - 1;
    while (last_vis >= 0 && !g[last_vis].adv) last_vis--;
    for (int k = 0; k < last_vis; k++) if (g[k].opp) opps++;
    int per = 0, rem = 0;
    if (g_justify && !(f & LINE_END) && opps > 0 && avail > width) {
        int extra = avail - width;
        if (extra / opps <= F()->px * 2 / 3) { per = extra / opps; rem = extra % opps; }
    }
    int total = per * opps + rem;
    int x0 = rtl ? x + avail - width - total : x + (f & LINE_INDENT ? L->indent_px : 0);
    int add = 0;
    for (int k = 0; k < n; k++) {
        g[k].x += x0 + add;
        if (k < last_vis && g[k].opp) {
            int e = per + (rem > 0 ? 1 : 0);
            if (rem > 0) rem--;
            add += e;
            g[k].adv += e;
        }
    }
    *out = g;
    return n;
}

static InlineRun inline_at(const Layout *L, int off) {
    int a=0, b=L->nruns;
    while (a<b) {
        int mid=a+(b-a)/2;
        if (L->runs[mid].off<=off) a=mid+1; else b=mid;
    }
    return a ? L->runs[a-1] : (InlineRun){0};
}

int layout_link(const Layout *L, int off) {
    if (off<0 || (size_t)off>=L->text_len) return -1;
    uint64_t id=inline_at(L,off).link;
    if (id) for (int i=0;i<L->nruns;i++)
        if (L->runs[i].anchor==id) return L->runs[i].off;
    return -1;
}

static void draw_line(Surface *s, const Layout *L, int i, int x, int y, uint32_t color) {
    ShGlyph *g;
    int off0 = L->line_off[i], len0 = L->line_len[i];
    int n = line_glyphs(L, i, x, &g);
    /* backgrounds first, so ink sits on top */
    for (int m = 0; m < g_nmarks; m++) {
        int a = g_marks[m].off, b = a + g_marks[m].len;
        if (b <= off0 || a >= off0 + len0) continue;
        for (int k = 0; k < n; k++) {
            int c = off0 + g[k].cluster;
            if (c < a || c >= b || !g[k].adv) continue;
            int gap = 0;    /* close the rounding gap to the next glyph */
            if (k + 1 < n && g[k + 1].x > g[k].x + g[k].adv) gap = g[k + 1].x - g[k].x - g[k].adv;
            surf_fill(s, g[k].x, y, g[k].adv + gap, L->line_h[i], g_marks[m].color);
        }
    }
    g_cov_on = g_weight > 0;
    for (int k = 0; k < n; k++) {
        InlineRun r=inline_at(L,off0+g[k].cluster);
        g_italic=r.style & 2;
        draw_shaped(s,0,y,&g[k],color);
        if (r.style & 1) draw_shaped(s,1,y,&g[k],color);
        if (r.link) surf_hline(s,g[k].x,y+F()->ascent+3,g[k].adv,color);
    }
    g_italic=0;
    g_cov_on = 0;
}

int layout_hit(const Layout *L, int page, int x, int y, int sx, int sy) {
    if (page < 0 || page >= L->npages || !L->nlines) return -1;
    sh_set_region(L->cjk_region);
    sh_set_urdu(L->urdu);
    int yy = y, body = cur_face, found = -1;
    for (int i = L->page_first[page]; i < page_end(L, page); i++) {
        unsigned char f = L->line_flags[i];
        if (f & LINE_SPACER) { if (yy > y) yy += L->line_h[i]; continue; }
        if (sy >= yy && sy < yy + L->line_h[i] && !(f & LINE_IMAGE)) {
            if (f & LINE_HEAD) ink_font_select(FACE_TITLE);
            ShGlyph *g;
            int n = L->line_len[i] > 0 ? line_glyphs(L, i, x, &g) : 0, last = -1;
            for (int k = 0; k < n; k++) {
                if (!g[k].adv) continue;
                if (last < 0 && sx < g[k].x) { last = k; break; }
                last = k;
                if (sx < g[k].x + g[k].adv) break;
            }
            if (last >= 0) found = L->line_off[i] + g[last].cluster;
            ink_font_select(body);
            return found;
        }
        yy += L->line_h[i];
    }
    return -1;
}

static int char_start(const Layout *L, int i) {
    while (i > 0 && ((unsigned char)L->text[i] & 0xC0) == 0x80) i--;
    return i;
}

static unsigned char_at(const Layout *L, int i) {
    if (i < 0 || (size_t)i >= L->text_len) return 0;
    int k = i;
    return sh_next(L->text, (int)L->text_len, &k);
}

static int char_before(const Layout *L, int i) { return i > 0 ? char_start(L, i - 1) : -1; }
static int char_after(const Layout *L, int i) { int k = i; sh_next(L->text, (int)L->text_len, &k); return k; }

static int is_han(unsigned c) { return sh_is_ideograph(c) && !(c >= 0x3040 && c <= 0x30FF); }

/* Words, in any script. Chinese and Japanese don't space their words: a Han character stands alone
 * and a selection grows from it, and a kana run is one unit. */
void layout_word_at(const Layout *L, int off, int *start, int *end) {
    *start = *end = -1;
    if (off < 0 || (size_t)off >= L->text_len) return;
    off = char_start(L, off);
    unsigned c0 = char_at(L, off);
    if (!sh_is_word(c0)) return;
    int a = off, b = char_after(L, off);
    if (is_han(c0)) {
        while ((size_t)b < L->text_len && sh_is_mark(char_at(L, b))) b = char_after(L, b);
        *start = a; *end = b;
        return;
    }
    #define APOS(c) ((c) == '\'' || (c) == 0x2019)
    for (;;) {
        int p = char_before(L, a);
        if (p < 0) break;
        unsigned c = char_at(L, p);
        if (is_han(c)) break;
        if (sh_is_word(c)) { a = p; continue; }
        int pp = char_before(L, p);
        if (APOS(c) && pp >= 0 && sh_is_word(char_at(L, pp)) && !is_han(char_at(L, pp))) { a = pp; continue; }
        break;
    }
    while ((size_t)b < L->text_len) {
        unsigned c = char_at(L, b);
        if (is_han(c)) break;
        if (sh_is_word(c)) { b = char_after(L, b); continue; }
        int nx = char_after(L, b);
        if (APOS(c) && (size_t)nx < L->text_len && sh_is_word(char_at(L, nx)) && !is_han(char_at(L, nx))) { b = nx; continue; }
        break;
    }
    *start = a; *end = b;
}

int layout_chunks(const Layout *L, int target, int *starts, int max) {
    int n = 0;
    if (!L->text || !L->text_len || max < 1) return 0;
    starts[n++] = 0;
    int last = 0;
    for (size_t i = 0; i < L->text_len && n < max; i++) {
        if (L->text[i] != '\n') continue;
        if ((int)i + 1 - last >= target) { last = (int)i + 1; starts[n++] = last; }
    }
    return n;
}

void cp1252_to_utf8(const char *in, size_t n, char *out, size_t cap) {
    size_t w = 0;
    if (!cap) return;
    for (int i = 0; (size_t)i < n && in[i] && w + 5 < cap; ) {
        unsigned c = sh_next(in, (int)n, &i);
        if (!c) break;
        if (c < 0x80) out[w++] = (char)c;
        else if (c < 0x800) { out[w++] = (char)(0xC0 | c >> 6); out[w++] = (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { out[w++] = (char)(0xE0 | c >> 12); out[w++] = (char)(0x80 | (c >> 6 & 63)); out[w++] = (char)(0x80 | (c & 63)); }
        else { out[w++] = (char)(0xF0 | c >> 18); out[w++] = (char)(0x80 | (c >> 12 & 63)); out[w++] = (char)(0x80 | (c >> 6 & 63)); out[w++] = (char)(0x80 | (c & 63)); }
    }
    out[w] = 0;
}

int layout_render_page(Surface *s, const Layout *L, int page, int x, int y, uint32_t color,
                       LayoutImageFn fn, void *ctx) {
    if (page < 0 || page >= L->npages || !L->nlines) return -1;
    sh_set_region(L->cjk_region);
    sh_set_urdu(L->urdu);
    int yy = y, drew = 0, body = cur_face;
    for (int i = L->page_first[page]; i < page_end(L, page); i++) {
        unsigned char f = L->line_flags[i];
        if (f & LINE_SPACER) { if (yy > y) yy += L->line_h[i]; continue; }
        if (f & LINE_IMAGE) {
            if (fn) fn(ctx, s, L->line_img[i], x + (L->width_px - L->line_len[i]) / 2, yy, L->line_len[i], L->line_h[i]);
        } else if (f & LINE_HEAD) {
            ink_font_select(FACE_TITLE);
            draw_line(s, L, i, x, yy, color);
            ink_font_select(body);
        } else {
            draw_line(s, L, i, x, yy, color);
        }
        yy += L->line_h[i];
        drew++;
    }
    return drew;
}
