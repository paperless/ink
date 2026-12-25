/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ui.h"
#include "logos.h"
#include "ico_ids.h"
#include "kb.h"
#include "script.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------- colorful mode ---------- */

int ui_battery_action(int percent,int charging) {
    if (charging || percent<0 || percent>10) return 0;
    return percent<=2 ? 2 : 1;
}

/* ---------- interface language ---------- */

#include "i18n_data.h"

static int g_lang;
int ui_lang_count(void) { return I18N_NLANGS; }
const char *ui_lang_tag(int i) { return i >= 0 && i < I18N_NLANGS ? i18n_langs[i].tag : ""; }
const char *ui_lang_name(int i) { return i >= 0 && i < I18N_NLANGS ? i18n_langs[i].name : ""; }
int ui_lang_missing(int i) { return i >= 0 && i < I18N_NLANGS ? i18n_langs[i].missing : 0; }
int ui_lang(void) { return g_lang; }
int ui_label_count(void) { return I18N_NKEYS; }
const char *ui_label_key(int i) { return i >= 0 && i < I18N_NKEYS ? i18n_keys[i] : ""; }
void ui_set_lang(int i) { g_lang = i >= 0 && i < I18N_NLANGS ? i : 0; }
int ui_lang_find(const char *tag) {
    for (int i = 0; tag && i < I18N_NLANGS; i++) if (!strcmp(tag, i18n_langs[i].tag)) return i;
    return -1;
}

/* Translate interface text where it's used, never the book or keyboard input. Text that is already a
 * translation comes back as it is, so translating twice is harmless. */
const char *ui_label(const char *text) {
    if (!g_lang || !text || !*text) return text;
    uintptr_t p = (uintptr_t)text, pool = (uintptr_t)i18n_pool;
    if (p >= pool && p < pool + sizeof i18n_pool) return text;
    int lo = 0, hi = I18N_NKEYS - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2, c = strcmp(text, i18n_keys[m]);
        if (!c) return i18n_at[g_lang][m] ? i18n_pool + i18n_at[g_lang][m] : text;
        if (c < 0) hi = m - 1; else lo = m + 1;
    }
    return text;
}

static int g_fun = 0;
void ui_set_colorful(int on) { g_fun = on; }
int  ui_colorful(void) { return g_fun; }

/* Saturated and fairly dark: Kaleido colour is muted, and pale hues wash out. */
#define NRAINBOW 7
static const uint32_t RAINBOW[NRAINBOW] = {
    UI_RGB(0xD6, 0x1F, 0x3A), UI_RGB(0xEE, 0x6A, 0x10), UI_RGB(0xD9, 0xA0, 0x00),
    UI_RGB(0x1F, 0x9A, 0x4E), UI_RGB(0x0E, 0x93, 0xA8), UI_RGB(0x24, 0x5F, 0xDB),
    UI_RGB(0x8A, 0x35, 0xC9),
};
static const uint32_t PASTEL[NRAINBOW] = {
    UI_RGB(0xF9, 0xD5, 0xDA), UI_RGB(0xFC, 0xE0, 0xC8), UI_RGB(0xF8, 0xEC, 0xB8),
    UI_RGB(0xCF, 0xEE, 0xD6), UI_RGB(0xC8, 0xEC, 0xF0), UI_RGB(0xD2, 0xDF, 0xFA),
    UI_RGB(0xE6, 0xD5, 0xF6),
};
/* in colorful mode, the i-th colour of the rainbow; otherwise the normal one */
static uint32_t C(int i, uint32_t normal) {
    return g_fun ? RAINBOW[((i % NRAINBOW) + NRAINBOW) % NRAINBOW] : normal;
}
static uint32_t P(int i, uint32_t normal) {
    return g_fun ? PASTEL[((i % NRAINBOW) + NRAINBOW) % NRAINBOW] : normal;
}

/* The book being read runs right to left: its progress runs that way too. */
static int g_reader_rtl = 0;
void ui_set_reader_rtl(int on) { g_reader_rtl = on; }

/* ---------- type helpers ---------- */

/* Urdu in Nastaliq, wherever its text turns up. A keyboard says outright, because a few typed letters
 * can't tell Urdu from Persian. */
static int g_urdu_force = -1;
static void urdu_style(const char *t) {
    if (g_urdu_force >= 0) { sh_set_urdu(g_urdu_force); return; }
    if (!ink_is_unicode(t)) return;
    sh_set_urdu(sh_detect_urdu(t, strlen(t)));
    /* Han in an interface in Japanese takes Japanese forms, whatever the book on screen uses. The keyboard sets its own. */
    if (i18n_langs[g_lang].region >= 0)
        for (const unsigned char *p = (const unsigned char *)t; *p; p++)
            if (*p >= 0xE3 && *p <= 0xED) { sh_set_region(i18n_langs[g_lang].region); break; }
}

static int T(Surface *s, int face, int x, int y, const char *t, uint32_t c) {
    urdu_style(t);
    int old = ink_font_current();
    ink_font_select(face);
    int w = draw_text(s, x, y, t, c);
    ink_font_select(old);
    return w;
}

static int TW(int face, const char *t) {
    urdu_style(t);
    int old = ink_font_current();
    ink_font_select(face);
    int w = text_width(t);
    ink_font_select(old);
    return w;
}

static void TC(Surface *s, int face, int cx, int y, const char *t, uint32_t c) {
    T(s, face, cx - TW(face, t) / 2, y, t, c);
}

/* letter by letter through the rainbow when colorful; plain otherwise */
static int TR(Surface *s, int face, int x, int y, const char *t, uint32_t c) {
    if (!g_fun || ink_is_unicode(t)) return T(s, face, x, y, t, c);
    int pen = x, n = 0;
    char one[2] = { 0, 0 };
    for (; *t; t++) {
        one[0] = *t;
        pen += T(s, face, pen, y, one, *t == ' ' ? c : RAINBOW[n % NRAINBOW]);
        if (*t != ' ') n++;
    }
    return pen - x;
}

static void TRC(Surface *s, int face, int cx, int y, const char *t, uint32_t c) {
    TR(s, face, cx - TW(face, t) / 2, y, t, c);
}

static void TE(Surface *s, int face, int x, int y, const char *t, int max, uint32_t c);
static int face_h(int face);

/* A label centred on a button of a fixed width. Translations run longer than English: a smaller face when it
 * doesn't fit, and an ellipsis as the last resort, never over the next button. */
static void TCM(Surface *s, int face, int cx, int y, const char *t, int max, uint32_t c) {
    if (TW(face, t) <= max) { TC(s, face, cx, y, t, c); return; }
    int dy = (face_h(face) - face_h(FACE_SMALL)) / 2;
    if (TW(FACE_SMALL, t) <= max) TC(s, FACE_SMALL, cx, y + dy, t, c);
    else TE(s, FACE_SMALL, cx - max / 2, y + dy, t, max, c);
}

static void TE(Surface *s, int face, int x, int y, const char *t, int max, uint32_t c) {
    urdu_style(t);
    int old = ink_font_current();
    ink_font_select(face);
    draw_text_ellipsis(s, x, y, t, max, c);
    ink_font_select(old);
}

static int face_h(int face) {
    int old = ink_font_current();
    ink_font_select(face);
    int h = ink_line_height();
    ink_font_select(old);
    return h;
}

/* Word wrap into at most max_lines; returns the y below the block. */
static int wrap(Surface *s, int face, int x, int y, int w, const char *t, uint32_t c,
                int max_lines, int centre) {
    urdu_style(t);
    int old = ink_font_current();
    ink_font_select(face);
    int lh = ink_line_height();
    char line[256];
    const char *p = t;
    if (ink_is_unicode(t)) {
        /* whatever script it's in: its own line breaking, and its own side of the box */
        int rtl = ink_text_rtl(t), remain = (int)strlen(t);
        char *buf = malloc((size_t)remain + 1);
        int need = ink_font_px() * (sh_urdu() ? 215 : 145) / 100;
        if (buf && lh < need) lh = need;
        if (sh_urdu()) y += ink_font_px() * 45 / 100;    /* Nastaliq rises well above the line: clear what's over it */
        for (int n = 0; buf && remain > 0 && n < max_lines; n++) {
            int next = 0, use = ink_next_line(p, remain, w, &next);
            if (next <= 0) break;
            int last_allowed = n == max_lines - 1 && next < remain;
            if (last_allowed) {
                draw_text_ellipsis(s, x, y, p, w, c);
            } else {
                memcpy(buf, p, (size_t)use); buf[use] = 0;
                int lw = text_width(buf);
                draw_text(s, centre ? x + (w - lw) / 2 : rtl ? x + w - lw : x, y, buf, c);
            }
            y += lh;
            p += next; remain -= next;
            while (remain > 0 && *p == ' ') { p++; remain--; }
        }
        free(buf);
        ink_font_select(old);
        return y;
    }
    for (int n = 0; *p && n < max_lines; n++) {
        int len = 0, brk = 0;
        while (p[len] && len < 255) {
            char tmp[256];
            memcpy(tmp, p, len + 1); tmp[len + 1] = 0;
            if (text_width(tmp) > w) break;
            if (p[len] == ' ') brk = len;
            len++;
        }
        int done = !p[len];
        int use = done ? len : (brk ? brk : (len ? len : 1));
        memcpy(line, p, use); line[use] = 0;
        if (n == max_lines - 1 && !done) {
            snprintf(line, sizeof line, "%s", p);
            int x0 = x;
            draw_text_ellipsis(s, x0, y, line, w, c);
        } else {
            int x0 = centre ? x + (w - text_width(line)) / 2 : x;
            draw_text(s, x0, y, line, c);
        }
        y += lh;
        p += use;
        while (*p == ' ') p++;
    }
    ink_font_select(old);
    return y;
}

/* ---------- shared chrome ---------- */

int ui_in_menu_zone(int sy) { return sy < UI_ZONE; }
int ui_reader_hold_hit(int sy) { return sy < UI_H - UI_READ_FOOT; }

static void status(Surface *s, const UiStatus *st) {
    if (!st) return;
    int y = 44, x = UI_W - UI_MX;
    char b[32];
    if (st->battery >= 0) {
        snprintf(b, sizeof b, "%d%%", st->battery);
        int w = TW(FACE_SMALL, b);
        T(s, FACE_SMALL, x - w, y, b, COL_MUTED);
        x -= w + 34;
        draw_icon_scaled(s, st->charging ? ICO_BOLT : (st->battery < 20 ? ICO_BATT_LOW : ICO_BATTERY),
                         x, y + 18, st->charging ? 28 : 24,
                         st->battery < 20 && !st->charging ? COL_ACCENT : C(3, COL_MUTED));
        x -= 58;
    }
    /* Connected or not, the icon stays. There's no slashed glyph in the free icon set,
     * so draw one: a paper-coloured halo first, so the stroke reads across the arcs. */
    draw_icon_scaled(s, ICO_WIFI, x, y + 18, 26, st->wifi ? C(5, COL_MUTED) : COL_MUTED);
    if (!st->wifi) {
        int cy = y + 18;
        for (int d = -16; d <= 16; d++) {
            surf_fill(s, x + d - 3, cy + d + 1, 3, 3, COL_PAPER);    /* halo on one side only */
            surf_disc_aa(s, x + d, cy + d, 1, C(0, COL_MUTED));
        }
    }
    x -= 40;
    if (st->clock[0]) {
        int w = TW(FACE_SMALL, st->clock);
        T(s, FACE_SMALL, x - w, y, st->clock, COL_MUTED);
    }
}

/* A big serif title in the quiet top fifth. */
static void masthead(Surface *s, const char *title, const char *sub, const UiStatus *st) {
    status(s, st);
    if (TW(FACE_DISPLAY,title)>UI_W-2*UI_MX) TE(s,FACE_TITLE,UI_MX,110,title,UI_W-2*UI_MX,COL_INK);
    else TR(s, FACE_DISPLAY, UI_MX - 4, 74, title, COL_INK);
    if (sub && *sub) TE(s, FACE_SMALL, UI_MX, 216, sub, UI_W - 2 * UI_MX, COL_MUTED);
    if (g_fun) {
        int w = (UI_W - 2 * UI_MX) / NRAINBOW;
        for (int i = 0; i < NRAINBOW; i++)
            surf_fill(s, UI_MX + i * w, UI_ZONE - 5, i == NRAINBOW - 1 ? UI_W - 2 * UI_MX - i * w : w, 5, RAINBOW[i]);
    } else surf_fill(s, UI_MX, UI_ZONE - 2, UI_W - 2 * UI_MX, 2, COL_INK);
}

