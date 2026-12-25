/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * ui.h -- screen painters and hit tests. Pure: no input, no device I/O, so every
 * screen renders on the host (uitest) and every hit rule is unit tested (hosttest).
 *
 * THE layout rule: y < UI_ZONE is the top fifth of the screen. On every screen it
 * holds nothing tappable, because a tap there toggles the menu. All controls live
 * below it. A hold isn't a tap: text on a page can be selected right to the top.
 */
#ifndef INK_UI_H
#define INK_UI_H

#include "ink.h"

#define UI_W      1072
#define UI_H      1448
#define UI_ZONE   (UI_H / 5)
#define UI_MX     56
#define UI_FOOT_Y 1336

/* colours: framebuffer order is r | g<<8 | b<<16 */
#define UI_RGB(r, g, b) ((uint32_t)(r) | ((uint32_t)(g) << 8) | ((uint32_t)(b) << 16))
#define COL_INK    UI_RGB(0x14, 0x14, 0x14)
#define COL_PAPER  UI_RGB(0xFF, 0xFF, 0xFF)
#define COL_MUTED  UI_RGB(0x68, 0x68, 0x68)
#define COL_HAIR   UI_RGB(0xCC, 0xCC, 0xCC)
#define COL_FILL   UI_RGB(0xEE, 0xEE, 0xEE)
#define COL_KEY2   UI_RGB(0xD8, 0xD8, 0xD8)
#define COL_ACCENT UI_RGB(0xB0, 0x3F, 0x24)

/* live values shown in every masthead */
typedef struct {
    int battery, charging;
    int wifi;
    int syncing;        /* a book sync is running: Home shows it beside the title */
    char clock[16];
} UiStatus;

int ui_battery_action(int percent, int charging);
/* The interface's language: an index into the list in i18n/languages.tsv, where 0 is the English in the code. */
int  ui_lang_count(void);
const char *ui_lang_tag(int i);
const char *ui_lang_name(int i);    /* in its own language */
int  ui_lang_missing(int i);        /* texts it doesn't translate yet */
int  ui_lang(void);
void ui_set_lang(int i);
int  ui_lang_find(const char *tag); /* -1 if there's no such language */
int  ui_label_count(void);          /* the English texts there are translations for, for the tests */
const char *ui_label_key(int i);
/* Interface text in the chosen language. L() translates where the text is used. N_() only marks text that is
 * translated later, as static tables can't call a function. tools/mki18n.c collects both, and ui_label() of a literal. */
const char *ui_label(const char *text) __attribute__((format_arg(1)));
#define L(s) ui_label(s)
int  ui_in_menu_zone(int sy);

/* Colorful mode: rainbow titles, coloured icons, tinted keys. Reading text stays black. */
void ui_set_colorful(int on);
int  ui_colorful(void);

/* ---- home ---- */
#define UI_GRID_COLS 3
#define UI_GRID_ROWS 2
#define UI_COVER_W   296
#define UI_COVER_H   440
#define UI_GRID_GX   36
#define UI_GRID_STEP 508
#define UI_GRID_X(c) (UI_MX + (c) * (UI_COVER_W + UI_GRID_GX))
#define UI_GRID_Y(r) (UI_ZONE + 44 + (r) * UI_GRID_STEP)
enum { HOME_NONE = -1, HOME_PREV = -2, HOME_NEXT = -3, HOME_OPTIONS = -4 };
/* The magnifier on the title line. The one thing in the top fifth that isn't the menu, by request. */
int  ui_home_search_hit(int sx, int sy);
/* The search popover over the library: a field and sort chips on top, keys below, and the first row
 * of covers between them, filtering as you type. buf is UTF-8. Returns the chip tapped, or -1. */
void ui_lib_search(Surface *s, const char *buf, const char *const *sorts, int nsorts, int sort, int shift, int caps, int sym);
int  ui_lib_search_hit(int sx, int sy, int nsorts);
#define UI_LS_KEYS_Y (UI_GRID_Y(0) + UI_COVER_H + 1)   /* the keyboard panel starts just under the first row of covers */
/* note: "3 of 47 match" while a library search is on, else 0 */
void ui_home_filter(const char *note);
void ui_home(Surface *s, int count, int page, int pages, const UiStatus *st);
/* rgb may be 0 for a typeset placeholder; progress -1 (unread) or 0..1000 */
void ui_cover(Surface *s, int cell, const unsigned char *rgb, int w, int h,
              int progress, const char *title, const char *author);