/* the edge of a sheet: a firm rule, then a soft shadow onto what is beneath */
static void sheet_edge(Surface *s, int h) {
    surf_fill(s, 0, h - 3, UI_W, 3, COL_INK);
    if (g_fun)
        for (int i = 0; i < NRAINBOW; i++)
            surf_fill(s, i * UI_W / NRAINBOW, h - 8, UI_W / NRAINBOW + 1, 8, RAINBOW[i]);
    static const int fall[] = { 90, 62, 42, 28, 18, 10, 5 };
    for (int i = 0; i < 7; i++)
        surf_shade(s, 0, h + i * 2, UI_W, 2, fall[i], COL_INK);
}

static void close_x(Surface *s) { draw_icon_scaled(s, ICO_CLOSE, UI_W - 70, 58, 40, C(0, COL_INK)); }

/* ---------- home ---------- */

int ui_read_mx = 76;

static const char *g_home_note = 0;
void ui_home_filter(const char *note) { g_home_note = note; }

#define HOME_SEARCH_CX (UI_W - UI_MX - 34)
#define HOME_SEARCH_CY 140

int ui_home_search_hit(int sx, int sy) {
    return sx >= HOME_SEARCH_CX - 80 && sy >= HOME_SEARCH_CY - 56 && sy < UI_ZONE - 20;
}

static void home_search_icon(Surface *s) {
    if (g_home_note) surf_disc_aa(s, HOME_SEARCH_CX, HOME_SEARCH_CY, 52, P(5, COL_FILL));
    draw_icon_scaled(s, ICO_SEARCH, HOME_SEARCH_CX, HOME_SEARCH_CY, 62, C(5, COL_INK));
}

#define LS_FIELD_Y 28
#define LS_FIELD_H 104
#define LS_CHIP_Y  158
#define LS_CHIP_H  92
void ui_lib_search(Surface *s, const char *buf, const char *const *sorts, int nsorts, int sort, int shift, int caps, int sym) {
    surf_fill(s, 0, 0, UI_W, UI_ZONE, COL_PAPER);
    sheet_edge(s, UI_ZONE);
    int fw = UI_W - 2 * UI_MX, th = face_h(FACE_UI);
    surf_rrect(s, UI_MX, LS_FIELD_Y, fw, LS_FIELD_H, 18, COL_INK);
    surf_rrect(s, UI_MX + 3, LS_FIELD_Y + 3, fw - 6, LS_FIELD_H - 6, 15, COL_PAPER);
    draw_icon_scaled(s, ICO_SEARCH, UI_MX + 50, LS_FIELD_Y + LS_FIELD_H / 2, 40, C(5, COL_MUTED));
    int tx = UI_MX + 92, avail = fw - 130, ty = LS_FIELD_Y + (LS_FIELD_H - th) / 2;
    char *txt = utf8_to_ascii(buf, 0);
    const char *show = txt ? txt : "";
    int w = TW(FACE_UI, show);
    while (w > avail && *show) { show++; w = TW(FACE_UI, show); }
    if (*show) T(s, FACE_UI, tx, ty, show, COL_INK);
    else T(s, FACE_UI, tx + 8, ty, L("Title or author"), COL_MUTED);
    surf_fill(s, tx + w + 3, LS_FIELD_Y + 26, 3, LS_FIELD_H - 52, COL_INK);
    free(txt);
    int gap = 12, cw = (fw - (nsorts - 1) * gap) / nsorts, sh = face_h(FACE_SMALL);
    for (int i = 0; i < nsorts; i++) {
        int x = UI_MX + i * (cw + gap), on = i == sort;
        surf_rrect(s, x, LS_CHIP_Y, cw, LS_CHIP_H - 14, 39, on ? C(i * 2 + 1, COL_INK) : COL_KEY2);
        TC(s, FACE_SMALL, x + cw / 2, LS_CHIP_Y + (LS_CHIP_H - 14 - sh) / 2, ui_label(sorts[i]), on ? COL_PAPER : COL_INK);
    }
    /* solid behind the keys: the second row of covers mustn't show through the gaps */
    surf_fill(s, 0, UI_LS_KEYS_Y, UI_W, UI_H - UI_LS_KEYS_Y, COL_PAPER);
    surf_fill(s, 0, UI_LS_KEYS_Y, UI_W, 2, COL_INK);
    ui_keys(s, shift, caps, sym);
}

int ui_lib_search_hit(int sx, int sy, int nsorts) {
    if (sy < LS_CHIP_Y - 16 || sy >= UI_ZONE) return -1;
    int fw = UI_W - 2 * UI_MX, i = (sx - UI_MX) * nsorts / fw;
    return i < 0 ? 0 : i >= nsorts ? nsorts - 1 : i;
}

void ui_home(Surface *s, int count, int page, int pages, const UiStatus *st) {
    char sub[120];
    snprintf(sub, sizeof sub, count==1 ? L("%d book") : L("%d books"), count);
    if (g_home_note) snprintf(sub, sizeof sub, "%s", g_home_note);
    if (count || g_home_note) home_search_icon(s);
    masthead(s, L("Library"), sub, st);
    if (st && st->syncing) {
        /* quiet, and level with the title's x-height */
        int x = UI_MX + TW(FACE_DISPLAY, L("Library")) + 34, cy = 138, h = face_h(FACE_SMALL);
        draw_icon_scaled(s, ICO_REFRESH, x + 14, cy, 28, C(5, COL_MUTED));
        T(s, FACE_SMALL, x + 40, cy - h / 2, L("Syncing"), COL_MUTED);
    }
    char view[160];
    if (pages>1) snprintf(view,sizeof view,L("View   \xB7   %d of %d"),page+1,pages);
    else snprintf(view,sizeof view,"%s",L("Library options"));
    TC(s,FACE_SMALL,UI_W/2,UI_FOOT_Y+28,view,COL_INK);
    if (!count && g_home_note) {
        wrap(s, FACE_UI, UI_MX, UI_GRID_Y(0) + 160, UI_W - 2 * UI_MX, L("No books match that search."), COL_MUTED, 3, 1);
        return;
    }
    if (!count) {
        /* an empty shelf, drawn: it waits for books, with one small one leaning on the bracket */
        int cx = UI_W / 2, shelf_y = UI_H / 2 - 40, w = 560, x0 = cx - w / 2;
        surf_rrect(s, x0, shelf_y, w, 16, 6, C(1, COL_INK));
        surf_fill(s, x0 + 50, shelf_y + 16, 14, 46, C(1, COL_MUTED));
        surf_fill(s, x0 + w - 64, shelf_y + 16, 14, 46, C(1, COL_MUTED));
        /* ghosts of the books to come */
        static const int hx[] = { 150, 196, 238, 292, 332 }, hh[] = { 190, 220, 170, 210, 180 }, hw[] = { 38, 34, 46, 32, 40 };
        for (int i = 0; i < 5; i++) {
            int bx = x0 + hx[i], by = shelf_y - hh[i];
            uint32_t ghost = g_fun ? PASTEL[i] : UI_RGB(0xEE, 0xEE, 0xEE);
            surf_rrect(s, bx, by, hw[i], hh[i], 4, ghost);
        }
        /* the one small book, tipped against the last ghost */
        int bx = x0 + 410, bh = 170, bw = 44;
        for (int i = 0; i < bh; i++) {
            int lean = (bh - i) * 34 / bh;
            surf_fill(s, bx + lean, shelf_y - i - 1, bw, 1, C(5, COL_INK));
        }
        for (int i = 124; i < 138; i++) surf_fill(s, bx + (bh - i) * 34 / bh + 8, shelf_y - i - 1, bw - 16, 1, COL_PAPER);
        TRC(s, FACE_TITLE, cx, shelf_y + 92, L("Your library is empty"), COL_INK);
        wrap(s, FACE_UI, UI_MX + 40, shelf_y + 190, UI_W - 2 * UI_MX - 80,
             L("Connect over USB from Settings and copy books across."),
             COL_MUTED, 3, 1);
        return;
    }
    if (pages > 1) {
        int y = UI_FOOT_Y + 28, h = face_h(FACE_SMALL);
        if (page > 0) draw_icon_scaled(s, ICO_CHEV_L, UI_MX + 30, y + h / 2, 38, C(page + 5, COL_INK));
        if (page + 1 < pages) draw_icon_scaled(s, ICO_CHEV_R, UI_W - UI_MX - 30, y + h / 2, 38, C(page, COL_INK));
    }
}

static uint32_t tint_for(const char *t) {
    static const uint32_t tints[] = {
        UI_RGB(0xE8, 0xDF, 0xD0), UI_RGB(0xD8, 0xE2, 0xDA), UI_RGB(0xD9, 0xDF, 0xE9),
        UI_RGB(0xEA, 0xDB, 0xD6), UI_RGB(0xE4, 0xE0, 0xEA)
    };
    unsigned h = 0;
    while (*t) h = h * 31 + (unsigned char)*t++;
    return tints[h % 5];
}

void ui_cover(Surface *s, int cell, const unsigned char *rgb, int w, int h,
              int progress, const char *title, const char *author) {
    int x = UI_GRID_X(cell % UI_GRID_COLS), y = UI_GRID_Y(cell / UI_GRID_COLS);
    int ox, oy, cw, ch;
    if (rgb) {
        cw = w; ch = h;
        ox = x + (UI_COVER_W - w) / 2;
        oy = y + UI_COVER_H - h;        /* books stand on a common shelf line */
    } else {
        cw = UI_COVER_W; ch = UI_COVER_H; ox = x; oy = y;
    }
    if (rgb) {
        blit_rgb(s, ox, oy, rgb, w, h);
        surf_rect(s, ox, oy, cw, ch, UI_RGB(0xB0, 0xB0, 0xB0));
    } else {
        surf_fill(s, ox, oy, cw, ch, tint_for(title ? title : ""));
        surf_rect(s, ox, oy, cw, ch, UI_RGB(0xB0, 0xB0, 0xB0));
        int yy = wrap(s, FACE_STRONG, ox + 24, oy + 36, cw - 48, title ? title : "", C(cell + 5, COL_INK), 6, 0);
        if (author && *author) wrap(s, FACE_SMALL, ox + 24, yy + 16, cw - 48, author, COL_MUTED, 3, 0);
    }
    if (progress >= 0) {
        int by = y + UI_COVER_H + 18, bw = UI_COVER_W;
        surf_rrect(s, x, by, bw, 6, 3, P(cell * 2, COL_HAIR));
        int f = bw * progress / 1000;
        if (f > 6) surf_rrect(s, x, by, f, 6, 3, C(cell * 2, COL_INK));
    }
}

void ui_book_row(Surface *s, int row, const char *title, const char *author, const char *detail, int favourite) {
    int y=UI_GRID_Y(0)+row*UI_BOOK_ROW;
    int x=UI_MX+(favourite ? 50 : 0);
    if (favourite) draw_icon_scaled(s,ICO_CHECK,UI_MX+18,y+47,32,COL_ACCENT);
    TE(s,FACE_STRONG,x,y+20,title,UI_W-UI_MX-x,COL_INK);
    int dx=UI_W-UI_MX-TW(FACE_SMALL,detail);
    TE(s,FACE_SMALL,x,y+84,author,dx-30-x,COL_MUTED);
    T(s,FACE_SMALL,dx,y+84,detail,COL_MUTED);
    surf_hline(s,UI_MX,y+UI_BOOK_ROW-1,UI_W-2*UI_MX,COL_HAIR);
}

int ui_library_hit(int x,int y,int list) {
    if (y>=UI_FOOT_Y && x>=UI_W/3 && x<=UI_W*2/3) return HOME_OPTIONS;
    if (!list || y>=UI_FOOT_Y) return ui_home_hit(x,y);
    if (y<UI_GRID_Y(0)) return HOME_NONE;
    int row=(y-UI_GRID_Y(0))/UI_BOOK_ROW;
    return row<6 ? row : HOME_NONE;
}

int ui_home_hit(int sx, int sy) {
    if (sy >= UI_FOOT_Y) {
        if (sx < UI_W / 3) return HOME_PREV;
        if (sx > UI_W * 2 / 3) return HOME_NEXT;
        return HOME_NONE;
    }
    if (sy < UI_GRID_Y(0) - 24) return HOME_NONE;
    /* gaps belong to the nearest book: a slightly-off tap still opens it */
    int c = (sx - UI_MX + UI_GRID_GX / 2) / (UI_COVER_W + UI_GRID_GX);
    int r = (sy - UI_GRID_Y(0) + 24) / UI_GRID_STEP;
    if (sx < UI_MX - UI_GRID_GX / 2 || c < 0 || c >= UI_GRID_COLS || r < 0 || r >= UI_GRID_ROWS)
        return HOME_NONE;
    return r * UI_GRID_COLS + c;
}

/* ---------- reader ---------- */

void ui_reader(Surface *s, const Layout *L, int page, const char *title, LayoutImageFn fn, void *ctx,
               int footer_page, int footer_pages, const char *view_chip) {
    if (title && *title) {
        int tw = TW(FACE_SMALL, title), max = UI_W - 2 * UI_READ_MX;
        TE(s, FACE_SMALL, tw < max ? (UI_W - tw) / 2 : UI_READ_MX, 36, title, max, COL_MUTED);
    }
    layout_render_page(s, L, page, UI_READ_MX, UI_READ_T, COL_INK, fn, ctx);

    /* footer_pages < 0: translated, so the book's total isn't what this reader will turn. Sparkles
     * instead of a number we can't know. */
    int unknown = footer_pages < 0, pages = unknown ? -footer_pages : footer_pages;
    page = footer_page;
    char foot[100];
    int y = UI_H - 66;
    if (unknown) {
        snprintf(foot, sizeof foot, L("%d of"), page + 1);
        int ix = UI_W - UI_READ_MX - 19;
        draw_icon_scaled(s, ICO_SPARKLES, ix, y + face_h(FACE_SMALL) / 2, 34, C(5, COL_MUTED));
        T(s, FACE_SMALL, ix - 31 - TW(FACE_SMALL, foot), y, foot, COL_MUTED);
    } else {
        snprintf(foot, sizeof foot, L("%d of %d"), page + 1, pages);
        T(s, FACE_SMALL, UI_W - UI_READ_MX - TW(FACE_SMALL, foot), y, foot, COL_MUTED);
    }
    int pct = pages > 1 ? (page + 1) * 100 / pages : 100;
    snprintf(foot, sizeof foot, "%d%%", pct);
    T(s, FACE_SMALL, UI_READ_MX, y, foot, COL_MUTED);
    if (view_chip) {
        int w = TW(FACE_SMALL, view_chip) + 72, x = (UI_W - w) / 2, py = UI_H - 80;
        surf_rrect(s, x, py, w, 52, 26, P(5, COL_FILL));
        draw_icon_scaled(s, ICO_REFRESH, x + 28, py + 26, 22, C(5, COL_MUTED));
        T(s, FACE_SMALL, x + 50, py + (52 - face_h(FACE_SMALL)) / 2, view_chip, COL_INK);
    }
    int barx = UI_READ_MX, barw = UI_W - 2 * UI_READ_MX, bary = UI_H - 22;
    surf_fill(s, barx, bary, barw, 2, COL_HAIR);
    if (g_fun) {
        int fw = barw * pct / 100;
        for (int xx = 0; xx < fw; xx++)
            surf_fill(s, g_reader_rtl ? barx + barw - 1 - xx : barx + xx, bary - 1, 1, 4, RAINBOW[xx * NRAINBOW / barw]);
    } else surf_fill(s, g_reader_rtl ? barx + barw - barw * pct / 100 : barx, bary, barw * pct / 100, 2, COL_INK);
}

int ui_view_chip_hit(int sx, int sy) {
    return sy >= UI_H - UI_READ_FOOT && sx >= UI_W / 3 && sx < UI_W * 2 / 3;
}

/* ---------- top sheet ---------- */

void ui_menu(Surface *s, const char *title, int active, int in_book) {
    surf_fill(s, 0, 0, UI_W, UI_ZONE, COL_PAPER);
    sheet_edge(s, UI_ZONE);
    TE(s, FACE_STRONG, UI_MX, 34, title && *title ? title : "ink", UI_W - UI_MX - 170, COL_INK);
    close_x(s);

    static const struct { int icon; const char *label; } tile[MENU_TILES] = {
        { ICO_HOME, N_("Library") }, { ICO_BRIGHT, N_("Light") }, { ICO_FONT, N_("Text") },
        { ICO_WIFI, N_("Wi-Fi") }, { ICO_SETTINGS, N_("Settings") },
    };
    for (int i = 0; i < MENU_TILES; i++) {
        int x = UI_MENU_TILE_X(i), w = UI_MENU_TILE_W, cx = x + w / 2;
        int book_tile = in_book && i == 3;
        int h = UI_ZONE - UI_MENU_TILE_Y - 18;
        if (MENU_HOME + i == active) surf_rrect(s, x + 8, UI_MENU_TILE_Y, w - 16, h, 18, P(i * 3 / 2, COL_FILL));
        draw_icon_scaled(s, book_tile ? ICO_LIST : tile[i].icon, cx, UI_MENU_TILE_Y + 58, 54, C(i * 3 / 2, COL_INK));
        TCM(s, FACE_SMALL, cx, UI_MENU_TILE_Y + 104, book_tile ? L("Go to") : ui_label(tile[i].label), UI_MENU_TILE_W - 8, COL_INK);
    }
}

int ui_menu_hit(int sx, int sy) {
    if (sy >= UI_ZONE) return MENU_DISMISS;
    if (sy < UI_MENU_TILE_Y) return sx >= UI_W - 140 ? MENU_CLOSE : MENU_DISMISS;
    int i = (sx - UI_MENU_TILE_X(0)) / UI_MENU_TILE_W;
    if (sx < UI_MENU_TILE_X(0) || i >= MENU_TILES) return MENU_DISMISS;
    return MENU_HOME + i;
}

/* ---------- slider ---------- */

void ui_slider(Surface *s, const char *title, const char *value, int frac, int ticks,
               int icon_lo, int icon_hi) {
    surf_fill(s, 0, 0, UI_W, UI_SLIDER_H, COL_PAPER);
    sheet_edge(s, UI_SLIDER_H);
    T(s, FACE_STRONG, UI_MX, 34, title, COL_INK);
    close_x(s);
    TRC(s, FACE_TITLE, UI_W / 2, 100, value, COL_INK);

    int y = UI_SLIDER_TRACK_Y, x0 = UI_SLIDER_TRACK_X, w = UI_SLIDER_TRACK_W;
    int pos = x0 + w * frac / 1000;
    draw_icon_scaled(s, icon_lo, x0 - 66, y, 30, C(1, COL_MUTED));
    draw_icon_scaled(s, icon_hi, x0 + w + 66, y, 50, C(0, COL_INK));
    surf_rrect(s, x0, y - 5, w, 10, 5, COL_HAIR);
    if (g_fun) {
        for (int xx = x0; xx < pos; xx++) surf_fill(s, xx, y - 5, 1, 10, RAINBOW[(xx - x0) * NRAINBOW / (w + 1)]);
    } else if (pos > x0 + 10) surf_rrect(s, x0, y - 5, pos - x0, 10, 5, COL_INK);
    if (ticks > 1)
        for (int i = 0; i < ticks; i++) {
            int tx = x0 + w * i / (ticks - 1);
            surf_disc_aa(s, tx, y, 9, tx <= pos ? C(i, COL_INK) : COL_HAIR);
        }
    surf_disc_aa(s, pos, y, 32, g_fun ? RAINBOW[(pos - x0) * NRAINBOW / (w + 1)] : COL_INK);
    surf_disc_aa(s, pos, y, 26, COL_PAPER);
}

int ui_slider_hit(int sx, int sy) {
    if (sy >= UI_SLIDER_H) return SLIDER_CLOSE;
    if (sy < 120 && sx >= UI_W - 140) return SLIDER_CLOSE;
    if (sy >= UI_SLIDER_TRACK_Y - 80 && sy <= UI_SLIDER_TRACK_Y + 80 &&
        sx >= UI_SLIDER_TRACK_X - 60 && sx <= UI_SLIDER_TRACK_X + UI_SLIDER_TRACK_W + 60)
        return SLIDER_TRACK;
    return SLIDER_KEEP;
}

int ui_slider_frac(int sx) {
    int v = (sx - UI_SLIDER_TRACK_X) * 1000 / UI_SLIDER_TRACK_W;
    return v < 0 ? 0 : v > 1000 ? 1000 : v;
}

/* ---------- text sheet ---------- */

void ui_text_sheet(Surface *s, const char *value, int frac, int ticks, const char *typeface, const char *spacing,
                   const char *margin, const char *weight, const char *justify, const char *hyphen) {
    ui_slider(s, L("Text"), value, frac, ticks, ICO_FONT, ICO_FONT);
    /* the page behind ui_slider's edge is painted over: this sheet is simply taller */
    surf_fill(s, 0, UI_SLIDER_H - 8, UI_W, UI_TEXT_H - UI_SLIDER_H + 8, COL_PAPER);
    sheet_edge(s, UI_TEXT_H);
    surf_hline(s, UI_MX, UI_SLIDER_H - 4, UI_W - 2 * UI_MX, COL_HAIR);
    int th = face_h(FACE_UI), vh = face_h(FACE_SMALL);
    static const char *const labels[UI_TEXT_ROWS] = { N_("Font"), N_("Line spacing"), N_("Margins"), N_("Text weight"), N_("Justified text"), N_("Hyphenation") };
    const char *values[UI_TEXT_ROWS] = { typeface, spacing, margin, weight, justify, hyphen };
    for (int i = 0; i < UI_TEXT_ROWS; i++) {
        int y = UI_SLIDER_H + UI_TEXT_ROW_H * i + UI_TEXT_ROW_H / 2;
        T(s, FACE_UI, UI_MX, y - th / 2, ui_label(labels[i]), COL_INK);
        if (i) values[i]=ui_label(values[i]);
        int w = TW(FACE_SMALL, values[i]);
        T(s, FACE_SMALL, UI_W - UI_MX - 44 - w, y - vh / 2, values[i], COL_MUTED);
        draw_icon_scaled(s, ICO_CHEV_R, UI_W - UI_MX - 10, y, 24, COL_MUTED);
        if (i < UI_TEXT_ROWS - 1) surf_hline(s, UI_MX, y + UI_TEXT_ROW_H / 2 - 1, UI_W - 2 * UI_MX, COL_HAIR);
    }
}

int ui_text_sheet_hit(int sx, int sy) {
    if (sy >= UI_TEXT_H) return TEXT_CLOSE;
    if (sy < 120 && sx >= UI_W - 140) return TEXT_CLOSE;
    if (sy >= UI_SLIDER_H) {
        static const int rows[UI_TEXT_ROWS] = { TEXT_TYPEFACE, TEXT_SPACING, TEXT_MARGIN, TEXT_WEIGHT, TEXT_JUSTIFY, TEXT_HYPHEN };
        return rows[(sy - UI_SLIDER_H) / UI_TEXT_ROW_H];
    }
    if (ui_slider_hit(sx, sy) == SLIDER_TRACK) return TEXT_TRACK;
    return TEXT_KEEP;
}

/* ---------- word card ---------- */

/* A centred button label. A leading * means this uses AI, and draws sparkles beside the words. */
static void button_label(Surface *s, int cx, int y, const char *l, int max, uint32_t col) {
    if (*l != '*') { TCM(s, FACE_UI, cx, y, l, max, col); return; }
    l++;
    int iw = 34, gap = 12, face = TW(FACE_UI, l) + iw + gap <= max ? FACE_UI : FACE_SMALL;
    int w = TW(face, l), dy = (face_h(FACE_UI) - face_h(face)) / 2;
    if (w > max - iw - gap) w = max - iw - gap;
    int x = cx - (w + iw + gap) / 2;
    draw_icon_scaled(s, ICO_SPARKLES, x + iw / 2, y + face_h(FACE_UI) / 2, 32, col);
    TE(s, face, x + iw + gap, y + dy, l, w, col);
}

/* A heading beside the close button, on the side its script starts from. */
static void title_line(Surface *s, int face, int y, const char *t) {
    int max = UI_W - UI_MX - 170, w = TW(face, t);
    int x = ink_is_unicode(t) && ink_text_rtl(t) && w < max ? UI_MX + max - w : UI_MX;
    TE(s, face, x, y, t, max, COL_INK);
}

/* With nothing to say below the word, the card is only as tall as its buttons. */
static int g_card_y = UI_CARD_Y;