#define UI_BOOK_ROW 164
void ui_book_row(Surface *s, int row, const char *title, const char *author, const char *detail, int favourite);
int ui_library_hit(int x, int y, int list);
int  ui_home_hit(int sx, int sy);

/* ---- reader ---- */
extern int ui_read_mx;      /* the page margin, a reading setting */
#define UI_READ_MX ui_read_mx
#define UI_READ_T  100
#define UI_READ_B  112
#define UI_READ_FOOT 110   /* a tap on this bottom strip opens Go to */
/* Where a hold selects a word or enlarges a picture: the whole page, the menu zone included. */
int  ui_reader_hold_hit(int sy);
/* footer_pages negative: the total is unknown because of translation, its size still drives the bar. */
/* page indexes L; footer_page/footer_pages are what the footer says, which differ when L is a
 * translated passage rather than the book. */
void ui_reader(Surface *s, const Layout *L, int page, const char *title, LayoutImageFn fn, void *ctx,
               int footer_page, int footer_pages, const char *view_chip);
/* the pill that flips between translated and original; only when view_chip was given */
int  ui_view_chip_hit(int sx, int sy);

/* ---- top sheet menu ---- */
#define MENU_TILES 5
#define UI_MENU_TILE_W 196
#define UI_MENU_TILE_X(i) ((UI_W - MENU_TILES * UI_MENU_TILE_W) / 2 + (i) * UI_MENU_TILE_W)
#define UI_MENU_TILE_Y 108
enum { MENU_DISMISS = 1, MENU_CLOSE, MENU_HOME, MENU_BRIGHT, MENU_FONT, MENU_WIFI, MENU_SETTINGS };
/* active: which MENU_* is the current screen, or 0 */
/* in_book: the fourth tile is Go to instead of Wi-Fi */
void ui_menu(Surface *s, const char *title, int active, int in_book);
/* Every tap has an outcome: a tile, the X, or dismiss. Nothing is a dead zone. */
int  ui_menu_hit(int sx, int sy);

/* ---- slider sheet ---- */
#define UI_SLIDER_H 340
#define UI_SLIDER_TRACK_X 136
#define UI_SLIDER_TRACK_W (UI_W - 2 * UI_SLIDER_TRACK_X)
#define UI_SLIDER_TRACK_Y 236
enum { SLIDER_KEEP = 0, SLIDER_CLOSE, SLIDER_TRACK };
/* frac is 0..1000; ticks > 1 draws that many stops */
void ui_slider(Surface *s, const char *title, const char *value, int frac, int ticks,
               int icon_lo, int icon_hi);
int  ui_slider_hit(int sx, int sy);
int  ui_slider_frac(int sx);

/* ---- text sheet: size, and translation when a key is set ---- */
#define UI_TEXT_ROW_H 104
#define UI_TEXT_ROWS 6
#define UI_TEXT_H    (UI_SLIDER_H + UI_TEXT_ROWS * UI_TEXT_ROW_H)
enum { TEXT_KEEP = 0, TEXT_CLOSE, TEXT_TRACK, TEXT_TYPEFACE, TEXT_SPACING, TEXT_MARGIN, TEXT_WEIGHT, TEXT_JUSTIFY, TEXT_HYPHEN };
/* typeface, spacing and margin are each a tap-to-cycle row */
void ui_text_sheet(Surface *s, const char *value, int frac, int ticks, const char *typeface, const char *spacing,
                   const char *margin, const char *weight, const char *justify, const char *hyphen);
int  ui_text_sheet_hit(int sx, int sy);

/* ---- word card: define, highlight, note ---- */
#define UI_CARD_Y (UI_H - 560)
enum { CARD_KEEP = 0, CARD_CLOSE, CARD_A, CARD_B, CARD_C, CARD_LINK };
/* c and link can be 0. */
void ui_card(Surface *s, const char *title, const char *body, const char *a, const char *b, const char *c,
             const char *link);
int  ui_card_hit(int sx, int sy, int has_c, int has_link);