void ui_card(Surface *s, const char *title, const char *body, const char *a, const char *b, const char *c,
             const char *link) {
    link=ui_label(link);
    int empty = !body || !*body;
    int y0 = g_card_y = empty ? UI_H - 360 : UI_CARD_Y;
    static const int fall[] = { 90, 62, 42, 28, 18, 10, 5 };
    for (int i = 0; i < 7; i++) surf_shade(s, 0, y0 - (i + 1) * 2, UI_W, 2, fall[i], COL_INK);
    surf_fill(s, 0, y0, UI_W, UI_H - y0, COL_PAPER);
    surf_fill(s, 0, y0, UI_W, 3, COL_INK);
    title_line(s, FACE_TITLE, y0 + 24, title);
    draw_icon_scaled(s, ICO_CLOSE, UI_W - 70, y0 + 56, 40, C(0, COL_INK));
    if (!empty) wrap(s, FACE_SMALL, UI_MX, y0 + 112, UI_W - 2 * UI_MX, body, COL_INK, link ? 6 : 7, 0);
    int by = UI_H - 160, bh = 124, gap = 16, n = c ? 3 : 2, h = face_h(FACE_UI);
    int bw = (UI_W - 2 * UI_MX - (n - 1) * gap) / n;
    const char *lab[3] = { ui_label(a), ui_label(b), ui_label(c) };
    for (int i = 0; i < n; i++) {
        int x = UI_MX + i * (bw + gap), primary = i == n - 1;
        if (!lab[i] || !*lab[i]) continue;
        surf_rrect(s, x, by, bw, bh, 18, primary ? C(5, COL_INK) : P(i * 2 + 2, COL_FILL));
        button_label(s, x + bw / 2, by + (bh - h) / 2, lab[i], bw - 24, primary ? COL_PAPER : COL_INK);
    }
    if (link) {
        int ly = by - 66, tw = TW(FACE_SMALL, link);
        T(s, FACE_SMALL, UI_MX, ly, link, C(5, COL_INK));
        surf_fill(s, UI_MX, ly + face_h(FACE_SMALL) + 1, tw, 2, C(5, COL_MUTED));
    }
}

int ui_card_hit(int sx, int sy, int has_c, int has_link) {
    if (sy < g_card_y) return CARD_CLOSE;
    if (sy < g_card_y + 100 && sx >= UI_W - 140) return CARD_CLOSE;
    if (sy >= UI_H - 172) {
        if (has_c) return sx < UI_W / 3 ? CARD_A : sx < UI_W * 2 / 3 ? CARD_B : CARD_C;
        return sx < UI_W / 2 ? CARD_A : CARD_B;
    }
    if (has_link && sy >= UI_H - 250 && sx < UI_W / 2) return CARD_LINK;
    return CARD_KEEP;
}

void ui_fixlib(Surface *s, const UiFixRow *rows, int n, int first, const UiStatus *st) {
    char sub[120];
    snprintf(sub, sizeof sub, n == 1 ? L("%d suggested fix") : L("%d suggested fixes"), n);
    masthead(s, L("Fix my library"), sub, st);
    int th = face_h(FACE_UI), vh = face_h(FACE_SMALL);
    for (int r = 0; r < UI_FIX_PER && first + r < n; r++) {
        int y = UI_LIST_Y + r * UI_ROW_H, tot = th + vh + 2;
        int ty = y + (UI_ROW_H - tot) / 2;
        TE(s, FACE_UI, UI_MX, ty, rows[first + r].fresh, UI_W - 2 * UI_MX, COL_INK);
        TE(s, FACE_SMALL, UI_MX, ty + th + 2, rows[first + r].old, UI_W - 2 * UI_MX, COL_MUTED);
        if (r < UI_FIX_PER - 1 && first + r + 1 < n) surf_hline(s, UI_MX, y + UI_ROW_H - 1, UI_W - 2 * UI_MX, COL_HAIR);
    }
    int cy = UI_FOOT_Y + 54, h = face_h(FACE_UI);
    TC(s, FACE_UI, UI_W / 4, cy - h / 2, L("Cancel"), COL_MUTED);
    TC(s, FACE_STRONG, UI_W * 3 / 4, cy - face_h(FACE_STRONG) / 2, L("Apply"), COL_INK);
}

int ui_fixlib_hit(int sx, int sy) {
    if (sy < UI_FOOT_Y) return FIX_NONE;
    return sx < UI_W / 2 ? FIX_CANCEL : FIX_APPLY;
}

void ui_explain(Surface *s, const char *title, const char *quote, const char *text, const UiStatus *st) {
    masthead(s, title, quote, st);
    draw_icon_scaled(s, ICO_SPARKLES, UI_MX + TW(FACE_DISPLAY, title) + 44, 130, 50, C(5, COL_INK));
    if (text && *text) {
        /* the model's paragraphs, each wrapped */
        char buf[4096];
        snprintf(buf, sizeof buf, "%s", text);
        int y = UI_LIST_Y + 24, face = strlen(text) > 780 ? FACE_SMALL : FACE_UI;      /* all of it on one screen */
        for (char *p = strtok(buf, "\n"); p && y < UI_FOOT_Y - 40; p = strtok(0, "\n")) {
            int left = (UI_FOOT_Y - y) / face_h(face);
            y = wrap(s, face, UI_MX, y, UI_W - 2 * UI_MX, p, COL_INK, left, 0) + 14;
        }
    } else {
        wrap(s, FACE_UI, UI_MX, UI_H / 2 - 40, UI_W - 2 * UI_MX, L("Thinking\x85"), COL_MUTED, 1, 1);
    }
    int cy = UI_FOOT_Y + 54, h = face_h(FACE_UI);
    TC(s, FACE_UI, UI_W / 2, cy - h / 2, title && !strcmp(title,L("Synopsis")) ? L("Back to book") : L("Back to reading"), COL_INK);
}

/* ---------- light ---------- */

#define COL_WARM UI_RGB(0xE0, 0x8A, 0x20)

void ui_light(Surface *s, int bright, int warm, int auto_on) {
    surf_fill(s, 0, 0, UI_W, UI_LIGHT_H, COL_PAPER);
    sheet_edge(s, UI_LIGHT_H);
    T(s, FACE_STRONG, UI_MX, 34, L("Light"), COL_INK);
    close_x(s);

    int x0 = UI_SLIDER_TRACK_X, w = UI_SLIDER_TRACK_W;
    char b[120];

    /* brightness */
    int y = UI_LIGHT_TRACK1_Y;
    T(s, FACE_SMALL, UI_MX, y - 76, L("Brightness"), COL_MUTED);
    snprintf(b, sizeof b, "%d%%", bright);
    T(s, FACE_SMALL, UI_W - UI_MX - TW(FACE_SMALL, b), y - 76, b, COL_INK);
    int pos = x0 + w * bright / 100;
    draw_icon_scaled(s, ICO_BRIGHT, x0 - 66, y, 28, C(1, COL_MUTED));
    draw_icon_scaled(s, ICO_BRIGHT, x0 + w + 66, y, 48, C(0, COL_INK));
    surf_rrect(s, x0, y - 5, w, 10, 5, COL_HAIR);
    if (g_fun) { for (int xx = x0; xx < pos; xx++) surf_fill(s, xx, y - 5, 1, 10, RAINBOW[(xx - x0) * NRAINBOW / (w + 1)]); }
    else if (pos > x0 + 10) surf_rrect(s, x0, y - 5, pos - x0, 10, 5, COL_INK);
    surf_disc_aa(s, pos, y, 32, g_fun ? RAINBOW[(pos - x0) * NRAINBOW / (w + 1)] : COL_INK);
    surf_disc_aa(s, pos, y, 26, COL_PAPER);

    /* natural light */
    y = UI_LIGHT_TRACK2_Y;
    T(s, FACE_SMALL, UI_MX, y - 106, L("Natural light"), COL_MUTED);
    if (auto_on) snprintf(b, sizeof b, "%s", L("Auto, follows the time of day"));
    else snprintf(b, sizeof b, L("Warmth %d of 10"), warm);
    T(s, FACE_SMALL, UI_MX, y - 66, b, auto_on ? COL_MUTED : COL_INK);
    /* the Auto switch */
    int sw = 100, sh = 56, sx = UI_W - UI_MX - sw, sy = y - 104;
    T(s, FACE_SMALL, sx - TW(FACE_SMALL, L("Auto")) - 20, sy + (sh - face_h(FACE_SMALL)) / 2, L("Auto"), COL_INK);
    surf_rrect(s, sx, sy, sw, sh, sh / 2, auto_on ? C(3, COL_INK) : COL_KEY2);
    surf_disc_aa(s, auto_on ? sx + sw - sh / 2 - 1 : sx + sh / 2, sy + sh / 2, sh / 2 - 5, COL_PAPER);

    pos = x0 + w * warm / 10;
    draw_icon_scaled(s, ICO_BRIGHT, x0 - 66, y, 28, COL_MUTED);
    draw_icon_scaled(s, ICO_MOON, x0 + w + 66, y, 40, auto_on ? COL_MUTED : COL_WARM);
    surf_rrect(s, x0, y - 5, w, 10, 5, COL_HAIR);
    if (pos > x0 + 10) surf_rrect(s, x0, y - 5, pos - x0, 10, 5, auto_on ? COL_MUTED : COL_WARM);
    surf_disc_aa(s, pos, y, 32, auto_on ? COL_MUTED : COL_WARM);
    surf_disc_aa(s, pos, y, 26, COL_PAPER);
}

int ui_light_hit(int sx, int sy) {
    if (sy >= UI_LIGHT_H) return LIGHT_CLOSE;
    if (sy < 100 && sx >= UI_W - 140) return LIGHT_CLOSE;
    int sw_top = UI_LIGHT_TRACK2_Y - 116;
    if (sy >= sw_top && sy < sw_top + 76 && sx >= UI_W - UI_MX - 240) return LIGHT_AUTO;
    int in_x = sx >= UI_SLIDER_TRACK_X - 70 && sx <= UI_SLIDER_TRACK_X + UI_SLIDER_TRACK_W + 70;
    if (in_x && sy >= UI_LIGHT_TRACK1_Y - 60 && sy <= UI_LIGHT_TRACK1_Y + 60) return LIGHT_BRIGHT;
    if (in_x && sy >= UI_LIGHT_TRACK2_Y - 50 && sy <= UI_LIGHT_TRACK2_Y + 60) return LIGHT_WARM;
    return LIGHT_KEEP;
}

/* ---------- go to ---------- */

void ui_goto(Surface *s, const char *chapter, int page, int pages, const int *marks, int nmarks,
             int back_page, int bookmarked, const char *estimate, int fixed, int zoom, int rtl) {
    int y0 = UI_GOTO_Y;
    /* a sheet rising from the bottom: shadow upward, then a firm edge */
    static const int fall[] = { 90, 62, 42, 28, 18, 10, 5 };
    for (int i = 0; i < 7; i++) surf_shade(s, 0, y0 - (i + 1) * 2, UI_W, 2, fall[i], COL_INK);
    surf_fill(s, 0, y0, UI_W, UI_H - y0, COL_PAPER);
    surf_fill(s, 0, y0, UI_W, 3, COL_INK);
    if (g_fun)
        for (int i = 0; i < NRAINBOW; i++)
            surf_fill(s, i * UI_W / NRAINBOW, y0, UI_W / NRAINBOW + 1, 8, RAINBOW[i]);

    title_line(s, FACE_STRONG, y0 + 32, chapter && *chapter ? chapter : L("Go to page"));
    draw_icon_scaled(s, ICO_CLOSE, UI_W - 70, y0 + 54, 40, C(0, COL_INK));

    char b[160];
    int pct = pages > 1 ? page * 100 / (pages - 1) : 100;
    snprintf(b, sizeof b, L("Page %d of %d  \xB7  %d%%"), page + 1, pages, pct);
    T(s, FACE_SMALL, UI_MX, y0 + 100, b, COL_MUTED);
    if (back_page >= 0) {
        snprintf(b, sizeof b, L("Back to page %d"), back_page + 1);
        int w = TW(FACE_SMALL, b), bw = w + 76, bx = UI_W - UI_MX - bw, by = y0 + 88;
        surf_rrect(s, bx, by, bw, 62, 31, P(5, COL_FILL));
        draw_icon_scaled(s, ICO_CHEV_L, bx + 30, by + 31, 24, C(5, COL_INK));
        T(s, FACE_SMALL, bx + 52, by + 13, b, COL_INK);
    }

    int ty = UI_GOTO_TRACK_Y, x0 = UI_GOTO_TRACK_X, tw = UI_GOTO_TRACK_W;
    int done = pages > 1 ? (int)((long long)tw * page / (pages - 1)) : 0;
    int pos = g_reader_rtl ? x0 + tw - done : x0 + done;
    surf_rrect(s, x0, ty - 5, tw, 10, 5, COL_HAIR);
    if (g_fun) {
        for (int k = 0; k < done; k++) surf_fill(s, g_reader_rtl ? x0 + tw - 1 - k : x0 + k, ty - 5, 1, 10, RAINBOW[k * NRAINBOW / (tw + 1)]);
    } else if (done > 10) surf_rrect(s, g_reader_rtl ? pos : x0, ty - 5, done, 10, 5, COL_INK);
    for (int i = 0; i < nmarks; i++) {
        int mx = g_reader_rtl ? x0 + tw - tw * marks[i] / 1000 : x0 + tw * marks[i] / 1000;
        surf_fill(s, mx - 1, ty + 12, 2, 14, COL_MUTED);
    }
    surf_disc_aa(s, pos, ty, 32, g_fun ? RAINBOW[done * NRAINBOW / (tw + 1)] : COL_INK);
    surf_disc_aa(s, pos, ty, 26, COL_PAPER);

    int row=y0+290;
    surf_rrect(s,UI_MX,row,430,84,20,P(2,COL_FILL));
    TC(s,FACE_SMALL,UI_MX+215,row+22,bookmarked ? L("Remove bookmark") : L("Bookmark page"),COL_INK);
    if (estimate) TE(s,FACE_SMALL,UI_MX+464,row+22,estimate,UI_W-2*UI_MX-464,COL_MUTED);
    int by = UI_GOTO_BTN_Y, bh = 130, gap = 12, bw = (UI_W - 2 * UI_MX - 4 * gap) / 5;
    static const struct { int icon; const char *label; } B[5] = {
        { ICO_CHEV_L, N_("Previous") }, { ICO_LIST, N_("Contents") }, { ICO_SEARCH, N_("Search") }, { ICO_SPARKLES, N_("AI") }, { ICO_CHEV_R, N_("Next") } };
    int h = face_h(FACE_SMALL);
    for (int i = 0; i < 5; i++) {
        int x = UI_MX + i * (bw + gap);
        surf_rrect(s, x, by, bw, bh, 18, P(i * 2 + 1, COL_FILL));
        /* next is the way the pages go: to the left in a right-to-left book */
        int k = g_reader_rtl && (i == 0 || i == 4) ? 4 - i : i;
        draw_icon_scaled(s, fixed && k==3 ? ICO_ROTATE : k == 0 ? (g_reader_rtl ? ICO_CHEV_R : ICO_CHEV_L) : k == 4 ? (g_reader_rtl ? ICO_CHEV_L : ICO_CHEV_R) : B[k].icon, x + bw / 2, by + 44, 34, C(i * 2 + 1, COL_INK));
        const char *label=B[k].label;
        if (fixed && k==1) label=N_("Bookmarks");
        if (fixed && k==2) label=zoom==0?N_("Fit width"):zoom==1?N_("Zoom 2x"):N_("Fit page");
        if (fixed && k==3) label=rtl?N_("Right to left"):N_("Left to right");
        TCM(s, FACE_SMALL, x + bw / 2, by + 78 + (34 - h) / 2, ui_label(label), bw - 8, COL_INK);
    }
}

int ui_goto_hit(int sx, int sy, int has_back) {
    if (sy < UI_GOTO_Y) return GOTO_CLOSE;
    if (sy < UI_GOTO_Y + 84 && sx >= UI_W - 140) return GOTO_CLOSE;
    if (has_back && sy >= UI_GOTO_Y + 76 && sy < UI_GOTO_TRACK_Y - 42 && sx >= UI_W / 2) return GOTO_BACK;
    if (sy >= UI_GOTO_TRACK_Y - 56 && sy <= UI_GOTO_TRACK_Y + 62) return GOTO_TRACK;
    if (sy>=UI_GOTO_Y+280 && sy<UI_GOTO_Y+388 && sx<UI_W/2) return GOTO_MARK;
    if (sy >= UI_GOTO_BTN_Y - 12 && sy < UI_GOTO_BTN_Y + 142) {
        if (sx < UI_W / 5) return g_reader_rtl ? GOTO_NEXT : GOTO_PREV;
        if (sx < UI_W * 2 / 5) return GOTO_CONTENTS;
        if (sx < UI_W * 3 / 5) return GOTO_SEARCH;
        if (sx < UI_W * 4 / 5) return GOTO_AI;
        return g_reader_rtl ? GOTO_PREV : GOTO_NEXT;
    }
    return GOTO_KEEP;
}

int ui_goto_frac(int sx) {
    int v = (sx - UI_GOTO_TRACK_X) * 1000 / UI_GOTO_TRACK_W;
    v = v < 0 ? 0 : v > 1000 ? 1000 : v;
    return g_reader_rtl ? 1000 - v : v;
}

/* ---------- contents ---------- */

/* A title and its page number, the far way round when the title reads right to left. */
static void list_row(Surface *s, int face, int ty, int py, const char *title, const char *pg, int pw, int gap, uint32_t c) {
    int rtl = ink_is_unicode(title) && ink_text_rtl(title);
    int max = UI_W - 2 * UI_MX - pw - gap, w = TW(face, title);
    TE(s, face, rtl && w < max ? UI_W - UI_MX - w : rtl ? UI_MX + pw + gap : UI_MX, ty, title, max, c);
    T(s, FACE_SMALL, rtl ? UI_MX : UI_W - UI_MX - pw, py, pg, COL_MUTED);
}

void ui_toc(Surface *s, const char *book, const UiTocRow *rows, int n, int first, int current,
            int tab, int nmarks, const UiStatus *st) {
    masthead(s, tab ? L("Notes & bookmarks") : L("Contents"), book, st);
    int th = face_h(FACE_UI), vh = face_h(FACE_SMALL), per = UI_TOC_PER;

    /* tabs: quiet text, an underline says which */
    {
        char b[120];
        snprintf(b,sizeof b,L("Notes & bookmarks (%d)"),nmarks);
        int mid = UI_LIST_Y + UI_ROW_H / 2;
        int x1 = UI_MX + TW(FACE_UI, L("Contents")) + 56;
        T(s, FACE_UI, UI_MX, mid - th / 2, L("Contents"), tab ? COL_MUTED : COL_INK);
        T(s, FACE_UI, x1, mid - th / 2, b, tab ? COL_INK : COL_MUTED);
        int ux = tab ? x1 : UI_MX, uw = tab ? TW(FACE_UI, b) : TW(FACE_UI, L("Contents"));
        surf_fill(s, ux, mid + th / 2 + 4, uw, 3, C(5, COL_INK));
    }

    for (int r = 0; r < per && first + r < n; r++) {
        int i = first + r, y = UI_LIST_Y + (r + 1) * UI_ROW_H, mid = y + UI_ROW_H / 2;
        if (i == current) surf_rrect(s, UI_MX - 16, y + 6, UI_W - 2 * UI_MX + 32, UI_ROW_H - 12, 14, P(i, COL_FILL));
        char pg[16];
        snprintf(pg, sizeof pg, "%d", rows[i].page + 1);
        int pw = TW(FACE_SMALL, pg);
        list_row(s, i == current ? FACE_STRONG : FACE_UI, mid - th / 2, mid - vh / 2, rows[i].title, pg, pw, 40, C(i, COL_INK));
        if (r < per - 1 && first + r + 1 < n && i != current && i + 1 != current)
            surf_hline(s, UI_MX, y + UI_ROW_H - 1, UI_W - 2 * UI_MX, COL_HAIR);
    }
    if (!n) wrap(s, FACE_UI, UI_MX, UI_H / 2 - 40, UI_W - 2 * UI_MX,
                 tab ? L("Open Go to and choose Bookmark page to save a place.")
                     : L("This book has no chapter list. Use the slider on the Go to sheet."), COL_MUTED, 3, 1);
    int cy = UI_FOOT_Y + 54, h = face_h(FACE_UI);
    TC(s, FACE_UI, UI_W / 2, cy - h / 2, L("Back to reading"), COL_INK);
    if (first > 0) draw_icon_scaled(s, ICO_CHEV_L, UI_MX + 30, cy, 38, C(5, COL_INK));
    if (first + per < n) draw_icon_scaled(s, ICO_CHEV_R, UI_W - UI_MX - 30, cy, 38, C(0, COL_INK));
}

int ui_toc_hit(int sx, int sy, int n, int first) {
    if (sy >= UI_FOOT_Y) {
        if (sx < UI_W / 4) return TOC_PREV;
        if (sx > UI_W * 3 / 4) return TOC_NEXT;
        return TOC_BACK;
    }
    int r = ui_list_hit(sy, UI_ROW_H, UI_TOC_PER + 1);
    if (r == 0) return sx < UI_MX + 230 ? TOC_TAB0 : TOC_TAB1;
    if (r < 0 || first + r - 1 >= n) return TOC_NONE;
    return first + r - 1;
}

/* ---------- search results ---------- */

static int collection_cmp(const void *a, const void *b) {
    const UiTocRow *x = a, *y = b;
    return strcmp(x->title, y->title);
}

int ui_collections(UiTocRow *rows, int n) {
    if (n <= 0) return 0;
    qsort(rows, (size_t)n, sizeof *rows, collection_cmp);
    int count = 0;
    for (int i = 0; i < n; i++) {
        const char *name = rows[i].title;
        if (!*name) continue;
        if (count && !strcmp(rows[count-1].title, name)) rows[count-1].page++;
        else rows[count++] = (UiTocRow){name, 0};
    }
    return count;
}

void ui_results(Surface *s, const char *title, const char *sub, const UiTocRow *rows, int n, int first, const char *back, const char *empty, const UiStatus *st) {
    masthead(s, title, sub, st);
    int th = face_h(FACE_UI), vh = face_h(FACE_SMALL), per = UI_RESULTS_PER;
    for (int r = 0; r < per && first + r < n; r++) {
        int i = first + r, y = UI_LIST_Y + r * UI_ROW_H, mid = y + UI_ROW_H / 2;
        char pg[16];
        snprintf(pg, sizeof pg, "%d", rows[i].page + 1);
        int pw = TW(FACE_SMALL, pg);
        list_row(s, FACE_UI, mid - th / 2, mid - vh / 2, rows[i].title, pg, pw, 30, COL_INK);
        if (r < per - 1 && i + 1 < n) surf_hline(s, UI_MX, y + UI_ROW_H - 1, UI_W - 2 * UI_MX, COL_HAIR);
    }
    if (!n) wrap(s, FACE_UI, UI_MX, UI_H / 2 - 40, UI_W - 2 * UI_MX, empty, COL_MUTED, 3, 1);
    int cy = UI_FOOT_Y + 54, h = face_h(FACE_UI);
    TC(s, FACE_UI, UI_W / 2, cy - h / 2, back, COL_INK);
    if (first > 0) draw_icon_scaled(s, ICO_CHEV_L, UI_MX + 30, cy, 38, C(5, COL_INK));
    if (first + per < n) draw_icon_scaled(s, ICO_CHEV_R, UI_W - UI_MX - 30, cy, 38, C(0, COL_INK));
}

int ui_results_hit(int sx, int sy, int n, int first) {
    if (sy >= UI_FOOT_Y) {
        if (sx < UI_W / 4) return TOC_PREV;
        if (sx > UI_W * 3 / 4) return TOC_NEXT;
        return TOC_BACK;
    }
    int r = ui_list_hit(sy, UI_ROW_H, UI_RESULTS_PER);
    if (r < 0 || first + r >= n) return TOC_NONE;
    return first + r;
}

/* ---------- lists ---------- */

int ui_list_hit(int sy, int row_h, int n) {
    if (sy < UI_LIST_Y) return -1;
    int i = (sy - UI_LIST_Y) / row_h;
    return i < n ? i : -1;
}

/* The companies' own marks, in their own colours: orange for Claude, black for OpenAI. */
static void draw_globe(Surface *s, int cx, int cy, int r, uint32_t c);
static void draw_logo(Surface *s, int which, int cx, int cy) {
    const unsigned char *a = ui_logos[which == UI_LOGO_OPENAI ? 1 : 0];
    uint32_t col = which == UI_LOGO_OPENAI ? COL_INK : UI_RGB(0xD9, 0x77, 0x57);
    int x0 = cx - UI_LOGO_SIZE / 2, y0 = cy - UI_LOGO_SIZE / 2;
    for (int y = 0; y < UI_LOGO_SIZE; y++)
        for (int x = 0; x < UI_LOGO_SIZE; x++) {
            int v = a[y * UI_LOGO_SIZE + x];
            if (v) surf_shade(s, x0 + x, y0 + y, 1, 1, v, col);
        }
}

static int g_row_h = UI_ROW_H;
void ui_settings_row_h(int h) { g_row_h = h; }