/* ---- a full-screen answer from the AI ---- */
void ui_explain(Surface *s, const char *title, const char *quote, const char *text, const UiStatus *st);
/* Proposed metadata fixes: new above old, and the footer is Cancel | Apply. */
typedef struct { const char *fresh, *old; } UiFixRow;
#define UI_FIX_PER (((UI_FOOT_Y) - UI_LIST_Y) / UI_ROW_H)
enum { FIX_NONE = 0, FIX_CANCEL, FIX_APPLY };
void ui_fixlib(Surface *s, const UiFixRow *rows, int n, int first, const UiStatus *st);
int  ui_fixlib_hit(int sx, int sy);

/* ---- light sheet: brightness + natural light ---- */
#define UI_LIGHT_H 460
#define UI_LIGHT_TRACK1_Y 186
#define UI_LIGHT_TRACK2_Y 372
enum { LIGHT_KEEP = 0, LIGHT_CLOSE, LIGHT_BRIGHT, LIGHT_WARM, LIGHT_AUTO };
/* warm 0..10; auto_on: warmth follows the clock */
void ui_light(Surface *s, int bright, int warm, int auto_on);
int  ui_light_hit(int sx, int sy);

/* ---- go to sheet: quick movement through a book ---- */
#define UI_GOTO_Y (UI_H - 580)
#define UI_GOTO_TRACK_X UI_MX
#define UI_GOTO_TRACK_W (UI_W - 2 * UI_MX)
#define UI_GOTO_TRACK_Y (UI_GOTO_Y + 210)
#define UI_GOTO_BTN_Y (UI_GOTO_Y + 410)
enum { GOTO_KEEP = 0, GOTO_CLOSE, GOTO_TRACK, GOTO_PREV, GOTO_CONTENTS, GOTO_SEARCH, GOTO_AI, GOTO_NEXT, GOTO_BACK, GOTO_MARK };
/* marks: chapter starts as 0..1000, may be 0; back_page -1 when there is nowhere to return */
/* The reader's progress and the Go to sheet follow the book's direction. */
void ui_set_reader_rtl(int on);
void ui_goto(Surface *s, const char *chapter, int page, int pages, const int *marks, int nmarks,
             int back_page, int bookmarked, const char *estimate, int fixed, int zoom, int rtl);
int  ui_goto_hit(int sx, int sy, int has_back);
int  ui_goto_frac(int sx);

/* ---- contents ---- */
/* the first row is the Contents | Highlights & notes tabs */
#define UI_TOC_PER (((UI_FOOT_Y) - UI_LIST_Y) / UI_ROW_H - 1)
enum { TOC_NONE = -1, TOC_PREV = -2, TOC_NEXT = -3, TOC_BACK = -4, TOC_TAB0 = -5, TOC_TAB1 = -6 };
typedef struct { const char *title; int page; } UiTocRow;
void ui_toc(Surface *s, const char *book, const UiTocRow *rows, int n, int first, int current,
            int tab, int nmarks, const UiStatus *st);
/* returns an index into rows, or TOC_* */
int  ui_toc_hit(int sx, int sy, int n, int first);

/* ---- search results: a list like contents, with no tabs ---- */
#define UI_TZ_PER 9
#define UI_RESULTS_PER (((UI_FOOT_Y) - UI_LIST_Y) / UI_ROW_H)
/* Sort collection names and fold duplicates into the result list's one-based count. */
int ui_collections(UiTocRow *rows, int n);
void ui_results(Surface *s, const char *title, const char *sub, const UiTocRow *rows, int n, int first, const char *back, const char *empty, const UiStatus *st);
int  ui_results_hit(int sx, int sy, int n, int first);

/* ---- lists ---- */
#define UI_LIST_Y (UI_ZONE + 12)
#define UI_ROW_H  92
/* for a list that just misses fitting: rows this tall in the next ui_settings. Hit test with the same height. */
void ui_settings_row_h(int h);
/* icon: an ICO_ id, or a company's logo */
enum { UI_LOGO_CLAUDE = -10, UI_LOGO_OPENAI = -11, UI_ICON_NONE = -1 };
typedef struct { int icon; const char *label; const char *value; int chevron; } UiRow;
void ui_settings(Surface *s, const char *title, const char *sub, const UiRow *rows, int n,
                 const char *foot, const UiStatus *st);
int  ui_list_hit(int sy, int row_h, int n);

/* ---- wi-fi ---- */
#define UI_WIFI_ROW_H 100
#define UI_WIFI_MAX   9     /* the first row is the on/off switch */
typedef struct { const char *name; int rssi, secured, connected, saved; } UiNet;
void ui_wifi(Surface *s, const UiNet *nets, int n, int enabled, const char *state, const char *empty,
             const UiStatus *st);