void ui_settings(Surface *s, const char *title, const char *sub, const UiRow *rows, int n,
                 const char *foot, const UiStatus *st) {
    masthead(s, title, sub, st);
    int th = face_h(FACE_UI), vh = face_h(FACE_SMALL);
    for (int i = 0; i < n; i++) {
        int y = UI_LIST_Y + i * g_row_h, mid = y + g_row_h / 2;
        if (rows[i].icon == UI_ICON_NONE) { }
        else if (rows[i].icon <= UI_LOGO_CLAUDE) draw_logo(s, rows[i].icon, UI_MX + 24, mid);
        else draw_icon_scaled(s, rows[i].icon, UI_MX + 24, mid, 38, C(i, COL_INK));
        T(s, FACE_UI, UI_MX + 84, mid - th / 2, ui_label(rows[i].label), COL_INK);
        int rx = UI_W - UI_MX;
        if (rows[i].chevron) {
            draw_icon_scaled(s, ICO_CHEV_R, rx - 10, mid, 24, C(i, COL_MUTED));
            rx -= 44;
        }
        if (rows[i].value && *rows[i].value) {
            int max = 400, w = TW(FACE_SMALL, rows[i].value);
            if (w > max) w = max;
            TE(s, FACE_SMALL, rx - w, mid - vh / 2, rows[i].value, max, COL_MUTED);
        }
        if (i < n - 1) surf_hline(s, UI_MX + 84, y + g_row_h - 1, UI_W - 2 * UI_MX - 84, COL_HAIR);
    }
    if (foot) TC(s, FACE_SMALL, UI_W / 2, UI_FOOT_Y + 36, ui_label(foot), COL_MUTED);
}

/* ---------- wi-fi ---------- */

void ui_wifi(Surface *s, const UiNet *nets, int n, int enabled, const char *state, const char *empty,
             const UiStatus *st) {
    masthead(s, L("Wi-Fi"), state, st);
    int th = face_h(FACE_UI);
    /* the switch */
    {
        int mid = UI_LIST_Y + UI_WIFI_ROW_H / 2, sw = 100, sh = 56, sx = UI_W - UI_MX - sw;
        T(s, FACE_UI, UI_MX, mid - th / 2, L("Wi-Fi"), COL_INK);
        surf_rrect(s, sx, mid - sh / 2, sw, sh, sh / 2, enabled ? C(3, COL_INK) : COL_KEY2);
        surf_disc_aa(s, enabled ? sx + sw - sh / 2 - 1 : sx + sh / 2, mid, sh / 2 - 5, COL_PAPER);
        surf_fill(s, UI_MX, UI_LIST_Y + UI_WIFI_ROW_H - 2, UI_W - 2 * UI_MX, 2, COL_HAIR);
    }
    if (!enabled) n = 0;
    if (n > UI_WIFI_MAX) n = UI_WIFI_MAX;
    for (int i = 0; i < n; i++) {
        int y = UI_LIST_Y + (i + 1) * UI_WIFI_ROW_H, mid = y + UI_WIFI_ROW_H / 2;
        int x = UI_MX;
        if (nets[i].connected) draw_icon_scaled(s, ICO_CHECK, x + 18, mid, 30, COL_ACCENT);
        x += 60;
        int sw = nets[i].saved && !nets[i].connected ? TW(FACE_SMALL, L("Saved")) + 28 : 0;
        TE(s, FACE_UI, x, mid - th / 2, nets[i].name, UI_W - x - UI_MX - 150 - sw, COL_INK);
        if (sw) T(s, FACE_SMALL, UI_W - UI_MX - 136 - sw + 12, mid - face_h(FACE_SMALL) / 2, L("Saved"), COL_MUTED);
        if (nets[i].secured) draw_icon_scaled(s, ICO_LOCK, UI_W - UI_MX - 112, mid, 28, C(1, COL_MUTED));
        int q = nets[i].rssi > -55 ? 4 : nets[i].rssi > -67 ? 3 : nets[i].rssi > -78 ? 2 : 1;
        for (int b = 0; b < 4; b++) {
            int bh = 10 + b * 7;
            surf_rrect(s, UI_W - UI_MX - 60 + b * 15, mid + 15 - bh, 10, bh, 3, b < q ? C(b + 2, COL_INK) : COL_HAIR);
        }
        if (i < n - 1) surf_hline(s, x, y + UI_WIFI_ROW_H - 1, UI_W - x - UI_MX, COL_HAIR);
    }
    if (!n && empty) wrap(s, FACE_UI, UI_MX, UI_H / 2 - 40, UI_W - 2 * UI_MX, empty, COL_MUTED, 3, 1);
    if (!enabled) return;
    int cy = UI_FOOT_Y + 54;
    int tw = TW(FACE_UI, L("Scan again"));
    draw_icon_scaled(s, ICO_REFRESH, (UI_W - tw) / 2 - 36, cy, 32, C(5, COL_INK));
    T(s, FACE_UI, (UI_W - tw) / 2 + 2, cy - th / 2, L("Scan again"), COL_INK);
}

int ui_wifi_hit(int sy, int n, int enabled) {
    if (enabled && sy >= UI_FOOT_Y) return WIFI_SCAN;
    if (!enabled) n = 0;
    if (n > UI_WIFI_MAX) n = UI_WIFI_MAX;
    int r = ui_list_hit(sy, UI_WIFI_ROW_H, n + 1);
    if (r < 0) return WIFI_NONE;
    return r == 0 ? WIFI_TOGGLE : r - 1;
}

/* ---------- keyboard ---------- */

#define KW 94
#define KG 10
#define SIDE_W 146
/* shift and backspace give way to a long third row */
#define SIDE_OF(n) ((n) >= 10 ? 104 : SIDE_W)
#define KEYS3_X(n) (UI_KB_X0 + SIDE_OF(n) + KG)
#define KEYS3_AVAIL(n) (KB_RIGHT - SIDE_OF(n) - KG - KEYS3_X(n))
#define R4_LAYER_W 130
#define R4_ACCENT_W 110
#define R4_GLOBE_W 100
#define R4_CANCEL_W 170
#define R4_ENTER_W 220
#define KB_RIGHT (UI_W - UI_KB_X0)
#define KB_AVAIL (KB_RIGHT - UI_KB_X0)
#define TOP_Y (UI_KB_Y - UI_KB_STEP)

/* Where a row of n keys goes. Fewer keys keep their size and centre; more keys get narrower, and
 * closer together so the key itself stays as wide as it can. */
static void row_geom(int n, int x0, int avail, int *start, int *pitch, int *gap) {
    int g = n > 10 ? 6 : KG;
    int p = n ? (avail + g) / n : KW + KG;
    if (p > KW + KG) p = KW + KG;
    *pitch = p; *gap = g;
    *start = x0 + (avail - (n * p - g)) / 2;
}

/* The bottom row: drawing and hit-testing read the same numbers. */
typedef struct { int layer_x, accent_x, accent_w, globe_x, globe_w, space_x, space_w, cancel_x, enter_x; } Row4;
static Row4 row4(int has_accents, int globe) {
    Row4 r;
    int x = UI_KB_X0 + R4_LAYER_W + KG;
    r.layer_x = UI_KB_X0;
    r.accent_x = x; r.accent_w = has_accents ? R4_ACCENT_W : 0;
    if (has_accents) x += R4_ACCENT_W + KG;
    r.globe_x = x; r.globe_w = globe ? R4_GLOBE_W : 0;
    if (globe) x += R4_GLOBE_W + KG;
    r.enter_x = KB_RIGHT - R4_ENTER_W;
    r.cancel_x = r.enter_x - KG - R4_CANCEL_W;
    r.space_x = x; r.space_w = r.cancel_x - KG - x;
    return r;
}

/* One size for a whole row of letters: the largest at which all of them fit their keys. -1: each its own. */
static int g_row_face = -1;

static void key(Surface *s, int x, int y, int w, const char *label, int icon, uint32_t bg, uint32_t fg) {
    surf_rrect(s, x, y, w, UI_KB_H, 16, bg);
    if (icon >= 0) draw_icon_scaled(s, icon, x + w / 2, y + UI_KB_H / 2, 42, fg);
    else {
        int n = (int)strlen(label);
        int one = n && sh_grapheme_end(label, 0, n) == n;
        int f = !one ? FACE_UI : g_row_face >= 0 ? g_row_face : FACE_TITLE;
        if (label[0] == 'Z' && label[1] == 'W') f = FACE_SMALL;
        int tw = TW(f, label);
        /* a two-part vowel sign is wider than a narrow key */
        if (tw > w - 2 && f == FACE_TITLE) { f = FACE_UI; tw = TW(f, label); }
        if (tw > w - 2 && f == FACE_UI) { f = FACE_SMALL; tw = TW(f, label); }
        int h = face_h(f);
        T(s, f, x + (w - tw) / 2, y + (UI_KB_H - h) / 2, label, fg);
    }
}

/* A globe, drawn: a ring, the equator, and two meridians. */
static void draw_globe(Surface *s, int cx, int cy, int r, uint32_t c) {
    for (int y = -r - 2; y <= r + 2; y++) {
        int py = cy + y;
        if (py < 0 || py >= s->h) continue;
        uint32_t *row = s->px + (size_t)py * s->stride;
        for (int x = -r - 2; x <= r + 2; x++) {
            int px = cx + x;
            if (px < 0 || px >= s->w) continue;
            int d2 = x * x + y * y, ro = r + 1, ri = r - 2, on = 0;
            if (d2 <= ro * ro && d2 >= ri * ri) on = 1;
            if (d2 < ri * ri) {
                if (abs(y) <= 1 || abs(abs(y) - r / 2) <= 1) on = 1;
                /* an ellipse half as wide as it is tall */
                int e = 4 * x * x + y * y;
                if (e <= ro * ro + r && e >= (r - 3) * (r - 3)) on = 1;
            }
            if (on) row[px] = c;
        }
    }
}

/* The fonts a keyboard's own keys need, whatever text was drawn last. */
static void kb_fonts(int kb) {
    if (kb_region(kb) >= 0) sh_set_region(kb_region(kb));
    g_urdu_force = kb_urdu(kb);
}

int ui_password_eye_hit(int sx, int sy) {
    return sy >= UI_FIELD_Y && sy < UI_FIELD_Y + UI_FIELD_H && sx >= UI_W - UI_MX - 130;
}

/* ---- candidates ---- */

static int g_cand_first;
void ui_kb_cand_rewind(void) { g_cand_first = 0; }

#define CAND_MORE_W 100
/* How many fit from g_cand_first, and where. */
static int cand_row(int *xs, int *ws, int cap) {
    int n = 0, x = UI_KB_X0, limit = KB_RIGHT - CAND_MORE_W - KG;
    for (int i = g_cand_first; i < kb_cand_count() && n < cap; i++) {
        int w = TW(FACE_UI, kb_cand(i)) + 40;
        if (w < 96) w = 96;
        if (x + w > limit && n) break;
        xs[n] = x; ws[n] = w; n++;
        x += w + KG;
    }
    return n;
}

static void row_face(const char *const *k, int n, int w) {
    g_row_face = FACE_TITLE;
    for (int i = 0; i < n; i++) {
        const char *l = kb_label(k[i]);
        int len = (int)strlen(l);
        if (l[0] == 'Z' && l[1] == 'W') continue;
        if (!len || sh_grapheme_end(l, 0, len) != len) continue;
        if (g_row_face == FACE_TITLE && TW(FACE_TITLE, l) > w - 2) g_row_face = FACE_UI;
        if (g_row_face == FACE_UI && TW(FACE_UI, l) > w - 2) g_row_face = FACE_SMALL;
    }
}

static void draw_top_row(Surface *s, int kb, int page, int shift) {
    if (kb_ime(kb) >= KB_IME_PINYIN) {
        int xs[24], ws[24], n = cand_row(xs, ws, 24);
        for (int i = 0; i < n; i++) key(s, xs[i], TOP_Y, ws[i], kb_cand(g_cand_first + i), -1, i == 0 && !g_cand_first ? C(5, COL_INK) : P(i, COL_FILL), i == 0 && !g_cand_first ? COL_PAPER : COL_INK);
        if (kb_cand_count() > g_cand_first + n || g_cand_first)
            key(s, KB_RIGHT - CAND_MORE_W, TOP_Y, CAND_MORE_W, "\xE2\x80\xBA", -1, COL_KEY2, COL_INK);
        return;
    }
    const char *k[KB_MAX_ROW];
    int n = page == 0 ? kb_row(kb, page, shift, -1, k) : 0, x0, pitch, gap;
    row_geom(n, UI_KB_X0, KB_AVAIL, &x0, &pitch, &gap);
    row_face(k, n, pitch - gap);
    for (int i = 0; i < n; i++) key(s, x0 + i * pitch, TOP_Y, pitch - gap, kb_label(k[i]), -1, COL_KEY2, COL_INK);
    g_row_face = -1;
}

void ui_kb_keys(Surface *s, int kb, int shift, int caps, int sym, int globe) {
    const char *k[KB_MAX_ROW];
    int up = kb_has_shift(kb, sym) && (caps || shift), x0, pitch, gap;
    kb_fonts(kb);
    draw_top_row(s, kb, sym, up);
    int y = UI_KB_Y;
    for (int r = 0; r < 2; r++) {
        int n = kb_row(kb, sym, up, r, k);
        row_geom(n, UI_KB_X0, KB_AVAIL, &x0, &pitch, &gap);
        row_face(k, n, pitch - gap);
        for (int i = 0; i < n; i++) key(s, x0 + i * pitch, y, pitch - gap, kb_label(k[i]), -1, P(i + r * 2, COL_FILL), COL_INK);
        g_row_face = -1;
        y += UI_KB_STEP;
    }
    int n = kb_row(kb, sym, up, 2, k), side = SIDE_OF(n);
    if (!kb_has_shift(kb, sym)) key(s, UI_KB_X0, y, side, "", -1, COL_PAPER, COL_INK);
    else key(s, UI_KB_X0, y, side, "", ICO_SHIFT, caps ? COL_INK : COL_KEY2, caps ? COL_PAPER : COL_INK);
    if (shift && !caps && kb_has_shift(kb, sym)) surf_rrect(s, UI_KB_X0 + side / 2 - 20, y + UI_KB_H - 30, 40, 6, 3, COL_INK);
    row_geom(n, KEYS3_X(n), KEYS3_AVAIL(n), &x0, &pitch, &gap);
    row_face(k, n, pitch - gap);
    for (int i = 0; i < n; i++) key(s, x0 + i * pitch, y, pitch - gap, kb_label(k[i]), -1, P(i + 4, COL_FILL), COL_INK);
    g_row_face = -1;
    key(s, KB_RIGHT - side, y, side, "", ICO_BACKSPACE, COL_KEY2, COL_INK);
    y += UI_KB_STEP;
    Row4 r = row4(kb_has_accents(kb), globe);
    g_urdu_force = -1;
    key(s, r.layer_x, y, R4_LAYER_W, sym >= 2 ? "ABC" : sym ? "#+=" : "123", -1, COL_KEY2, COL_INK);
    g_urdu_force = kb_urdu(kb);
    if (r.accent_w) key(s, r.accent_x, y, r.accent_w, kb_accent_label(kb, sym), -1, sym >= 3 ? COL_INK : COL_KEY2, sym >= 3 ? COL_PAPER : COL_INK);
    g_urdu_force = -1;
    if (r.globe_w) {
        surf_rrect(s, r.globe_x, y, r.globe_w, UI_KB_H, 16, COL_KEY2);
        draw_globe(s, r.globe_x + r.globe_w / 2, y + UI_KB_H / 2, 26, COL_INK);
    }
    key(s, r.space_x, y, r.space_w, L("space"), -1, P(4, COL_FILL), COL_MUTED);
    key(s, r.cancel_x, y, R4_CANCEL_W, L("Cancel"), -1, COL_KEY2, COL_INK);
    key(s, r.enter_x, y, R4_ENTER_W, L("Done"), -1, C(5, COL_INK), COL_PAPER);
}

void ui_keys(Surface *s, int shift, int caps, int sym) { ui_kb_keys(s, KB_LATIN, shift, caps, sym, 0); }

/* The text field: one line, keeping its end in view, on the side its script reads from. */
static void field_text(Surface *s, int kb, const char *buf, const char *pre, int fy, int fh, int avail) {
    size_t a = strlen(buf), b = strlen(pre);
    char *t = malloc(a + b + 1);
    if (!t) return;
    memcpy(t, buf, a); memcpy(t + a, pre, b + 1);
    kb_fonts(kb);
    int old = ink_font_current();
    ink_font_select(FACE_UI);
    int th = face_h(FACE_UI), n = (int)(a + b), st = 0, w = 0;
    w = TW(FACE_UI, t);
    while (w > avail && st < n) { st = sh_grapheme_end(t, st, n); w = TW(FACE_UI, t + st); }
    int rtl = sh_first_strong_rtl(t + st, n - st) || (n == st && kb_rtl(kb));
    int left = UI_MX + 30, right = UI_W - UI_MX - 30;
    int x = rtl ? right - w : left;
    T(s, FACE_UI, x, fy + (fh - th) / 2, t + st, COL_INK);
    surf_fill(s, rtl ? x - 7 : x + w + 4, fy + 34, 3, fh - 68, COL_INK);
    if (b && (size_t)st <= a) {     /* what's composing is underlined; these scripts read left to right */
        int pw = TW(FACE_UI, pre);
        surf_fill(s, x + w - pw, fy + fh - 34, pw, 3, COL_INK);
    }
    ink_font_select(old);
    g_urdu_force = -1;
    free(t);
}

void ui_password_kb(Surface *s, const char *label, const char *ssid, const char *buf, const char *preedit, int kb,
                    int shift, int caps, int sym, const char *hint, int reveal, int globe) {
    char t[128];
    snprintf(t, sizeof t, "%s", ssid ? ssid : "");
    TE(s, FACE_TITLE, UI_MX, 96, t, UI_W - 2 * UI_MX, COL_INK);
    T(s, FACE_SMALL, UI_MX, 56, label, COL_MUTED);
    surf_fill(s, UI_MX, UI_ZONE - 2, UI_W - 2 * UI_MX, 2, COL_INK);

    int fy = UI_FIELD_Y, fh = UI_FIELD_H;
    surf_rrect(s, UI_MX, fy, UI_W - 2 * UI_MX, fh, 18, COL_INK);
    surf_rrect(s, UI_MX + 3, fy + 3, UI_W - 2 * UI_MX - 6, fh - 6, 15, COL_PAPER);
    int th = face_h(FACE_UI), tx = UI_MX + 30, avail = UI_W - 2 * UI_MX - 60 - (reveal >= 0 ? 90 : 0);
    if (reveal != 0 && (kb != KB_LATIN || ink_is_unicode(buf))) {
        field_text(s, kb, buf, preedit ? preedit : "", fy, fh, avail);
    } else {
        char *txt = utf8_to_ascii(buf, 0);
        if (txt && reveal == 0) memset(txt, 0x95, strlen(txt));    /* bullets */
        const char *show = txt ? txt : "";
        int w = TW(FACE_UI, show);
        while (w > avail && *show) { show++; w = TW(FACE_UI, show); }   /* keep the tail in view */
        T(s, FACE_UI, tx, fy + (fh - th) / 2, show, COL_INK);
        surf_fill(s, tx + w + 4, fy + 34, 3, fh - 68, COL_INK);
        free(txt);
    }
    if (reveal >= 0)
        draw_icon_scaled(s, reveal ? ICO_EYE_OFF : ICO_EYE, UI_W - UI_MX - 56, fy + fh / 2, 40, C(5, COL_MUTED));
    if (hint && *hint) TE(s, FACE_SMALL, UI_MX, fy + fh + 26, hint, UI_W - 2 * UI_MX, COL_MUTED);
    ui_kb_keys(s, kb, shift, caps, sym, globe);
    g_urdu_force = -1;
}