enum { WIFI_NONE = -1, WIFI_TOGGLE = -2, WIFI_SCAN = -3 };
/* a row index into nets, or WIFI_* */
int  ui_wifi_hit(int sy, int n, int enabled);

/* ---- password ---- */
#define KB_RET_BACK    (-2)
#define KB_RET_SHIFT   (-3)
#define KB_RET_ENTER   (-4)
#define KB_RET_CANCEL  (-5)
#define KB_RET_LAYER   (-6)
#define KB_RET_SPACE    32
#define UI_KB_H     150
#define UI_KB_GAP   14
#define UI_KB_STEP  (UI_KB_H + UI_KB_GAP)
#define UI_KB_Y     (UI_H - 24 - 4 * UI_KB_H - 3 * UI_KB_GAP)
#define UI_KB_X0    21
/* sym: 0 letters, 1 numbers, 2 more symbols, 3 and 4 accents */
#define KB_RET_ACCENT  (-7)
#define KB_RET_GLOBE   (-8)
#define KB_RET_CAND_NEXT (-9)
#define KB_RET_KEY     1            /* a key with text on it */
#define KB_RET_CAND    (-100)       /* KB_RET_CAND - i is candidate i */
#define UI_FIELD_Y (UI_ZONE + 90)
#define UI_FIELD_H 130
/* buf is UTF-8. reveal: -1 plain field with no eye, 0 masked, 1 shown */
void ui_password(Surface *s, const char *label, const char *ssid, const char *buf, int shift,
                 int caps, int sym, const char *hint, int reveal);
int  ui_password_eye_hit(int sx, int sy);
void ui_keys(Surface *s, int shift, int caps, int sym);
/* Any keyboard (kb.h). globe: it can be switched. Text the app shows while composing: preedit. */
void ui_password_kb(Surface *s, const char *label, const char *ssid, const char *buf, const char *preedit, int kb,
                    int shift, int caps, int sym, const char *hint, int reveal, int globe);
void ui_kb_keys(Surface *s, int kb, int shift, int caps, int sym, int globe);
/* KB_RET_*, KB_RET_CAND - i, 0 for nothing. KB_RET_KEY: *text is what the key types. */
int  ui_kb_hit(int sx, int sy, int kb, int shift, int sym, int globe, const char **text);
void ui_kb_cand_rewind(void);
/* A book's AI screen: the things it can do as buttons, then the translation settings. need: why AI can't run, or 0. */
enum { BAI_NONE = 0, BAI_RECAP, BAI_DIGEST, BAI_TRANSLATE, BAI_LANGUAGE, BAI_BACK };
void ui_book_ai(Surface *s, const char *book, const char *need, int tr_on, const char *lang, const UiStatus *st);
int  ui_book_ai_hit(int sy);
void ui_license(Surface *s, const Layout *L, int page, const char *title, const char *sub, const UiStatus *st);
void ui_kb_chooser(Surface *s, int cur);
int  ui_kb_chooser_hit(int sx, int sy);
/* Which way a tap or swipe turns: +1 forward, -1 back. Right-to-left books go forward to the left. */
/* Where a tap in a book goes. Standard: back on the side the book came from. Swapped: the other side. Forward: everywhere, and swipe to go back. */
enum { UI_TAP_STANDARD, UI_TAP_SWAPPED, UI_TAP_FORWARD };
void ui_set_tap_mode(int m);
int  ui_reader_tap_dir(int sx, int rtl);
int  ui_reader_swipe_dir(int swiped_left, int rtl);
/* Upper case of one CP1252 key */
int  ui_keyboard_hit(int sx, int sy, int sym);

/* ---- dialog + full screen messages ---- */
enum { DIALOG_NONE = 0, DIALOG_A, DIALOG_B, DIALOG_DISMISS };
/* A button label starting with * uses AI: it shows sparkles and spends the reader's credit. Cards too. */
void ui_dialog(Surface *s, const char *title, const char *body, const char *a, const char *b);
int  ui_dialog_hit(int sx, int sy);
void ui_message(Surface *s, int icon, const char *title, const char *body);
void ui_sleep(Surface *s, const unsigned char *rgb, int w, int h);

/* ---- USB storage screen ---- */
#define UI_USB_BTN_Y 980
void ui_usb(Surface *s, const char *state);
int  ui_usb_hit(int sx, int sy);

#endif