void ui_password(Surface *s, const char *label, const char *ssid, const char *buf, int shift,
                 int caps, int sym, const char *hint, int reveal) {
    ui_password_kb(s, label, ssid, buf, "", KB_LATIN, shift, caps, sym, hint, reveal, 0);
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

int ui_kb_hit(int sx, int sy, int kb, int shift, int sym, int globe, const char **text) {
    static char one[64];
    const char *k[KB_MAX_ROW];
    int up = kb_has_shift(kb, sym) && shift, x0, pitch, gap, n;
    *text = 0;
    if (sy < TOP_Y - KG / 2) return 0;
    if (sy < UI_KB_Y - KG / 2) {        /* the row above the letters */
        kb_fonts(kb);
        int ret = 0;
        if (kb_ime(kb) >= KB_IME_PINYIN) {
            int xs[24], ws[24];
            n = cand_row(xs, ws, 24);
            if (sx >= KB_RIGHT - CAND_MORE_W && (kb_cand_count() > g_cand_first + n || g_cand_first)) ret = KB_RET_CAND_NEXT;
            else for (int i = 0; i < n; i++) if (sx >= xs[i] - KG / 2 && sx < xs[i] + ws[i] + KG / 2) ret = KB_RET_CAND - (g_cand_first + i);
            if (ret == KB_RET_CAND_NEXT) g_cand_first = kb_cand_count() > g_cand_first + n ? g_cand_first + n : 0;
        } else if (sym == 0 && (n = kb_row(kb, sym, up, -1, k)) > 0) {
            row_geom(n, UI_KB_X0, KB_AVAIL, &x0, &pitch, &gap);
            snprintf(one, sizeof one, "%s", k[clampi((sx - x0 + gap / 2) / pitch, 0, n - 1)]);
            *text = one;
            ret = KB_RET_KEY;
        }
        g_urdu_force = -1;
        return ret;
    }
    int r = clampi((sy - UI_KB_Y + UI_KB_GAP / 2) / UI_KB_STEP, 0, 3);
    if (r < 2) {
        n = kb_row(kb, sym, up, r, k);
        if (!n) return 0;
        row_geom(n, UI_KB_X0, KB_AVAIL, &x0, &pitch, &gap);
        snprintf(one, sizeof one, "%s", k[clampi((sx - x0 + gap / 2) / pitch, 0, n - 1)]);
        *text = one;
        return KB_RET_KEY;
    }
    if (r == 2) {
        n = kb_row(kb, sym, up, 2, k);
        if (sx < KEYS3_X(n) - KG / 2) return kb_has_shift(kb, sym) ? KB_RET_SHIFT : 0;
        if (sx >= KB_RIGHT - SIDE_OF(n) - KG / 2) return KB_RET_BACK;
        if (!n) return 0;
        row_geom(n, KEYS3_X(n), KEYS3_AVAIL(n), &x0, &pitch, &gap);
        snprintf(one, sizeof one, "%s", k[clampi((sx - x0 + gap / 2) / pitch, 0, n - 1)]);
        *text = one;
        return KB_RET_KEY;
    }
    Row4 g = row4(kb_has_accents(kb), globe);
    if (sx < g.accent_x - KG / 2) return KB_RET_LAYER;
    if (g.accent_w && sx < g.accent_x + g.accent_w + KG / 2) return KB_RET_ACCENT;
    if (g.globe_w && sx >= g.globe_x - KG / 2 && sx < g.globe_x + g.globe_w + KG / 2) return KB_RET_GLOBE;
    if (sx >= g.enter_x - KG / 2) return KB_RET_ENTER;
    if (sx >= g.cancel_x - KG / 2) return KB_RET_CANCEL;
    return KB_RET_SPACE;
}

int ui_keyboard_hit(int sx, int sy, int sym) {
    const char *t = 0;
    int r = ui_kb_hit(sx, sy, KB_LATIN, 0, sym, 0, &t);
    if (r != KB_RET_KEY) return r;
    int i = 0;
    return (int)sh_next(t, (int)strlen(t), &i);
}

/* ---- choosing a keyboard ---- */

#define CH_COLS 3
#define CH_ROWS 9
#define CH_PITCH_X ((KB_AVAIL + KG) / CH_COLS)
#define CH_TOP 530                       /* below the text field, and above the keys: 27 need the room */
#define CH_PITCH_Y ((UI_H - 24 - CH_TOP + KG) / CH_ROWS)

void ui_kb_chooser(Surface *s, int cur) {
    surf_fill(s, 0, CH_TOP - 12, UI_W, UI_H - CH_TOP + 12, COL_PAPER);
    surf_fill(s, 0, CH_TOP - 12, UI_W, 2, COL_INK);
    int sh = face_h(FACE_SMALL), uh = face_h(FACE_UI);
    for (int i = 0; i < kb_count(); i++) {
        int x = UI_KB_X0 + (i % CH_COLS) * CH_PITCH_X, y = CH_TOP + (i / CH_COLS) * CH_PITCH_Y;
        int k = kb_at(i);
        int w = CH_PITCH_X - KG, h = CH_PITCH_Y - KG, on = k == cur;
        surf_rrect(s, x, y, w, h, 16, on ? COL_INK : P(k, COL_FILL));
        kb_fonts(k);
        T(s, FACE_UI, x + (w - TW(FACE_UI, kb_name(k))) / 2, y + (h - uh - sh) / 2 - 2, kb_name(k), on ? COL_PAPER : COL_INK);
        g_urdu_force = -1;
        TC(s, FACE_SMALL, x + w / 2, y + (h + uh - sh) / 2 + 2, kb_en(k), on ? COL_PAPER : COL_MUTED);
    }
}

int ui_kb_chooser_hit(int sx, int sy) {
    if (sy < CH_TOP - 12) return -1;
    int c = clampi((sx - UI_KB_X0 + KG / 2) / CH_PITCH_X, 0, CH_COLS - 1);
    int r = clampi((sy - CH_TOP + KG / 2) / CH_PITCH_Y, 0, CH_ROWS - 1);
    int i = r * CH_COLS + c;
    return i < kb_count() ? kb_at(i) : -1;
}

/* The book's direction decides which side goes forward. */
static int g_tap_mode;
void ui_set_tap_mode(int m) { g_tap_mode = m; }
int ui_reader_tap_dir(int sx, int rtl) {
    if (g_tap_mode == UI_TAP_FORWARD) return 1;
    if (g_tap_mode == UI_TAP_SWAPPED) rtl = !rtl;
    return rtl ? (sx >= UI_W * 65 / 100 ? -1 : 1) : (sx < UI_W * 35 / 100 ? -1 : 1);
}
int ui_reader_swipe_dir(int swiped_left, int rtl) { return (swiped_left != 0) != (rtl != 0) ? 1 : -1; }

void ui_license(Surface *s, const Layout *L, int page, const char *title, const char *sub, const UiStatus *st) {
    /* masthead draws in its own faces; the body is in whatever face the layout was built with */
    int body = ink_font_current();
    masthead(s, title, sub, st);
    ink_font_select(body);
    layout_render_page(s, L, page, UI_MX, UI_LIST_Y + 12, COL_INK, 0, 0);
    TC(s, FACE_SMALL, UI_W / 2, UI_FOOT_Y + 36, L("Back to Licences"), COL_MUTED);
    ink_font_select(body);
}

/* ---------- a book's AI screen: things to do, then settings ---------- */
#define BAI_BTN_Y    320
#define BAI_BTN_H    150
#define BAI_BTN_STEP 170
#define BAI_SET_Y    726

static void bai_button(Surface *s, int i, const char *label, const char *note, int muted) {
    int y = BAI_BTN_Y + i * BAI_BTN_STEP, uh = face_h(FACE_UI), sh = face_h(FACE_SMALL), top = y + (BAI_BTN_H - uh - sh - 8) / 2;
    surf_rrect(s, UI_MX, y, UI_W - 2 * UI_MX, BAI_BTN_H, 18, P(2, COL_FILL));
    button_label(s, UI_W / 2, top, label, UI_W - 2 * UI_MX - 24, muted ? COL_MUTED : COL_INK);
    TC(s, FACE_SMALL, UI_W / 2, top + uh + 8, note, COL_MUTED);
}

void ui_book_ai(Surface *s, const char *book, const char *need, int tr_on, const char *lang, const UiStatus *st) {
    masthead(s, L("AI"), book, st);
    bai_button(s, 0, L("*Catch me up"), need ? need : L("A recap with no spoilers"), need != 0);
    bai_button(s, 1, L("*Highlights digest"), need ? need : L("Your highlights, summarised"), need != 0);

    int th = face_h(FACE_UI), vh = face_h(FACE_SMALL);
    T(s, FACE_SMALL, UI_MX, BAI_SET_Y - vh - 10, L("Translation"), COL_MUTED);
    surf_hline(s, UI_MX, BAI_SET_Y - 1, UI_W - 2 * UI_MX, COL_HAIR);
    int y1 = BAI_SET_Y + UI_ROW_H / 2, y2 = y1 + UI_ROW_H;
    draw_icon_scaled(s, ICO_SPARKLES, UI_MX + 24, y1, 38, C(5, COL_INK));
    T(s, FACE_UI, UI_MX + 84, y1 - th / 2, L("Translate pages"), need && !tr_on ? COL_MUTED : COL_INK);
    if (need && !tr_on) T(s, FACE_SMALL, UI_W - UI_MX - 124 - TW(FACE_SMALL, need), y1 - vh / 2, need, COL_MUTED);
    int sw = 100, sh = 56, sx = UI_W - UI_MX - sw;
    surf_rrect(s, sx, y1 - sh / 2, sw, sh, sh / 2, tr_on ? C(3, COL_INK) : COL_KEY2);
    surf_disc_aa(s, tr_on ? sx + sw - sh / 2 - 1 : sx + sh / 2, y1, sh / 2 - 5, COL_PAPER);
    surf_hline(s, UI_MX + 84, y1 + UI_ROW_H / 2 - 1, UI_W - 2 * UI_MX - 84, COL_HAIR);
    draw_globe(s, UI_MX + 24, y2, 20, COL_INK);
    T(s, FACE_UI, UI_MX + 84, y2 - th / 2, L("Language"), COL_INK);
    T(s, FACE_SMALL, UI_W - UI_MX - 44 - TW(FACE_SMALL, lang), y2 - vh / 2, lang, COL_MUTED);
    draw_icon_scaled(s, ICO_CHEV_R, UI_W - UI_MX - 10, y2, 24, COL_MUTED);

    TC(s, FACE_SMALL, UI_W / 2, UI_FOOT_Y + 36, L("Back to reading"), COL_MUTED);
}

int ui_book_ai_hit(int sy) {
    if (sy >= UI_FOOT_Y) return BAI_BACK;
    int gap = BAI_BTN_STEP - BAI_BTN_H;
    if (sy >= BAI_BTN_Y - gap / 2 && sy < BAI_BTN_Y - gap / 2 + 2 * BAI_BTN_STEP) {
        static const int b[2] = { BAI_RECAP, BAI_DIGEST };
        return b[(sy - BAI_BTN_Y + gap / 2) / BAI_BTN_STEP];
    }
    if (sy >= BAI_SET_Y && sy < BAI_SET_Y + UI_ROW_H) return BAI_TRANSLATE;
    if (sy >= BAI_SET_Y + UI_ROW_H && sy < BAI_SET_Y + 2 * UI_ROW_H) return BAI_LANGUAGE;
    return BAI_NONE;
}

/* ---------- dialog + messages ---------- */

#define DLG_X 84
#define DLG_W (UI_W - 2 * DLG_X)
#define DLG_Y 480
static int g_dlg_extra;       /* height added for a body over three lines */
#define DLG_H (460 + g_dlg_extra)
#define DLG_BTN_H 130
#define DLG_BTN_Y (DLG_Y + DLG_H - DLG_BTN_H - 36)

void ui_dialog(Surface *s, const char *title, const char *body, const char *a, const char *b) {
    a=ui_label(a); b=ui_label(b); title=ui_label(title);
    /* room for the whole body: the buttons move down, and the hit test follows */
    int lines = 0, old = ink_font_current();
    ink_font_select(FACE_UI);
    int lh = ink_line_height();
    for (const char *p = body; *p && lines < 9; lines++) {
        int next = 0;
        ink_next_line(p, (int)strlen(p), DLG_W - 88, &next);
        if (next <= 0) break;
        p += next;
    }
    ink_font_select(old);
    g_dlg_extra = lines > 3 ? (lines - 3) * lh : 0;
    /* pale the page, so the card reads as in front of it */
    surf_shade(s, 0, 0, UI_W, UI_H, 150, COL_PAPER);
    static const int fall[] = { 60, 34, 16, 6 };
    for (int i = 3; i >= 0; i--) {
        int g = 255 - fall[i];
        surf_rrect(s, DLG_X - i * 2, DLG_Y - i * 2 + 6, DLG_W + i * 4, DLG_H + i * 4, 26, UI_RGB(g, g, g));
    }
    surf_rrect(s, DLG_X, DLG_Y, DLG_W, DLG_H, 24, COL_INK);
    surf_rrect(s, DLG_X + 3, DLG_Y + 3, DLG_W - 6, DLG_H - 6, 21, COL_PAPER);
    if (TW(FACE_TITLE, title) > DLG_W - 88) TE(s, FACE_TITLE, DLG_X + 44, DLG_Y + 40, title, DLG_W - 88, COL_INK);
    else TR(s, FACE_TITLE, DLG_X + 44, DLG_Y + 40, title, COL_INK);
    wrap(s, FACE_UI, DLG_X + 44, DLG_Y + 130, DLG_W - 88, body, COL_MUTED, lines > 3 ? lines : 3, 0);
    int gap = 20, bw = (DLG_W - 88 - gap) / 2, h = face_h(FACE_UI);
    if (a && *a) {
        surf_rrect(s, DLG_X + 44, DLG_BTN_Y, bw, DLG_BTN_H, 18, P(2, COL_FILL));
        button_label(s, DLG_X + 44 + bw / 2, DLG_BTN_Y + (DLG_BTN_H - h) / 2, a, bw - 24, COL_INK);
    }
    if (b && *b) {
        int x = DLG_X + 44 + bw + gap;
        surf_rrect(s, x, DLG_BTN_Y, bw, DLG_BTN_H, 18, C(5, COL_INK));
        button_label(s, x + bw / 2, DLG_BTN_Y + (DLG_BTN_H - h) / 2, b, bw - 24, COL_PAPER);
    }
}

int ui_dialog_hit(int sx, int sy) {
    if (sx < DLG_X || sx >= DLG_X + DLG_W || sy < DLG_Y || sy >= DLG_Y + DLG_H) return DIALOG_DISMISS;
    if (sy < DLG_BTN_Y - 12) return DIALOG_NONE;
    return sx < UI_W / 2 ? DIALOG_A : DIALOG_B;
}

void ui_message(Surface *s, int icon, const char *title, const char *body) {
    surf_clear(s, COL_PAPER);
    int y = UI_H / 2 - 170;
    if (icon >= 0) draw_icon_scaled(s, icon, UI_W / 2, y, 84, C(6, COL_INK));
    TRC(s, FACE_TITLE, UI_W / 2, y + 90, title, COL_INK);
    if (body && *body) wrap(s, FACE_UI, UI_MX + 40, y + 190, UI_W - 2 * UI_MX - 80, body, COL_MUTED, 4, 1);
}

void ui_sleep(Surface *s, const unsigned char *rgb, int w, int h) {
    surf_clear(s, COL_PAPER);
    if (rgb && h > UI_COVER_H) {
        /* a large cover: it is the screen, with one line beneath */
        int foot = UI_H - 110;
        int x = (UI_W - w) / 2, y = (foot - h) / 2;
        if (y < 0) y = 0;
        blit_rgb(s, x, y, rgb, w, h);
        TC(s, FACE_SMALL, UI_W / 2, foot + 34, L("Sleeping. Press the power button to wake."), COL_MUTED);
        return;
    }
    int y = UI_H / 2 - (rgb ? h / 2 + 90 : 120);
    if (rgb) {
        int x = (UI_W - w) / 2;
        for (int i = 3; i >= 0; i--) {
            int g = 255 - (8 + (3 - i) * 16);
            surf_rrect(s, x + 3, y + 5, w + 3 + i * 2, h + 3 + i * 2, 4, UI_RGB(g, g, g));
        }
        blit_rgb(s, x, y, rgb, w, h);
        surf_rect(s, x, y, w, h, UI_RGB(0xB0, 0xB0, 0xB0));
        y += h + 80;
    }
    draw_icon_scaled(s, ICO_MOON, UI_W / 2, y, 44, C(6, COL_INK));
    TRC(s, FACE_TITLE, UI_W / 2, y + 44, L("Sleeping"), COL_INK);
    TC(s, FACE_SMALL, UI_W / 2, y + 128, L("Press the power button to wake"), COL_MUTED);
}

void ui_usb(Surface *s, const char *state) {
    ui_message(s, ICO_USB, L("Connected to computer"), state);
    int bw = 480, h = face_h(FACE_UI), x = (UI_W - bw) / 2;
    surf_rrect(s, x, UI_USB_BTN_Y, bw, 130, 18, C(5, COL_INK));
    TC(s, FACE_UI, UI_W / 2, UI_USB_BTN_Y + (130 - h) / 2, L("Done"), COL_PAPER);
}

int ui_usb_hit(int sx, int sy) {
    return sy >= UI_USB_BTN_Y - 20 && sy < UI_USB_BTN_Y + 150 && sx >= 256 && sx < UI_W - 256;
}
