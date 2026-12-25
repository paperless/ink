/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * app.c -- ink, a replacement UI for the Kobo Clara Colour.
 *
 *   ink run        the interface
 *   ink calib2     least-squares touch calibration
 *   ink tapdraw    crosshair verifier, ink tapwatch: raw event log
 *   ink fl [0-100], ink books
 *   ink opds-sync  the background catalog worker
 *
 * Drawing: every frame is composed off screen (g_base holds the current screen,
 * g_s adds any overlay), then diffed against the framebuffer. Only what changed is
 * copied and refreshed, so a frame never appears half drawn and untouched parts of
 * the panel do not flash.
 */
#include "ink.h"
#include "document.h"
#include <strings.h>
#include "ui.h"
#include "image.h"
#include "ico_ids.h"
#include "input.h"
#include "touch.h"
#include "opds.h"
#include "epub.h"
#include "hyph.h"
#include "eink.h"
#include "net.h"
#include "zones.h"
#include "licenses_data.h"
#include "off_art.h"
#include "notes.h"
#include "kb.h"
#include "ai.h"
#include <signal.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <limits.h>
#include <dirent.h>
#include <stdarg.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/reboot.h>
#include <sys/file.h>
#include <sys/statvfs.h>
#include <time.h>
#include <math.h>
#include <linux/fb.h>
#include <linux/input.h>

static void book_opened(void);
static int do_calib2_entry(void);

#define HOME_DEFAULT "/mnt/onboard/.kobo-ng"
#define BIN_TMP      "/tmp/ink-bin"
#define MAXTITLES    20000

static char g_home[256];

typedef struct {
    char *title, *author, *base;   /* title/author in atlas encoding, base raw */
    int   progress;                /* -1 unread, else 0..1000 */
    time_t last;
    int favourite, status;
    char collection[96];
    int   hidden;                  /* a library search doesn't match it */
} Book;

static Book *g_books;
static int g_library_full;
static int  g_nbooks;
static int  g_nview;                /* the first g_nview books are the ones showing */
enum { SORT_RECENT = 0, SORT_TITLE, SORT_AUTHOR, SORT_PROGRESS, SORT_COUNT };
static const char *const SORT_NAMES[SORT_COUNT] = { N_("Recent"), N_("Title"), N_("Author"), N_("Progress") };
static int  g_sort = SORT_RECENT;
static char g_lib_q[160];           /* the search, as typed (UTF-8) */
static char g_lib_note[300];
static int g_filter, g_list, g_resume;
static int g_uilang_first;          /* the first row showing in the interface language list */
static char g_collection[96];
static UiTocRow *g_groups;
static int g_ngroups, g_group_first;
static const char *const FILTERS[]={N_("All books"),N_("Unread"),N_("Reading"),N_("Finished"),N_("Favourites"),N_("History"),N_("Collection")};
static const char *const STATUS[]={N_("Automatic"),N_("Unread"),N_("Reading"),N_("Finished")};
static int book_status(const Book *b) {
    return b->status ? b->status : b->progress<0 ? 1 : b->progress>=980 ? 3 : 2;
}
static int list_mode(void) { return g_list || g_filter==5; }
static void options(int save) {
    char p[320];
    snprintf(p,sizeof p,"%s/options",g_home);
    FILE *f=fopen(p,save ? "w" : "r");
    if (!f) return;
    /* The third number was 1 for Portuguese, before there were more languages: an older ink still reads it. */
    if (save) fprintf(f,"%d %d %d %s\n",g_list,g_resume,!strcmp(ui_lang_tag(ui_lang()),"pt-PT"),ui_lang_tag(ui_lang()));
    else {
        int l,r,t;
        char tag[16]="";
        if (fscanf(f,"%1d %1d %1d %15s",&l,&r,&t,tag)>=3) {
            g_list=l==1; g_resume=r==1;
            int i=ui_lang_find(tag);
            ui_set_lang(i>=0 ? i : t==1 ? ui_lang_find("pt-PT") : 0);
        }
    }
    fclose(f);
}

/* ---------- helpers ---------- */

static const char *touch_dev(void) {
    const char *d = getenv("INK_TOUCH_DEV");     /* test hook: a fifo of events */
    return d ? d : "/dev/input/event1";
}

static char *slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz < 0 || sz > 64*1024*1024) { fclose(f); return 0; }
    char *b = malloc(sz + 1);
    if (!b) { fclose(f); return 0; }
    size_t got = fread(b, 1, sz, f);
    b[got] = 0; fclose(f);
    if (n) *n = got;
    return b;
}

static char *xstrdup(const char *s) {
    if (!s) return 0;
    size_t n = strlen(s) + 1;
    char *d = malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

static char *enc(const char *utf8) {
    char *e = utf8_for_display(utf8 ? utf8 : "");
    return e ? e : xstrdup("");
}

/* shell-quote into out: 'it'\''s' */
static void sq(char *out, size_t n, const char *in) {
    size_t o = 0;
    if (n < 3) { if (n) out[0] = 0; return; }
    out[o++] = '\'';
    for (; *in && o + 6 < n; in++) {
        if (*in == '\'') { memcpy(out + o, "'\\''", 4); o += 4; }
        else out[o++] = *in;
    }
    out[o++] = '\'';
    out[o] = 0;
}

static void chomp(char *s) {
    size_t l = strlen(s);
    while (l && (s[l-1] == '\n' || s[l-1] == '\r' || s[l-1] == ' ')) s[--l] = 0;
}

static int read_int_file(const char *path, int dflt) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return dflt;
    char b[32] = {0};
    int n = (int)read(fd, b, sizeof b - 1);
    close(fd);
    if (n <= 0 || n == (int)sizeof b - 1) return dflt;
    chomp(b);
    char *end;
    errno = 0;
    long v = strtol(b, &end, 10);
    if (end == b || *end || errno || v < INT_MIN || v > INT_MAX) return dflt;
    return (int)v;
}

static int write_str_file(const char *path, const char *v) {
    int fd = open(path, O_WRONLY);
    if (fd < 0) return 0;
    int n = (int)strlen(v);
    int ok = write(fd, v, n) == n;
    close(fd);
    return ok;
}

static void read_str_file(const char *path, char *out, size_t n) {
    out[0] = 0;
    FILE *f = fopen(path, "r");
    if (!f) return;
    if (fgets(out, (int)n, f)) chomp(out);
    fclose(f);
}

static unsigned int fnv1a(const char *s) {
    unsigned int h = 2166136261u;
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
    return h;
}

/* run a command with no shell-visible stdin; returns exit status */
static void run_bg(const char *cmd) {
    pid_t p = fork();
    if (p == 0) {
        if (fork() == 0) {
            setsid();
            int dn = open("/dev/null", O_RDWR);
            if (dn >= 0) { dup2(dn, 0); }
            execl("/bin/sh", "sh", "-c", cmd, (char *)0);
            _exit(127);
        }
        _exit(0);
    }
    if (p > 0) waitpid(p, 0, 0);
}

/* ---------- device state ---------- */

#define FL_PATH "/sys/class/backlight/lm3630a_led/brightness"
#define BAT_DIR "/sys/class/power_supply/bd71827_bat/"

static int frontlight_get(void) { return read_int_file(FL_PATH, -1); }

static int frontlight_set(int pct) {
    char b[16];
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    snprintf(b, sizeof b, "%d", pct);
    return write_str_file(FL_PATH, b);
}

static void frontlight_persist(void) {
    char path[320]; snprintf(path, sizeof path, "%s/frontlight", g_home);
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "%d\n", frontlight_get()); fclose(f); }
}

/* Natural light. `color` is 0..10 with 0 the warmest (KOReader: nl_inverted on this
 * model). Everything above this function speaks warmth, 0 cool to 10 warm. */
#define NL_PATH "/sys/class/backlight/lm3630a_led/color"
static int g_nl_auto = 1, g_nl_warm = 5, g_nl_written = -1;

static void nl_write(int warm) {
    if (warm < 0) warm = 0;
    if (warm > 10) warm = 10;
    if (warm == g_nl_written) return;
    char b[8];
    snprintf(b, sizeof b, "%d", 10 - warm);
    if (write_str_file(NL_PATH, b)) g_nl_written = warm;
}

/* Warmth for a time of day: cool by day, easing warm through the evening to full by
 * 23:00, holding overnight, cool again by 08:00. */
static int nl_auto_warmth(int minutes) {
    if (minutes >= 23 * 60 || minutes < 6 * 60) return 10;
    if (minutes >= 19 * 60) return (minutes - 19 * 60) * 10 / (4 * 60);
    if (minutes < 8 * 60) return 10 - (minutes - 6 * 60) * 10 / (2 * 60);
    return 0;
}

static void nl_save(void) {
    char p[320];
    snprintf(p, sizeof p, "%s/natural", g_home);
    FILE *f = fopen(p, "w");
    if (f) { fprintf(f, "%d %d\n", g_nl_auto, g_nl_warm); fclose(f); }
}

static void nl_load(void) {
    char p[320];
    snprintf(p, sizeof p, "%s/natural", g_home);
    FILE *f = fopen(p, "r");
    if (f) {
        int a, w;
        if (fscanf(f, "%d %d", &a, &w) == 2) { g_nl_auto = a != 0; g_nl_warm = w < 0 ? 0 : w > 10 ? 10 : w; }
        fclose(f);
    }
}

static int nl_current(void) {
    if (!g_nl_auto) return g_nl_warm;
    time_t t = time(0); struct tm tmv; localtime_r(&t, &tmv);
    return nl_auto_warmth(tmv.tm_hour * 60 + tmv.tm_min);
}

static void read_status(UiStatus *st) {
    st->battery = read_int_file(BAT_DIR "capacity", -1);
    char v[32]; read_str_file(BAT_DIR "status", v, sizeof v);
    st->charging = !strcmp(v, "Charging") || !strcmp(v, "Full");
    read_str_file("/sys/class/net/wlan0/operstate", v, sizeof v);
    st->wifi = !strcmp(v, "up") || !strcmp(v, "dormant");
    time_t t = time(0); struct tm tmv; localtime_r(&t, &tmv);
    strftime(st->clock, sizeof st->clock, "%H:%M", &tmv);
}

/* ---------- framebuffer + refresh ---------- */

static Surface  g_fb, g_s, g_base;
static uint32_t *g_map;
static size_t   g_maplen;
static int      g_fbfd = -1;

enum { MODE_UI = 0, MODE_FAST, MODE_PAGE, MODE_SCREEN };
static int g_turns = 0;

static int open_fb_raw(Surface *s, uint32_t **map, size_t *maplen, int *fd_out) {
    int fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fd < 0) { perror("open /dev/fb0"); return -1; }
    struct fb_var_screeninfo vi; struct fb_fix_screeninfo fi;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &vi) < 0 ||
        ioctl(fd, FBIOGET_FSCREENINFO, &fi) < 0) {
        perror("ioctl fb"); close(fd); return -1;
    }
    size_t len = (size_t)fi.line_length * vi.yres;
    uint32_t *fb = mmap(0, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fb == MAP_FAILED) { perror("mmap"); close(fd); return -1; }
    surf_init(s, vi.xres, vi.yres, fb, fi.line_length / 4);
    *map = fb; *maplen = len; *fd_out = fd;
    return 0;
}

static void refresh(int x, int y, int w, int h, int waveform, int flash, int wait) {
    if (eink_refresh(g_fbfd, x, y, w, h, waveform, flash, wait) < 0) perror("eink");
}

/* The live touch map. Settings > Calibrate touch replaces it without a restart. */
static TapMap g_tapmap;
static int tapmap_reload(void) {
    char path[512];
    snprintf(path, sizeof path, "%s/calib", g_home);
    tapmap_identity(&g_tapmap);
    int have = tapmap_load(&g_tapmap, path);
    if (!have) tapmap_rotation(&g_tapmap, UI_W);
    return have;
}

static void calib_refresh(void) { refresh(0, 0, g_fb.w ? g_fb.w : UI_W, g_fb.h ? g_fb.h : UI_H, EINK_GC16, 0, 0); }

static int g_trace = 0;       /* INK_TRACE=1 logs how long drag frames take */
static long long now_ms_(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* How many page turns between full refreshes. 0: never, until the screen changes. */
static int g_refresh_every = 8;

static int g_night;
static long long g_t_touch;
/* What present sends: g_s, or g_base directly when nothing is drawn over it, which saves a copy. */
static uint32_t *g_src;
/* What's in the framebuffer, in ordinary memory: reading the framebuffer itself is slow. Nothing else writes
 * to it while ink runs. */
static uint32_t *g_shadow;
static void present(int mode) {
    int W = g_fb.w, H = g_fb.h;
    long long t_start = g_trace ? now_ms_() : 0;
    int y0 = -1, y1 = -1, x0 = W, x1 = -1;
    static uint32_t *night;
    if (g_night && !night) night = malloc(sizeof(uint32_t) * (size_t)W);
    uint32_t *src = g_src ? g_src : g_s.px;
    g_src = 0;
    for (int y = 0; y < H; y++) {
        uint32_t *a = src + (size_t)y * g_s.stride, *b = g_shadow + (size_t)y * W, *out = g_fb.px + (size_t)y * g_fb.stride;
        if (g_night && night) {
            for (int x = 0; x < W; x++) night[x] = a[x] ^ 0xFFFFFFu;
            a = night;
        }
        if (!memcmp(a, b, W * 4)) continue;
        if (y0 < 0) y0 = y;
        y1 = y;
        int l = 0, r = W - 1;
        while (l < x0 && a[l] == b[l]) l++;
        while (r > x1 && a[r] == b[r]) r--;
        if (l < x0) x0 = l;
        if (r > x1) x1 = r;
        memcpy(b, a, W * 4);
        memcpy(out, a, W * 4);
    }
    int flash = mode == MODE_SCREEN;
    if (mode == MODE_PAGE && g_refresh_every && ++g_turns >= g_refresh_every) { g_turns = 0; flash = 1; }  /* clear ghosts */
    long long t1 = g_trace ? now_ms_() : 0;
    if (flash) {
        msync(g_map, g_maplen, MS_SYNC);
        int wf = surf_has_colour(g_shadow, W, 0, 0, W - 1, H - 1) ? EINK_GCC16 : EINK_GC16;
        refresh(0, 0, W, H, wf, 1, 0);
        if (g_trace) fprintf(stderr, "frame: flash waveform=%d diff=%lld total=%lld\n", wf, t1 - t_start, now_ms_() - t_start);
        return;
    }
    if (y0 < 0) return;
    msync(g_map, g_maplen, MS_SYNC);
    /* Never DU here: it forces every changed pixel to black or white, which shreds
     * anti-aliased text, greys and colour, and since the framebuffer is then already
     * right, no later diff would ever clean it up. MODE_FAST is a drag: same waveform,
     * but wait for the panel, so updates can't pile up and the next frame draws wherever
     * the finger has got to by then. */
    long long t0 = g_trace ? now_ms_() : 0;
    /* GCC16 wherever colour changed: about twice as slow as GC16, but much stronger colour. Not during a
     * drag, which has to keep up with the finger. GC16 for everything else. */
    int waveform = EINK_GC16;
    long long t_scan = 0;
    if (mode != MODE_FAST) {
        long long t2 = g_trace ? now_ms_() : 0;
        if (surf_has_colour(g_shadow, W, x0, y0, x1, y1)) waveform = EINK_GCC16;
        if (g_trace) t_scan = now_ms_() - t2;
    }
    refresh(x0, y0, x1 - x0 + 1, y1 - y0 + 1, waveform, 0, mode == MODE_FAST);
    if (g_trace) fprintf(stderr, "frame: mode=%d waveform=%d diff=%lld sync=%lld scan=%lld refresh=%lld %dx%d\n", mode, waveform, t1 - t_start, t0 - t1, t_scan, now_ms_() - t0, x1 - x0 + 1, y1 - y0 + 1);
}

/* ---------- library ---------- */

static void state_path(const char *base, const char *prefix, char *out, size_t cap) {
    char id[33]; doc_id(base, id);
    snprintf(out, cap, "%s/%s_%s", g_home, prefix, id);
}

static void book_paths(const Book *b, char *at, size_t n) {
    state_path(b->base, "at", at, n);
}

/* Reading position: byte offset + text length. Older builds stored a page index
 * at their one font size; turn it into an approximate offset, once. */
static int pos_load(const char *base, int *off_out, int *len_out) {
    char path[320], old[900];
    state_path(base, "at", path, sizeof path);
    size_t n = strlen(base);
    if (n > 5 && !strcmp(base+n-5, ".epub") && access(path, F_OK)) {
        char stem[800], prev[320];
        snprintf(stem, sizeof stem, "%.*s", (int)n-5, base);
        snprintf(prev, sizeof prev, "%s/at_%08x", g_home, fnv1a(stem));
        rename(prev, path);
    }
    FILE *f = fopen(path, "r");
    int off = 0, len = 0;
    if (f) {
        int ok = fscanf(f, "%d %d", &off, &len) == 2;
        fclose(f);
        if (ok && off >= 0 && len > 0 && off <= len) { *off_out = off; *len_out = len; return 1; }
    }
    if (n<=5 || strcmp(base+n-5,".epub")) return 0;
    snprintf(old, sizeof old, "%s/pos_%.*s", g_home, (int)n-5,base);
    int pg = read_int_file(old, -1);
    if (pg > 0 && pg < 900000) { *off_out = pg * 29 * 75; *len_out = 0; return 1; }
    return 0;
}

static void pos_save(const char *base, int off, int len) {
    char path[320];
    state_path(base, "at", path, sizeof path);
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "%d %d\n", off, len); fclose(f); }
}

static int fold_cmp(const char *a, const char *b) {
    for (;; a++, b++) {
        unsigned char x = ink_fold((unsigned char)*a), y = ink_fold((unsigned char)*b);
        if (x != y || !x) return (int)x - (int)y;
    }
}

static int book_cmp(const void *a, const void *b) {
    const Book *x = a, *y = b;
    if (x->hidden != y->hidden) return x->hidden - y->hidden;      /* matches first */
    int c = 0;
    if (g_filter == 5) c=0;
    else if (g_sort == SORT_TITLE) c = fold_cmp(x->title, y->title);
    else if (g_sort == SORT_AUTHOR) c = fold_cmp(x->author, y->author);
    else if (g_sort == SORT_PROGRESS) c = y->progress - x->progress;
    if (c) return c;
    if (x->last != y->last) return x->last > y->last ? -1 : 1;   /* most recent first */
    return fold_cmp(x->title, y->title);
}

/* Apply the library search and the sort. No disk, so it can run on every key. */
static void books_filter(void) {
    char *q = g_lib_q[0] ? enc(g_lib_q) : 0;
    g_nview = 0;
    for (int i = 0; i < g_nbooks; i++) {
        Book *b = &g_books[i];
        int o = 0;
        /* the file name too: it can hold what the cover says when the title doesn't */
        b->hidden = q && !ink_find(b->title, strlen(b->title), q, &o, 1) && !ink_find(b->author, strlen(b->author), q, &o, 1) &&
                    !ink_find(b->base, strlen(b->base), q, &o, 1);
        if ((g_filter>0 && g_filter<=3 && book_status(b)!=g_filter) ||
            (g_filter==4 && !b->favourite) || (g_filter==5 && !b->last) ||
            (g_filter==6 && strcmp(g_collection,b->collection))) b->hidden=1;
        if (!b->hidden) g_nview++;
    }
    free(q);
    g_lib_note[0]=0;
    char *collection=enc(g_collection);
    if (g_filter || g_lib_q[0]) snprintf(g_lib_note,sizeof g_lib_note,L("%s   \xB7   %d of %d"),g_filter==6 ? collection : ui_label(FILTERS[g_filter]),g_nview,g_nbooks);
    free(collection);
    if (g_library_full) snprintf(g_lib_note,sizeof g_lib_note,L("Library limit reached. Showing %d books."),g_nbooks);
    if (g_nbooks) qsort(g_books, g_nbooks, sizeof g_books[0], book_cmp);
}

static void shelf_load(Book *b) {
    char path[320], line[128];
    state_path(b->base, "shelf", path, sizeof path);
    read_str_file(path, line, sizeof line);
    if (strlen(line) >= 2 && (line[0]=='0' || line[0]=='1') && line[1]>='0' && line[1]<='3' && line[2]==':') {
        b->favourite=line[0]-'0'; b->status=line[1]-'0';
        snprintf(b->collection,sizeof b->collection,"%s",line+3);
    }
}

static void shelf_save(Book *b) {
    char path[320], line[128];
    state_path(b->base, "shelf", path, sizeof path);
    snprintf(line,sizeof line,"%d%d:%s",b->favourite,b->status,b->collection);
    FILE *f=fopen(path,"w");
    if (f) { fputs(line,f); fclose(f); }
}

static void books_refresh_meta(void) {
    for (int i = 0; i < g_nbooks; i++) {
        Book *b = &g_books[i];
        int off = 0, len = 0;
        b->progress = -1; b->last = 0;
        if (pos_load(b->base, &off, &len)) {
            if (len > 0) { b->progress = (int)((long long)off * 1000 / len); }
            else b->progress = 0;
            char at[320]; struct stat st;
            book_paths(b, at, sizeof at);
            if (stat(at, &st) == 0) b->last = st.st_mtime;
        }
    }
    books_filter();
}

static void load_books(void) {
    free(g_groups); g_groups = NULL; g_ngroups = 0;
    for (int i = 0; i < g_nbooks; i++) { free(g_books[i].title); free(g_books[i].author); free(g_books[i].base); }
    free(g_books); g_books = NULL; g_library_full = 0;
    g_nbooks = g_nview = 0;
    char path[320];
    snprintf(path, sizeof path, "%s/titles.txt", g_home);
    char *txt = slurp(path, 0);
    if (!txt) return;
    int cap = 1;
    for (char *p = txt; *p && cap < MAXTITLES; p++) if (*p == '\n') cap++;
    g_books = calloc((size_t)cap,sizeof *g_books);
    if (!g_books) { free(txt); g_library_full=1; g_nview=0; return; }
    char *line = txt;
    while (line && *line && g_nbooks < cap) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *p1 = strchr(line, '|');
        char *p2 = p1 ? strchr(p1 + 1, '|') : 0;
        if (p2 && doc_valid(p2+1)) {
            *p1 = 0; *p2 = 0;
            Book *b = &g_books[g_nbooks++];
            /* scan.sh copies these straight out of the OPF, entities and all */
            char *t = opds_xml_text(line, strlen(line)), *a = opds_xml_text(p1 + 1, strlen(p1 + 1));
            b->title = enc(t ? t : line);
            b->author = enc(a ? a : p1 + 1);
            free(t); free(a);
            b->base = xstrdup(p2 + 1);
            if (!b->title || !b->author || !b->base) {
                free(b->title); free(b->author); free(b->base);
                g_nbooks--;
                break;
            }
            shelf_load(b);
        }
        line = nl ? nl + 1 : 0;
    }
    g_library_full = line && *line;
    free(txt);
    books_refresh_meta();
}

static void library_scan(void) {
    char cmd[400];
    snprintf(cmd, sizeof cmd, "%s/bin/scan.sh '%s' >/dev/null 2>&1", g_home, g_home);
    system(cmd);
    load_books();
}

/* The extractor runs as a child: a corrupt or hostile book can crash or hang it
 * without taking the interface along. */
static char g_self[512];

static char g_cache_id[36];
static int g_zoom, g_pan_x, g_pan_y, g_manga;
static int g_zoom_image = -1;

static void book_img_dir(char *out, size_t n) {
    snprintf(out, n, "%s/cache/%s.img", g_home, g_cache_id);
}

/* Reflowed books are cached under their contents, so a replaced file is extracted again. */
static int cache_id_of(const char *base, char out[36]) {
    char file[900], digest[65];
    if (doc_fixed(base)) { doc_id(base,out); return 1; }
    snprintf(file,sizeof file,"/mnt/onboard/%s",base);
    if (!doc_digest(file,digest)) return 0;
    snprintf(out,36,"%d-%.32s",doc_format(base),digest);
    return 1;
}

static double cache_walk(int parent,const char *name,int depth,int clear,int *failed);

/* A book's entries in cache/ are its id and a dot, then the kind. */
static void cache_forget(const char *id) {
    char dir[300];
    snprintf(dir,sizeof dir,"%s/cache",g_home);
    int fd=open(dir,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if (fd<0) return;
    DIR *d=fdopendir(fd);
    if (!d) { close(fd); return; }
    size_t n=strlen(id);
    struct dirent *e;
    int failed=0;
    while ((e=readdir(d))) {
        if (strncmp(e->d_name,id,n) || e->d_name[n]!='.') continue;
        struct stat sb;
        if (fstatat(fd,e->d_name,&sb,AT_SYMLINK_NOFOLLOW)) continue;
        if (S_ISDIR(sb.st_mode)) cache_walk(fd,e->d_name,1,1,&failed);
        unlinkat(fd,e->d_name,S_ISDIR(sb.st_mode)?AT_REMOVEDIR:0);
    }
    closedir(d);
}

/* Older builds named an EPUB's caches after its path, without the extension. */
static int cache_legacy_id(const char *base, char out[9]) {
    size_t n=strlen(base);
    if (n<=5 || strcmp(base+n-5,".epub")) return 0;
    char stem[800];
    snprintf(stem,sizeof stem,"%.*s",(int)n-5,base);
    snprintf(out,9,"%08x",fnv1a(stem));
    return 1;
}

/* Translations and recaps cost a request, and their offsets are into the text: keep them
 * only when it is what they were made from. */
static void cache_migrate(const char *base, const char *text_path) {
    char legacy[9], path[320], now[320];
    if (!cache_legacy_id(base,legacy)) return;
    snprintf(path,sizeof path,"%s/cache/%s.v2.txt",g_home,legacy);
    char *was=slurp(path,0), *text=was ? slurp(text_path,0) : NULL;
    char *a=was ? layout_normal_text(was) : NULL, *b=text ? layout_normal_text(text) : NULL;
    if (a && b && !strcmp(a,b)) {
        const char *kinds[]={"tr2","recap"};
        for (int i=0;i<2;i++) {
            snprintf(path,sizeof path,"%s/cache/%s.%s",g_home,legacy,kinds[i]);
            snprintf(now,sizeof now,"%s/cache/%s.%s",g_home,g_cache_id,kinds[i]);
            if (access(now,F_OK)) rename(path,now);
        }
    }
    free(was); free(text); free(a); free(b);
    cache_forget(legacy);
}

static char *ensure_text(const char *base) {
    char path[320], imgdir[320], work[320], epub[900];
    snprintf(epub, sizeof epub, "/mnt/onboard/%s", base);
    if (!cache_id_of(base,g_cache_id)) { doc_id(base,g_cache_id); return NULL; }
    if (doc_fixed(base)) {
        int count=doc_pages(BIN_TMP "/ink-pages",epub);
        if (!count) return NULL;
        char *index=malloc((size_t)count*24+1);
        if (!index) return NULL;
        size_t used=0;
        for (int i=0;i<count;i++) used += (size_t)snprintf(index+used,24,"\021%05d\n",i);
        return index;
    }
    if (doc_format(base)==DOC_TEXT || doc_format(base)==DOC_MARKDOWN) return doc_text(epub);
    snprintf(path, sizeof path, "%s/cache/%s.v3.txt", g_home, g_cache_id);
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size > 0) return slurp(path, 0);

    book_img_dir(imgdir, sizeof imgdir);
    snprintf(work, sizeof work, "%s/tmp-epub", g_home);
    pid_t p = fork();
    if (p == 0) {
        alarm(300);
        execl(g_self, "ink", "extract", epub, path, imgdir, work, (char *)0);
        _exit(127);
    }
    if (p < 0) return 0;
    int rc = 0;
    waitpid(p, &rc, 0);
    if (!WIFEXITED(rc) || WEXITSTATUS(rc) != 0) return 0;
    cache_migrate(base, path);
    return slurp(path, 0);
}

/* ---------- covers ---------- */

/* Returns a malloc'd RGB thumbnail, generating and caching it when needed.
 * 0 when the book has no usable cover, which is cached too: a miss must not
 * re-extract the whole EPUB on every redraw. */
/* A site's logo isn't a cover: the title on a plain cover says more. */
static int cover_too_small(const char *path) {
    int w = 0, h = 0;
    return img_info(path, &w, &h) && w < 240 && h < 240;
}

static unsigned char *cover_get(const char *base, int *ow, int *oh) {
    char raw[320], dim[320], tmp[360];
    char file[900]; struct stat sb;
    snprintf(file,sizeof file,"/mnt/onboard/%s",base);
    unsigned int h0 = fnv1a(base);
    if (!stat(file,&sb)) h0 ^= (unsigned)sb.st_size ^ (unsigned)sb.st_mtime;
    snprintf(raw, sizeof raw, "%s/covers3/%08x.raw", g_home, h0);
    snprintf(dim, sizeof dim, "%s/covers3/%08x.dim", g_home, h0);

    FILE *d = fopen(dim, "r");
    if (d) {
        int w = 0, h = 0, n = fscanf(d, "%d %d", &w, &h);
        fclose(d);
        if (n == 2) {
            if (w <= 0 || h <= 0 || w > UI_COVER_W || h > UI_COVER_H) return 0;
            size_t need = (size_t)w * h * 3;
            FILE *r = fopen(raw, "rb");
            if (r) {
                unsigned char *buf = malloc(need);
                if (buf && fread(buf, 1, need, r) == need) {
                    fclose(r);
                    *ow = w; *oh = h;
                    return buf;
                }
                free(buf);
                fclose(r);
            }
        }
    }

    /* in a child, so a bad book can't take the interface with it */
    char epub[900], tmpimg[64], err[160] = "no cover";
    snprintf(epub, sizeof epub, "/mnt/onboard/%s", base);
    /* The UI and the background pass can both be here for one book. Sharing a file, one would decode
     * the image while the other writes it: half a cover, kept for good. */
    snprintf(tmpimg, sizeof tmpimg, "/tmp/ink-cover-%08x-%d.img", h0, (int)getpid());
    char wk[64];
    snprintf(wk, sizeof wk, "/tmp/ink-cover-%08x-%d.d", h0, (int)getpid());
    unsigned char *rgb = 0;
    int w = 0, h = 0, rc = COVER_NONE;
    if (doc_fixed(base)) {
        rgb = doc_render(BIN_TMP "/ink-pages",epub,0,UI_COVER_W,UI_COVER_H,&w,&h);
        goto store_cover;
    }
    if (doc_format(base) > DOC_KEPUB) return NULL;
    pid_t pid = fork();
    if (pid == 0) {
        alarm(60);
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) { dup2(dn, 1); }
        execl(g_self, "ink", "cover", epub, tmpimg, wk, (char *)0);
        _exit(COVER_NONE);
    }
    if (pid > 0) {
        int st = 0;
        waitpid(pid, &st, 0);
        if (WIFEXITED(st)) rc = WEXITSTATUS(st);
        else if (WIFSIGNALED(st) && WTERMSIG(st) != SIGALRM && WTERMSIG(st) != SIGKILL && WTERMSIG(st) != SIGTERM) {
            /* the child crashed on this book, which is all a bad image gets to do */
            fprintf(stderr, "cover %s: worker crashed\n", base);
            rc = COVER_NONE;
        } else {
            /* stopped, not finished: that says nothing about the book, so don't remember it */
            remove(tmpimg);
            *ow = *oh = 0;
            return 0;
        }
    }
    if (cover_too_small(tmpimg)) rc = COVER_NONE;
    /* a declared cover is whatever the book says it is; a guess must look like one */
    if (rc == COVER_DECLARED) rgb = img_load_fit(tmpimg, UI_COVER_W, UI_COVER_H, &w, &h);
    else if (rc == COVER_GUESS) rgb = img_load_scaled(tmpimg, UI_COVER_W, UI_COVER_H, &w, &h, err, sizeof err);
    remove(tmpimg);
    if (!rgb) { fprintf(stderr, "cover %s: %s\n", base, err); w = h = 0; }

store_cover:
    /* whole files only, the picture before the size that says it's there */
    snprintf(tmp, sizeof tmp, "%s.%d", raw, (int)getpid());
    if (rgb) {
        FILE *wr = fopen(tmp, "wb");
        if (wr) {
            int ok = fwrite(rgb, 1, (size_t)w * h * 3, wr) == (size_t)w * h * 3;
            if (fclose(wr) || !ok || rename(tmp, raw)) remove(tmp);
        }
    }
    snprintf(tmp, sizeof tmp, "%s.%d", dim, (int)getpid());
    FILE *wd = fopen(tmp, "w");
    if (wd) {
        fprintf(wd, "%d %d\n", w, h);
        if (fclose(wd) || rename(tmp, dim)) remove(tmp);
    }
    *ow = w; *oh = h;
    return rgb;
}

/* ---------- wi-fi ---------- */

#define WIFI_MAX 32
typedef struct { char raw[128]; char *shown; int rssi, secured, known, connected; } Net;
static Net  g_nets[WIFI_MAX];
static int  g_wn = 0;
static char g_wstate[300] = "";

static void wifi_status(char *ssid, size_t n, char *state, size_t sn, char *ip, size_t in) {
    ssid[0] = state[0] = ip[0] = 0;
    FILE *f = popen("wpa_cli -i wlan0 status 2>/dev/null", "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        chomp(line);
        if (!strncmp(line, "ssid=", 5)) snprintf(ssid, n, "%s", line + 5);
        else if (!strncmp(line, "wpa_state=", 10)) snprintf(state, sn, "%s", line + 10);
        else if (!strncmp(line, "ip_address=", 11)) snprintf(ip, in, "%s", line + 11);
    }
    pclose(f);
}

static int g_wifi_off;
static long long now_ms(void);
static char g_self[512];

static void wifi_state_line(void) {
    if (g_wifi_off) { snprintf(g_wstate, sizeof g_wstate, L("Off")); return; }
    char ssid[128], st[48], ip[48];
    wifi_status(ssid, sizeof ssid, st, sizeof st, ip, sizeof ip);
    char *e = enc(ssid);
    if (!st[0]) snprintf(g_wstate, sizeof g_wstate, L("Starting Wi-Fi\x85"));
    else if (!strcmp(st, "COMPLETED") && ip[0]) snprintf(g_wstate, sizeof g_wstate, L("Connected to %s  \xB7  %s"), e, ip);
    else if (!strcmp(st, "COMPLETED")) snprintf(g_wstate, sizeof g_wstate, L("Connected to %s, getting an address\x85"), e);
    else snprintf(g_wstate, sizeof g_wstate, L("Not connected"));
    free(e);
}

/* wpa_cli prints \xNN and \\ escapes */
static void wpa_unescape(const char *in, char *out, size_t n) {
    size_t o = 0;
    for (const char *p = in; *p && o + 1 < n; ) {
        if (p[0] == '\\' && p[1] == 'x' && p[2] && p[3]) {
            char hx[3] = { p[2], p[3], 0 };
            out[o++] = (char)strtol(hx, 0, 16);
            p += 4;
        } else if (p[0] == '\\' && p[1]) { out[o++] = p[1]; p += 2; }
        else out[o++] = *p++;
    }
    out[o] = 0;
}

static int known_network_id(const char *raw) {
    FILE *f = popen("wpa_cli -i wlan0 list_networks 2>/dev/null", "r");
    if (!f) return -1;
    char line[320];
    int id = -1;
    fgets(line, sizeof line, f);    /* header */
    while (fgets(line, sizeof line, f)) {
        chomp(line);
        char *t1 = strchr(line, '\t');
        if (!t1) continue;
        char *t2 = strchr(t1 + 1, '\t');
        if (t2) *t2 = 0;
        char clean[128];
        wpa_unescape(t1 + 1, clean, sizeof clean);
        if (!strcmp(clean, raw)) { id = atoi(line); break; }
    }
    pclose(f);
    return id;
}

static int net_cmp(const void *a, const void *b) {
    const Net *x = a, *y = b;
    if (x->connected != y->connected) return y->connected - x->connected;
    if (x->known != y->known) return y->known - x->known;
    return y->rssi - x->rssi;
}

static void wifi_scan(void) {
    for (int i = 0; i < g_wn; i++) free(g_nets[i].shown);
    g_wn = 0;
    char cur[128], st[48], ip[48];
    wifi_status(cur, sizeof cur, st, sizeof st, ip, sizeof ip);
    system("wpa_cli -i wlan0 scan >/dev/null 2>&1; sleep 3");
    FILE *f = popen("wpa_cli -i wlan0 scan_results 2>/dev/null", "r");
    if (f) {
        char line[512];
        fgets(line, sizeof line, f);      /* header */
        while (g_wn < WIFI_MAX && fgets(line, sizeof line, f)) {
            chomp(line);
            /* bssid \t freq \t signal \t flags \t ssid */
            char *fld[5]; int n = 0; char *p = line;
            fld[n++] = p;
            while (n < 5 && (p = strchr(p, '\t'))) { *p++ = 0; fld[n++] = p; }
            if (n < 5 || !fld[4][0]) continue;
            char raw[128];
            wpa_unescape(fld[4], raw, sizeof raw);
            if (!raw[0]) continue;
            int sig = atoi(fld[2]), dup = 0;
            for (int i = 0; i < g_wn; i++)
                if (!strcmp(g_nets[i].raw, raw)) { if (sig > g_nets[i].rssi) g_nets[i].rssi = sig; dup = 1; break; }
            if (dup) continue;
            Net *w = &g_nets[g_wn++];
            snprintf(w->raw, sizeof w->raw, "%s", raw);
            w->shown = enc(raw);
            w->rssi = sig;
            w->secured = strstr(fld[3], "WPA") || strstr(fld[3], "WEP") || strstr(fld[3], "SAE");
            w->connected = !strcmp(st, "COMPLETED") && !strcmp(cur, raw);
            w->known = 0;
        }
        pclose(f);
    }
    for (int i = 0; i < g_wn; i++) g_nets[i].known = known_network_id(g_nets[i].raw) >= 0;
    qsort(g_nets, g_wn, sizeof g_nets[0], net_cmp);
    wifi_state_line();
    fprintf(stderr, "wifi: %d networks; %s\n", g_wn, g_wstate);
}

/* Wait for association and then a DHCP address. Returns 1 when online. */
static int wifi_wait(const char *want) {
    char ssid[128], st[48], ip[48];
    int assoc = 0;
    for (int t = 0; t < 25; t++) {
        sleep(1);
        wifi_status(ssid, sizeof ssid, st, sizeof st, ip, sizeof ip);
        if (!strcmp(st, "COMPLETED") && !strcmp(ssid, want)) { assoc = 1; break; }
    }
    if (!assoc) return 0;
    system("pgrep dhcpcd >/dev/null 2>&1 || dhcpcd -z wlan0 >/dev/null 2>&1 &");
    for (int t = 0; t < 20; t++) {
        wifi_status(ssid, sizeof ssid, st, sizeof st, ip, sizeof ip);
        if (ip[0]) return 1;
        sleep(1);
    }
    return 1;  /* associated even if DHCP is slow; the status line says so */
}

/* Hex for the SSID so no character can break quoting; the passphrase is shell
 * quoted. It is never logged. */
static int wifi_join(const char *raw, const char *psk) {
    int id = known_network_id(raw), added = 0;
    char cmd[1400], hex[260] = "", qp[400];
    for (const unsigned char *p = (const unsigned char *)raw; *p && strlen(hex) < 256; p++)
        sprintf(hex + strlen(hex), "%02x", *p);
    if (id < 0 || psk) {
        if (id < 0) {
            FILE *f = popen("wpa_cli -i wlan0 add_network 2>/dev/null | tail -1", "r");
            char b[32] = "";
            if (f) { fgets(b, sizeof b, f); pclose(f); }
            if (b[0] < '0' || b[0] > '9') return 0;
            id = atoi(b);
            added = 1;
        }
        snprintf(cmd, sizeof cmd, "wpa_cli -i wlan0 set_network %d ssid %s >/dev/null 2>&1", id, hex);
        system(cmd);
        if (psk && *psk) {
            char quoted[200];
            snprintf(quoted, sizeof quoted, "\"%s\"", psk);
            sq(qp, sizeof qp, quoted);
            snprintf(cmd, sizeof cmd, "wpa_cli -i wlan0 set_network %d psk %s >/dev/null 2>&1", id, qp);
        } else {
            snprintf(cmd, sizeof cmd, "wpa_cli -i wlan0 set_network %d key_mgmt NONE >/dev/null 2>&1", id);
        }
        system(cmd);
    }
    snprintf(cmd, sizeof cmd, "wpa_cli -i wlan0 select_network %d >/dev/null 2>&1", id);
    system(cmd);
    int ok = wifi_wait(raw);
    fprintf(stderr, "wifi: join ok=%d psk_len=%d\n", ok, psk ? (int)strlen(psk) : 0);
    /* select_network disables every other network; put them back so saved
     * networks still auto-connect after this */
    if (!ok && added) {
        snprintf(cmd, sizeof cmd, "wpa_cli -i wlan0 remove_network %d >/dev/null 2>&1", id);
        system(cmd);
    }
    system("wpa_cli -i wlan0 enable_network all >/dev/null 2>&1; wpa_cli -i wlan0 save_config >/dev/null 2>&1");
    return ok;
}

static int g_wifi_off = 0;

static void wifi_off_path(char *p, size_t n) { snprintf(p, n, "%s/wifi-off", g_home); }

static void wifi_off_load(void) {
    char p[320];
    wifi_off_path(p, sizeof p);
    g_wifi_off = access(p, F_OK) == 0;
}

static void wifi_off_save(void) {
    char p[320];
    wifi_off_path(p, sizeof p);
    if (g_wifi_off) { FILE *f = fopen(p, "w"); if (f) fclose(f); }
    else remove(p);
    sync();
}

/* Stays disconnected until a network is chosen or the radio next comes up: waking
 * restarts the supplicant, which rejoins saved networks. */
static void wifi_disconnect(void) {
    system("wpa_cli -i wlan0 disconnect >/dev/null 2>&1");
    fprintf(stderr, "wifi: disconnect\n");
}

/* Removes the network and its password from wpa_supplicant.conf. */
static void wifi_forget(const char *raw) {
    int id = known_network_id(raw);
    if (id < 0) return;
    char cmd[160];
    snprintf(cmd, sizeof cmd, "wpa_cli -i wlan0 remove_network %d >/dev/null 2>&1; wpa_cli -i wlan0 save_config >/dev/null 2>&1", id);
    system(cmd);
    fprintf(stderr, "wifi: forget id=%d\n", id);
}

/* ---------- app state ---------- */

enum { SC_HOME = 0, SC_READER, SC_SETTINGS, SC_WIFI, SC_PASS, SC_USB, SC_OPDS, SC_TOC, SC_LANG, SC_EXPLAIN,
       SC_SEARCH, SC_DEVICE, SC_STATS, SC_WAKES, SC_AI, SC_AIPICK, SC_BOOKAI, SC_NOTEBOOKS, SC_FIXLIB, SC_GENERAL, SC_ABOUT, SC_TZ, SC_LICENSES, SC_LICENSE, SC_VIEW, SC_DETAILS, SC_SUMMARY, SC_COLLECTIONS, SC_UILANG };
enum { KB_WIFI = 0, KB_URL, KB_USER, KB_SECRET, KB_NOTE, KB_SEARCH, KB_LIBQ, KB_COLLECTION };

/* search inside the open book */
#define FOUND_MAX 400
static int  g_found[FOUND_MAX], g_nfound, g_found_first;
static char g_found_q[160], g_found_sub[300];
static int  g_hit_off, g_hit_len;      /* the match being looked at, highlighted until the next turn */
static int g_kb_for = KB_WIFI, g_kb_reveal = 0;
static int g_kb_lang = KB_LATIN, g_kb_choosing = 0;    /* the keyboard chosen with the globe, and is the list open */
/* Notes and search are the reader's own text. Passwords, addresses and the library stay Latin. */
static int kb_globe(void) { return g_kb_for == KB_COLLECTION || g_kb_for == KB_NOTE || g_kb_for == KB_SEARCH; }
static int kb_cur(void) { return kb_globe() ? g_kb_lang : KB_LATIN; }
enum { OV_NONE = 0, OV_MENU, OV_BRIGHT, OV_FONT, OV_GOTO, OV_CARD, OV_LIBSEARCH };
enum { DLG_NONE = 0, DLG_POWER, DLG_USB, DLG_INFO, DLG_NET, DLG_CATCHUP, DLG_RECAP, DLG_CLEAR_STATS, DLG_SEND_TR, DLG_SEND_LANG, DLG_SEND_DIGEST, DLG_DELETE, DLG_RESET1, DLG_RESET2, DLG_KEY_REMOVE, DLG_CACHE };
static int g_key_rm;
/* Shown each time, before translation, a recap or a digest sends anything. */
#define AI_SEND_NOTICE N_("This sends passages from your book to the provider you chose, using your key. Only use it on public-domain books or documents you have the right to use this way.")

static int  g_screen = SC_HOME, g_overlay = OV_NONE, g_dialog = DLG_NONE;
static char g_dlg_title[200], g_dlg_body[1400];
static char g_dlg_net_raw[128]; static int g_dlg_net_connected = 0;
static int  g_grid_page = 0;
static char g_cur[800];
static int g_detail, g_detail_marks;
enum { DET_OPEN, DET_NOTES, DET_FAVOURITE, DET_STATUS, DET_COLLECTION, DET_SHOW, DET_PUBLISHER, DET_SERIES, DET_LANGUAGE,
       DET_SYNOPSIS, DET_DELETE, DET_ROWS };
static EpubInfo g_info;
static char g_size[48];

/* Book metadata is UTF-8, and the interface fonts are CP1252. */
static void info_for_display(EpubInfo *info) {
    char *fields[]={info->publisher,info->series,info->language,info->synopsis};
    size_t caps[]={sizeof info->publisher,sizeof info->series,sizeof info->language,sizeof info->synopsis};
    for (int i=0;i<4;i++) {
        char *e=enc(fields[i]);
        snprintf(fields[i],caps[i],"%s",e);
        free(e);
    }
}
static char *g_cur_title = 0;
static int  g_page = 0, g_pages = 0, g_line_h = 0;
static Layout g_L;
static int  g_layout_valid = 0;
static char *g_text = 0;
static int  g_drag = 0;
static int  g_back_page = -1, g_back_turns = 0, g_goto_page = 0, g_toc_first = 0;

static int  g_base_dirty = 1, g_dirty = 1, g_mode = MODE_SCREEN;
static int  g_light_prev = -1;

static char g_pass_ssid[128];
static char *g_pass_shown = 0;
static char g_pass_buf[1024];
static int  g_pass_shift = 0, g_pass_caps = 0, g_pass_sym = 0;
static const char *g_pass_hint = "";

static int  g_touch_fd = -1;

/* The next page, drawn ahead. Anything that redraws the page beyond turning it discards this, which is what keeps it right. */
static Surface g_pre;
static int g_pre_ok, g_pre_page, g_pre_keep, g_pre_dir = 1;
static void invalidate(int mode) { g_base_dirty = 1; g_dirty = 1; g_mode = mode; if (!g_pre_keep) g_pre_ok = 0; }
static void repaint(int mode)    { g_dirty = 1; g_mode = mode; }

static void font_load_saved(void) {
    char path[320];
    snprintf(path, sizeof path, "%s/fontpx", g_home);
    int px = read_int_file(path, 42), best = 0, bestd = 9999;
    for (int i = 0; i < ink_font_count(); i++) {
        int d = ink_font_px_of(i) - px; if (d < 0) d = -d;
        if (d < bestd) { bestd = d; best = i; }
    }
    ink_font_select(best);
}

static void font_save(void) {
    char path[320];
    snprintf(path, sizeof path, "%s/fontpx", g_home);
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "%d\n", ink_font_px()); fclose(f); }
}

/* ---- reading settings ---- */
static const int SPACING_PCT[3] = { 130, 150, 180 };
static const char *const SPACING_NAMES[3] = { N_("Compact"), N_("Normal"), N_("Relaxed") };
static const int MARGIN_PX[3] = { 44, 76, 124 };
static const char *const MARGIN_NAMES[3] = { N_("Narrow"), N_("Normal"), N_("Wide") };
static int g_spacing_i = 1, g_margin_i = 1;

static int g_hyphen = 1, g_justify_on = 1, g_weight_i = 0;

/* The patterns for this book, worked out once: its tag, checked against its text. */
static char g_book_hy[16];
static void book_hy_load(const char *base) {
    char path[320], tag[32], work[320], epub[900];
    g_book_hy[0] = 0;
    if (!g_text || doc_fixed(base)) return;
    snprintf(path, sizeof path, "%s/cache/%s.hy", g_home, g_cache_id);
    FILE *f = fopen(path, "r");
    if (f) {
        if (fscanf(f, "%15s", g_book_hy) != 1) g_book_hy[0] = 0;
        fclose(f);
        if (!strcmp(g_book_hy, "-")) g_book_hy[0] = 0;
        return;
    }
    snprintf(work, sizeof work, "%s/tmp-lang", g_home);
    snprintf(epub, sizeof epub, "/mnt/onboard/%s", base);
    tag[0] = 0;
    if (doc_format(base) <= DOC_KEPUB) epub_language(epub, work, tag, sizeof tag);
    snprintf(g_book_hy, sizeof g_book_hy, "%s", hy_choose(tag, g_text, strlen(g_text)));
    fprintf(stderr, "hyph: %s tag=%s uses %s\n", base, tag, g_book_hy[0] ? g_book_hy : "none");
    f = fopen(path, "w");
    if (f) { fprintf(f, "%s\n", g_book_hy[0] ? g_book_hy : "-"); fclose(f); }
}

static void layout_reader(int keep_off) {
    if (g_layout_valid) { layout_free(&g_L); g_layout_valid = 0; }
    if (!g_text) return;
    hy_set(g_hyphen ? g_book_hy : 0);
    g_line_h = ink_font_px() * SPACING_PCT[g_spacing_i] / 100;
    int fixed=doc_fixed(g_cur);
    if (layout_build(&g_L, g_text, fixed ? UI_W : UI_W - 2 * UI_READ_MX,
                     fixed ? UI_H : UI_H - UI_READ_T - UI_READ_B, g_line_h) <= 0) { layout_free(&g_L); return; }
    g_pages = layout_page_count(&g_L);
    g_page = layout_page_for_offset(&g_L, keep_off);
    g_layout_valid = 1;
    fprintf(stderr, "layout: %d pages, %d chapters, font %dpx\n", g_pages, g_L.nchapters, ink_font_px());
}

static void save_position(void) {
    if (!g_layout_valid || !g_cur[0]) return;
    int off = layout_offset_of_page(&g_L, g_page);
    if (doc_fixed(g_cur) && g_page + 1 == g_pages) off = (int)g_L.text_len;
    pos_save(g_cur, off, (int)g_L.text_len);
}

/* ---- book images: decode on demand, keep a few, a page turn back shouldn't wait ---- */
#define IMG_SLOTS 6
typedef struct { int n, w, h, bw, bh; unsigned char *rgb; unsigned use; } ImgSlot;
static ImgSlot g_imgs[IMG_SLOTS];
static unsigned g_img_clock = 0;

static void imgs_clear(void) {
    for (int i = 0; i < IMG_SLOTS; i++) { free(g_imgs[i].rgb); memset(&g_imgs[i], 0, sizeof g_imgs[i]); }
}

static int image_at(int sx,int sy) {
    if (doc_fixed(g_cur)) return g_page;
    if (g_zoom_image >= 0) return g_zoom_image;
    if (!g_layout_valid || g_page < 0 || g_page >= g_L.npages) return -1;
    int y=UI_READ_T;
    int end=g_page+1<g_L.npages ? g_L.page_first[g_page+1] : g_L.nlines;
    for (int i=g_L.page_first[g_page];i<end;i++) {
        if ((g_L.line_flags[i]&LINE_SPACER) && y==UI_READ_T) continue;
        if ((g_L.line_flags[i]&LINE_IMAGE) && sy>=y && sy<y+g_L.line_h[i] &&
            abs(sx-UI_W/2)<=g_L.line_len[i]/2) return g_L.line_img[i];
        y+=g_L.line_h[i];
    }
    return -1;
}

static int pan(int p,int size,int screen) {
    if (size<=screen) return (screen-size)/2;
    return p>0 ? 0 : p<screen-size ? screen-size : p;
}

static void draw_book_image(void *ctx, Surface *s, int n, int x, int y, int w, int h) {
    (void)ctx;
    ImgSlot *slot = 0, *old = &g_imgs[0];
    int full=doc_fixed(g_cur) || g_zoom_image>=0;
    int bw=full && g_zoom==2 ? 2*UI_W : w;
    int bh=full && g_zoom ? (g_zoom==1 ? 4096 : 2*UI_H) : h;
    for (int i = 0; i < (full ? 2 : IMG_SLOTS); i++) {
        if (g_imgs[i].rgb && g_imgs[i].n == n && g_imgs[i].bw==bw && g_imgs[i].bh==bh) { slot = &g_imgs[i]; break; }
        if (g_imgs[i].use < old->use) old = &g_imgs[i];
    }
    if (!slot) {
        char dir[320], path[360];
        book_img_dir(dir, sizeof dir);
        snprintf(path, sizeof path, "%s/%d.img", dir, n);
        free(old->rgb);
        memset(old, 0, sizeof *old);
        int dw = 0, dh = 0;
        if (doc_fixed(g_cur)) {
            char file[900]; snprintf(file,sizeof file,"/mnt/onboard/%s",g_cur);
            old->rgb=doc_render(BIN_TMP "/ink-pages",file,n,bw,bh,&dw,&dh);
        } else if (full) old->rgb = img_load_zoom(path, bw, bh, &dw, &dh);
        else old->rgb = img_load_fit(path, bw, bh, &dw, &dh);
        old->bw=bw; old->bh=bh;
        if (!old->rgb) {
            surf_fill(s, x, y, w, h, COL_FILL);
            draw_icon_scaled(s, ICO_BOOK, x + w / 2, y + h / 2, 60, COL_HAIR);
            return;
        }
        old->n = n; old->w = dw; old->h = dh;
        slot = old;
    }
    slot->use = ++g_img_clock;
    if (full) {
        g_pan_x=pan(g_pan_x,slot->w,UI_W);
        g_pan_y=pan(g_pan_y,slot->h,UI_H);
        blit_rgb(s,g_pan_x,g_pan_y,slot->rgb,slot->w,slot->h);
        return;
    }
    blit_rgb(s, x + (w - slot->w) / 2, y + (h - slot->h) / 2, slot->rgb, slot->w, slot->h);
    surf_rect(s, x + (w - slot->w) / 2, y + (h - slot->h) / 2, slot->w, slot->h, COL_HAIR);
}

static void show_message(int icon, const char *title, const char *body) {
    ui_message(&g_s, icon, title, body);
    present(MODE_UI);
    memcpy(g_base.px, g_s.px, (size_t)g_s.h * g_s.stride * 4);
}

static int ai_key_present(void);
static int wifi_is_up(void);
/* Back after this long, with something read: offer a recap. */
#define CATCHUP_AFTER_S (3 * 86400)

static void open_book(int i) {
    if (i < 0 || i >= g_nbooks) return;
    int offer = g_books[i].last && time(0) - g_books[i].last >= CATCHUP_AFTER_S && g_books[i].progress >= 10;
    snprintf(g_cur, sizeof g_cur, "%s", g_books[i].base);
    g_zoom = g_pan_x = g_pan_y = 0;
    g_zoom_image = -1;
    char pref[320];
    state_path(g_cur,"rtl",pref,sizeof pref);
    g_manga=read_int_file(pref,0)==1;
    g_hit_len = 0;
    g_found_q[0] = 0;       /* a search belongs to the book it was made in */
    free(g_cur_title); g_cur_title = xstrdup(g_books[i].title);
    show_message(ICO_BOOK, L("Opening"), g_books[i].title);
    free(g_text);
    imgs_clear();
    g_back_page = -1;
    g_text = ensure_text(g_cur);
    book_hy_load(g_cur);
    int off = 0, len = 0;
    pos_load(g_cur, &off, &len);
    layout_reader(off);
    /* a position from an older extraction: keep the same fraction of the book */
    if (g_layout_valid && len > 0 && (size_t)len != g_L.text_len) {
        /* saved before text was UTF-8, which maps exactly; else an older extraction */
        int mapped = len == layout_legacy_len(&g_L) ? layout_from_legacy(&g_L, off)
                                                    : (int)((long long)off * (long long)g_L.text_len / len);
        g_page = layout_page_for_offset(&g_L, mapped);
    }
    book_opened();
    input_discard(g_touch_fd);
    if (!g_layout_valid) {
        g_cur[0]=0;
        snprintf(g_dlg_title, sizeof g_dlg_title, L("Can't open this book"));
        snprintf(g_dlg_body, sizeof g_dlg_body, L("The file is damaged, protected or unsupported."));
        g_dialog = DLG_INFO;
        g_screen = SC_HOME;
    } else {
        save_position();
        g_screen = SC_READER;
        if (offer && !doc_fixed(g_cur) && ai_key_present() && wifi_is_up()) g_dialog = DLG_CATCHUP;
    }
    invalidate(MODE_SCREEN);
}

/* ---- reading stats: plain text on storage, one line a day ---- */
#define STATS_FILE "/mnt/onboard/ink/reading-stats.txt"
#define STATS_MAX 800
#define STATS_GAP 180       /* seconds: longer than this on one page means nobody was reading */
typedef struct { char day[11]; int secs, pages; } StatDay;
static StatDay g_stats[STATS_MAX];
static int g_nstats, g_stats_dirty;
static time_t g_stat_last;

static void stats_load(void) {
    FILE *f = fopen(STATS_FILE, "r");
    g_nstats = 0;
    if (!f) return;
    char line[80];
    while (g_nstats < STATS_MAX && fgets(line, sizeof line, f)) {
        StatDay *d = &g_stats[g_nstats];
        if (sscanf(line, "%10s %d %d", d->day, &d->secs, &d->pages) == 3 && d->day[0] != '#') g_nstats++;
    }
    fclose(f);
}

static void stats_save(void) {
    if (!g_stats_dirty) return;
    FILE *f = fopen(STATS_FILE ".new", "w");
    if (!f) return;
    fputs("# date seconds pages\n", f);
    for (int i = 0; i < g_nstats; i++) fprintf(f, "%s %d %d\n", g_stats[i].day, g_stats[i].secs, g_stats[i].pages);
    fclose(f);
    if (rename(STATS_FILE ".new", STATS_FILE) == 0) g_stats_dirty = 0;
}

static void stats_clear(void) {
    g_nstats = 0;
    g_stat_last = 0;        /* or the next turn counts the time spent here as reading */
    g_stats_dirty = 1;
    stats_save();
}

/* a page was turned: the time since the last turn was reading, if it wasn't too long */
static void stats_turn(void) {
    time_t now = time(0);
    long dt = (long)(now - g_stat_last);
    int fresh = !g_stat_last;
    g_stat_last = now;
    if (fresh || dt < 0 || dt > STATS_GAP) return;
    char day[16];
    struct tm tmv; localtime_r(&now, &tmv);
    strftime(day, sizeof day, "%Y-%m-%d", &tmv);
    if (!g_nstats || strcmp(g_stats[g_nstats - 1].day, day)) {
        if (g_nstats == STATS_MAX) { memmove(g_stats, g_stats + 1, sizeof g_stats[0] * (STATS_MAX - 1)); g_nstats--; }
        memset(&g_stats[g_nstats], 0, sizeof g_stats[0]);
        snprintf(g_stats[g_nstats].day, sizeof g_stats[0].day, "%s", day);
        g_nstats++;
    }
    g_stats[g_nstats - 1].secs += (int)dt;
    g_stats[g_nstats - 1].pages++;
    g_stats_dirty = 1;
}

static void stats_sum(int days, long *secs, long *pages) {
    char from[16] = "";
    if (days > 0) {
        time_t t = time(0) - (time_t)(days - 1) * 86400;
        struct tm tmv; localtime_r(&t, &tmv);
        strftime(from, sizeof from, "%Y-%m-%d", &tmv);
    }
    *secs = *pages = 0;
    for (int i = 0; i < g_nstats; i++)
        if (strcmp(g_stats[i].day, from) >= 0) { *secs += g_stats[i].secs; *pages += g_stats[i].pages; }
}

static void fmt_duration(long secs, char *o, size_t n) {
    long m = (secs + 30) / 60;
    if (m >= 60) snprintf(o, n, L("%ldh %ldm"), m / 60, m % 60);
    else snprintf(o, n, L("%ld min"), m);
}

static void stats_today_text(char *o, size_t n) {
    long s, p;
    stats_sum(1, &s, &p);
    if (s) { char d[64]; fmt_duration(s, d, sizeof d); snprintf(o, n, L("%s today"), d); }
    else o[0] = 0;
}

/* Leaving a book ends translation: the next one starts as itself, and spends nothing. */
static void tr_book_closed(void);

static void go_home(void) {
    save_position();
    stats_save();
    tr_book_closed();
    if (g_screen != SC_HOME) { books_refresh_meta(); g_grid_page = 0; }
    g_screen = SC_HOME;
    invalidate(MODE_SCREEN);
}

static void go_wifi(void) {
    if (g_wifi_off) {
        g_screen = SC_WIFI;
        invalidate(MODE_SCREEN);
        return;
    }
    show_message(ICO_WIFI, L("Looking for networks"), "");
    wifi_scan();
    input_discard(g_touch_fd);
    g_screen = SC_WIFI;
    invalidate(MODE_SCREEN);
}

/* ---------- the visible folder: /mnt/onboard/ink ---------- */

#define INK_PUB   "/mnt/onboard/ink"
#define INK_KEYS  "/etc/ink-keys"   /* root only: storage is what a computer sees over USB */
/* The two key files sit side by side. An older ink/ai-key.txt is the Anthropic one. */
static AiSettings g_ai;
static void ai_keys_migrate(void) {
    if (access(INK_PUB "/anthropic-key.txt", F_OK) != 0 && access(INK_PUB "/ai-key.txt", F_OK) == 0)
        rename(INK_PUB "/ai-key.txt", INK_PUB "/anthropic-key.txt");
}
/* "The key in ink/x wasn't accepted." for whichever is in use */
static const char *ai_key_rejected(const char *tail) {
    static char b[700];
    int p = ai_effective(&g_ai, INK_KEYS);
    snprintf(b, sizeof b, L("Your key wasn't accepted. To replace it, put a new one in ink/%s over USB.%s"), ai_key_filename(p < 0 ? g_ai.provider : p), tail);
    return b;
}
static void ai_worker_key(char *path, size_t n, int *provider, const char **model, const char **effort) {
    AiSettings s;
    ai_settings_load(g_home, &s);
    int p = ai_effective(&s, INK_KEYS);
    if (p < 0) p = s.provider;
    snprintf(path, n, INK_KEYS "/%s", ai_key_filename(p));
    *provider = p;
    static char m[64];
    snprintf(m, sizeof m, "%s", s.model[p]);
    *model = m;
    static char e[8];
    snprintf(e, sizeof e, "%s", ai_effort_for(&s, p));
    *effort = e;
}

static void pub_folder_setup(void) {
    mkdir(INK_PUB, 0755);
    mkdir(INK_PUB "/notes", 0755);
    {
        static const char README[] = "ink keeps the things you might want on a computer here.\n\n"
                  "Books go outside this folder. Use EPUB, KEPUB, TXT, Markdown, CBZ or PDF.\n\n"
                  "sleep.jpg and off.jpg  Custom sleep and power-off pictures. PNG works too.\n\n"
                  "dictionary.tsv  One word, a tab and its definition on each line. Save as UTF-8.\n\n"
                  "notes/      Your bookmarks, highlights and notes. Copy these plain text files off any\n"
                  "            time. If you delete a block, it's gone from the book too.\n\n"
                  "fonts/      Reading fonts: copy .ttf or .otf files here, then choose one under Text > Font.\n\n"
                  "reading-stats.txt  Your reading time: date, seconds, pages.\n\n"
                  "notes/*.digest.txt  A digest of your highlights, when you ask for one from AI in a book.\n\n"
                  "anthropic-key.txt  To translate pages or explain a passage, make a file with one of these\n"
                  "openai-key.txt     names here, with your API key on one line. Keys come from\n"
                  "                   console.anthropic.com and platform.openai.com. When you eject, ink moves the\n"
                  "                   key into the Kobo's system, where a computer can't read it, and deletes the\n"
                  "                   file. Then open a book and choose Go to > AI > Translate pages.\n\n"
                  "            Choose the model, and which service to use if you have both, in Settings > AI.\n\n"
                  "            The text of what you read is sent to that company, and your account is billed\n"
                  "            for it.\n";
        /* an update can change this text, and it isn't worth a write to storage on every start */
        char *had = slurp(INK_PUB "/README.txt", 0);
        if (!had || strcmp(had, README)) {
            FILE *f = fopen(INK_PUB "/README.txt", "w");
            if (f) { fputs(README, f); fclose(f); }
        }
        free(had);
    }
}

/* Any key the owner has just put on storage. Returns how many moved. */
static int ai_keys_absorb(void) {
    int n = 0;
    for (int p = 0; p < AI_NPROVIDERS; p++) {
        int r = ai_key_absorb(p, INK_PUB, INK_KEYS);
        if (r > 0) n++;
        else if (r < 0) fprintf(stderr, "ai: couldn't store a key: %s\n", strerror(errno));
    }
    return n;
}

static int ai_key_present(void) {
    return ai_effective(&g_ai, INK_KEYS) >= 0;
}

/* ---------- highlights + notes ---------- */

#define COL_MARK_HL  UI_RGB(0xFF, 0xEC, 0x8C)
#define COL_MARK_NOTE UI_RGB(0xBF, 0xE6, 0xD2)
#define COL_MARK_SEL UI_RGB(0xC8, 0xC8, 0xC8)

static Mark *g_marks = 0;
static int   g_nmarks = 0;
static int   g_sel = 0, g_sel_a = 0, g_sel_b = 0, g_sel_anchor_a = 0, g_sel_anchor_b = 0;
static int   g_card_mark = -1;            /* the card is about this mark, or a new selection */
static char  g_card_title[200], g_card_body[1800];
static int   g_toc_tab = 0;

static void notes_path(char *p, size_t n) {
    char name[160], id[33];
    doc_id(g_cur,id);
    const char *b = strrchr(g_cur, '/');
    opds_safe_name(b ? b + 1 : g_cur, name, sizeof name);
    snprintf(p, n, INK_PUB "/notes/%s-%s.txt", name,id);
    /* Preserve legacy annotations only when their original owner is unambiguous. */
    if (!access(p,F_OK) || g_library_full || !doc_legacy_name(g_cur,name,sizeof name)) return;
    char old[320];
    snprintf(old,sizeof old,INK_PUB "/notes/%s.txt",name);
    if (access(old,F_OK)) return;
    int matches=0;
    for (int i=0;i<g_nbooks;i++) {
        char safe[160];
        if (doc_legacy_name(g_books[i].base,safe,sizeof safe) && !strcasecmp(safe,name)) matches++;
    }
    if (matches==1) rename(old,p);
}

static void marks_load(void) {
    notes_free(g_marks, g_nmarks);
    g_marks = 0; g_nmarks = 0;
    char p[320];
    notes_path(p, sizeof p);
    char *t = slurp(p, 0);
    if (t) { g_nmarks = notes_parse(t, &g_marks); free(t); }
    /* from before text was UTF-8 */
    for (int i = 0; g_layout_valid && i < g_nmarks; i++) {
        Mark *m = &g_marks[i];
        if (m->utf8) continue;
        int a = layout_from_legacy(&g_L, m->off), b = layout_from_legacy(&g_L, m->off + m->len);
        m->off = a; m->len = b > a ? b - a : 1; m->utf8 = 1;
    }
}

static int mark_cmp(const void *a, const void *b) { return ((const Mark *)a)->off - ((const Mark *)b)->off; }

static void marks_save(void) {
    qsort(g_marks, g_nmarks, sizeof g_marks[0], mark_cmp);
    char p[320], tmp[330];
    notes_path(p, sizeof p);
    snprintf(tmp, sizeof tmp, "%s.new", p);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    char title[300] = "";
    if (g_cur_title) cp1252_to_utf8(g_cur_title, strlen(g_cur_title), title, sizeof title);
    notes_write(f, title, g_marks, g_nmarks);
    if (fclose(f) == 0) {
        if (g_nmarks) rename(tmp, p);
        else { remove(tmp); remove(p); }   /* nothing left: no empty file */
    }
    sync();
}

static void mark_add(int type, int off, int len, const char *note) {
    Mark *n = realloc(g_marks, sizeof(Mark) * (g_nmarks + 1));
    if (!n) return;
    g_marks = n;
    Mark *m = &g_marks[g_nmarks++];
    memset(m, 0, sizeof *m);
    m->type = type; m->off = off; m->len = len; m->utf8 = 1;
    m->pct = g_L.text_len ? (int)((long long)off * 100 / (long long)g_L.text_len) : 0;
    time_t t = time(0); struct tm tmv; localtime_r(&t, &tmv);
    strftime(m->when, sizeof m->when, "%Y-%m-%d %H:%M", &tmv);
    size_t cap = (size_t)len * 3 + 8;
    m->quote = type==MARK_BOOKMARK ? xstrdup("Bookmark") : malloc(cap);
    if (type!=MARK_BOOKMARK && m->quote) {
        cp1252_to_utf8(g_L.text + off, (size_t)len, m->quote, cap);
        for (char *c = m->quote; *c; c++) if (*c == '\n') *c = ' ';
    }
    m->note = note && *note ? xstrdup(note) : 0;
    marks_save();
}

static void mark_remove(int i) {
    if (i < 0 || i >= g_nmarks) return;
    free(g_marks[i].quote); free(g_marks[i].note);
    memmove(&g_marks[i], &g_marks[i + 1], sizeof(Mark) * (size_t)(g_nmarks - i - 1));
    g_nmarks--;
    marks_save();
}

static int bookmark(int page) {
    for (int i=0;i<g_nmarks;i++) if (g_marks[i].type==MARK_BOOKMARK &&
        layout_page_for_offset(&g_L,g_marks[i].off)==page) return i;
    return -1;
}

static int mark_at(int off) {
    for (int i = 0; i < g_nmarks; i++)
        if (g_marks[i].type!=MARK_BOOKMARK && off >= g_marks[i].off && off < g_marks[i].off + g_marks[i].len) return i;
    return -1;
}

/* Set the card up for the current selection, or for a mark that's already there. */
static void card_open(void) {
    g_card_mark = mark_at(g_sel_a);
    g_card_body[0] = 0;
    if (g_card_mark >= 0) {
        Mark *m = &g_marks[g_card_mark];
        char *q = enc(m->quote ? m->quote : "");
        snprintf(g_card_title, sizeof g_card_title, "%s", m->type == MARK_NOTE ? L("Note") : L("Highlight"));
        char *nt = m->note ? enc(m->note) : 0;
        snprintf(g_card_body, sizeof g_card_body, "%s%s%s", q, nt ? "   \x97   " : "", nt ? nt : "");
        free(q); free(nt);
    } else {
        int len = g_sel_b - g_sel_a, s0, e0;
        layout_word_at(&g_L, g_sel_a, &s0, &e0);
        char sel[600];
        snprintf(sel, sizeof sel, "%.*s", len < 590 ? len : 590, g_L.text + g_sel_a);
        for (char *c = sel; *c; c++) if (*c == '\n') *c = ' ';
        if (s0 == g_sel_a && e0 == g_sel_b) {
            snprintf(g_card_title, sizeof g_card_title, "%s", sel);
            char definition[1600], path[320];
            FILE *dict=fopen(INK_PUB "/dictionary.tsv","r");
            int found=doc_define(dict,0,sel,definition,sizeof definition);
            if (dict) fclose(dict);
            if (!found) {
                snprintf(path,sizeof path,"%s/bin/english.tsv",g_home);
                dict=fopen(path,"r");
                found=doc_define(dict,1,sel,definition,sizeof definition);
                if (dict) fclose(dict);
            }
            if (found) {
                char *shown=enc(definition);
                snprintf(g_card_body,sizeof g_card_body,"%s",shown);
                free(shown);
            }
        } else {
            snprintf(g_card_title, sizeof g_card_title, L("Selection"));
            snprintf(g_card_body, sizeof g_card_body, "%s", sel);
        }
    }
    g_overlay = OV_CARD;
}

/* ---------- translation ----------
 * The book is cut into passages of about three pages at paragraph boundaries. A passage is
 * translated once and cached by its place in the text, so it doesn't depend on the font size,
 * and the translated text gets its own page layout. That's why a longer or shorter translation
 * reflows naturally, and changing text size costs no new request. */

#define TR_CHUNK   4500
#define TR_MAXCH   4000
/* The name goes to the model and into cache file names, so these stay as they are. Add at the end:
 * the choice is saved as a number. The picker shows them by name, through g_lang_order. */
static const char *const TR_LANGS[] = { N_("English"), N_("Portuguese"), N_("Spanish"), N_("French"), N_("German"), N_("Italian"),
    N_("Dutch"), N_("Swedish"), N_("Danish"), N_("Norwegian"), N_("Finnish"),
    N_("Russian"), N_("Ukrainian"), N_("Polish"), N_("Czech"), N_("Romanian"), N_("Turkish"), N_("Vietnamese"), N_("Greek"), N_("Hebrew"), N_("Arabic"), N_("Persian"), N_("Urdu"),
    N_("Chinese (Simplified)"), N_("Chinese (Traditional)"), N_("Japanese"), N_("Korean"),
    N_("Hindi"), N_("Bengali"), N_("Marathi"), N_("Telugu"), N_("Tamil"), N_("Gujarati"), N_("Kannada"), N_("Malayalam"), N_("Punjabi"), N_("Odia"),
    N_("Bulgarian"), N_("Serbian (Cyrillic)"), N_("Serbian (Latin)"), N_("Croatian"), N_("Bosnian"), N_("Slovenian"), N_("Slovak"), N_("Macedonian"), N_("Belarusian"),
    N_("Hungarian"), N_("Lithuanian"), N_("Latvian"), N_("Estonian"), N_("Albanian"), N_("Icelandic"), N_("Irish"), N_("Welsh"), N_("Scottish Gaelic"), N_("Breton"),
    N_("Catalan"), N_("Basque"), N_("Galician"), N_("Occitan"), N_("Maltese"), N_("Luxembourgish"), N_("West Frisian"), N_("Faroese"),
    N_("Armenian"), N_("Georgian"), N_("Azerbaijani"), N_("Yiddish"), N_("Latin"), N_("Esperanto") };
/* Hyphenation patterns for what's translated into each, "" where there are none or they don't hyphenate. */
static const char *const TR_HYPH[] = { "en-us", "pt", "es", "fr", "de-1996", "it",
    "nl", "sv", "da", "nb", "fi",
    "ru", "uk", "pl", "cs", "ro", "tr", "", "el-monoton", "", "", "", "",
    "", "", "", "",
    "", "", "", "", "", "", "", "", "", "",
    "bg", "sr-cyrl", "sh-latn", "hr", "sh-latn", "sl", "sk", "mk", "be",
    "hu", "lt", "lv", "et", "sq", "is", "ga", "cy", "", "",
    "ca", "eu", "gl", "oc", "", "", "", "",
    "hy", "ka", "", "", "la", "eo" };
_Static_assert(sizeof TR_HYPH == sizeof TR_LANGS, "hyphenation for every language");
#define TR_NLANGS ((int)(sizeof TR_LANGS / sizeof *TR_LANGS))
/* Each in its own script, beside the English name. */
static const char *const TR_NATIVE[] = { "", "Portugu\xC3\xAAs", "Espa\xC3\xB1ol", "Fran\xC3\xA7" "ais", "Deutsch", "Italiano",
    "Nederlands", "Svenska", "Dansk", "Norsk", "Suomi",
    "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9", "\xD0\xA3\xD0\xBA\xD1\x80\xD0\xB0\xD1\x97\xD0\xBD\xD1\x81\xD1\x8C\xD0\xBA\xD0\xB0",
    "Polski", "\xC4\x8C" "e\xC5\xA1tina", "Rom\xC3\xA2n\xC4\x83", "T\xC3\xBCrk\xC3\xA7" "e", "Ti\xE1\xBA\xBFng Vi\xE1\xBB\x87t",
    "\xCE\x95\xCE\xBB\xCE\xBB\xCE\xB7\xCE\xBD\xCE\xB9\xCE\xBA\xCE\xAC", "\xD7\xA2\xD7\x91\xD7\xA8\xD7\x99\xD7\xAA",
    "\xD8\xA7\xD9\x84\xD8\xB9\xD8\xB1\xD8\xA8\xD9\x8A\xD8\xA9", "\xD9\x81\xD8\xA7\xD8\xB1\xD8\xB3\xDB\x8C", "\xD8\xA7\xD8\xB1\xD8\xAF\xD9\x88",
    "\xE7\xAE\x80\xE4\xBD\x93\xE4\xB8\xAD\xE6\x96\x87", "\xE7\xB9\x81\xE9\xAB\x94\xE4\xB8\xAD\xE6\x96\x87", "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E", "\xED\x95\x9C\xEA\xB5\xAD\xEC\x96\xB4",
    "\xE0\xA4\xB9\xE0\xA4\xBF\xE0\xA4\xA8\xE0\xA5\x8D\xE0\xA4\xA6\xE0\xA5\x80", "\xE0\xA6\xAC\xE0\xA6\xBE\xE0\xA6\x82\xE0\xA6\xB2\xE0\xA6\xBE",
    "\xE0\xA4\xAE\xE0\xA4\xB0\xE0\xA4\xBE\xE0\xA4\xA0\xE0\xA5\x80", "\xE0\xB0\xA4\xE0\xB1\x86\xE0\xB0\xB2\xE0\xB1\x81\xE0\xB0\x97\xE0\xB1\x81",
    "\xE0\xAE\xA4\xE0\xAE\xAE\xE0\xAE\xBF\xE0\xAE\xB4\xE0\xAF\x8D", "\xE0\xAA\x97\xE0\xAB\x81\xE0\xAA\x9C\xE0\xAA\xB0\xE0\xAA\xBE\xE0\xAA\xA4\xE0\xAB\x80",
    "\xE0\xB2\x95\xE0\xB2\xA8\xE0\xB3\x8D\xE0\xB2\xA8\xE0\xB2\xA1", "\xE0\xB4\xAE\xE0\xB4\xB2\xE0\xB4\xAF\xE0\xB4\xBE\xE0\xB4\xB3\xE0\xB4\x82",
    "\xE0\xA8\xAA\xE0\xA9\xB0\xE0\xA8\x9C\xE0\xA8\xBE\xE0\xA8\xAC\xE0\xA9\x80", "\xE0\xAC\x93\xE0\xAC\xA1\xE0\xAC\xBC\xE0\xAC\xBF\xE0\xAC\x86",
    "Български", "Српски", "Srpski", "Hrvatski", "Bosanski", "Slovenščina", "Slovenčina", "Македонски", "Беларуская",
    "Magyar", "Lietuvių", "Latviešu", "Eesti", "Shqip", "Íslenska", "Gaeilge", "Cymraeg", "Gàidhlig", "Brezhoneg",
    "Català", "Euskara", "Galego", "", "Malti", "Lëtzebuergesch", "Frysk", "Føroyskt",
    "Հայերեն", "ქართული", "Azərbaycanca", "ייִדיש", "Latina", "" };
_Static_assert(sizeof TR_NATIVE == sizeof TR_LANGS, "a native name for every language");
#define TR_LANG_PER 9
#define UILANG_PER 9
static int g_lang_first = 0;         /* a place in g_lang_order */
static int g_lang_order[TR_NLANGS];

static int g_lang_pending;

/* Easier to find by name, at eight pages. */
static void lang_order_init(void) {
    for (int i = 0; i < TR_NLANGS; i++) {
        int j = i;
        for (; j > 0 && strcmp(TR_LANGS[g_lang_order[j - 1]], TR_LANGS[i]) > 0; j--) g_lang_order[j] = g_lang_order[j - 1];
        g_lang_order[j] = i;
    }
}

static int  g_tr_on = 0, g_tr_lang = 1;

/* What the model is asked for. A bare "Serbian (Cyrillic)" came back in Latin letters. */
static const char *tr_model_lang(void) {
    const char *n = TR_LANGS[g_tr_lang];
    if (!strcmp(n, "Serbian (Cyrillic)")) return "Serbian, written in the Cyrillic alphabet (\xD1\x9B\xD0\xB8\xD1\x80\xD0\xB8\xD0\xBB\xD0\xB8\xD1\x86\xD0\xB0) with no Latin letters";
    if (!strcmp(n, "Serbian (Latin)")) return "Serbian, written in the Latin alphabet (latinica)";
    return n;
}

static int  g_tr_chunks[TR_MAXCH], g_tr_nchunks = 0;
static int  g_tr_cur = 0, g_tr_page = 0;   /* passage and page within it */
static Layout g_trL;
/* A run of translated passages laid out as one text, so pages fill across them. g_trL_chunk is the
 * first, -1 for none; g_tr_bound[i] is where passage first + i starts in g_trL.text. */
#define TR_WIN 30
#define TR_PAGE_FIRST (1 << 27)     /* g_tr_page: the page where g_tr_cur starts */
#define TR_PAGE_LAST  (1 << 28)     /* g_tr_page: the page where g_tr_cur ends */
#define TR_PAGE_JOIN  (1 << 29)     /* g_tr_page: the page where the passage after g_tr_cur starts */
static int  g_trL_chunk = -1, g_trL_face = -1, g_trL_last = -1;
static int  g_tr_bound[TR_WIN + 1];
/* Passages joined from behind start a page: the pages already read stay exactly as they were, so
 * turning back never shows the same lines twice. */
static int  g_tr_join = -1;     /* the passage the reader landed on: what's before it fills back from it */
/* Always in hand: the passage being read, the next and the previous. A passage is about three
 * pages, so the page either side is there even on a passage's edge, and an ordinary turn never
 * waits. Two at a time. New requests wait until the reader has settled. */
#define TR_WORKERS 2
#define TR_SETTLE_MS 1500
static pid_t g_tr_pids[TR_WORKERS];
static int  g_tr_jobs[TR_WORKERS];
static long long g_tr_moved = 0;           /* when the reader last changed page */
static int  g_tr_anchor = -1;              /* where the reader is in the book, while they haven't turned a page */
static int  g_tr_blocked = 0;              /* the key was refused: don't keep trying */
static long long g_tr_retry = 0;
static const char *g_tr_chip = 0;
static int  g_tr_err = 0;
static void dlg_info(const char *t, const char *b);

static void tr_prefs_load(void) {
    char p[320];
    snprintf(p, sizeof p, "%s/translate", g_home);
    FILE *f = fopen(p, "r");
    if (f) {
        int a, b;
        /* only the language carries over: translation is off until asked for, in each book */
        if (fscanf(f, "%d %d", &a, &b) == 2 && b >= 0 && b < TR_NLANGS) g_tr_lang = b;
        fclose(f);
    }
}

static void tr_prefs_save(void) {
    char p[320];
    snprintf(p, sizeof p, "%s/translate", g_home);
    FILE *f = fopen(p, "w");
    if (f) { fprintf(f, "0 %d\n", g_tr_lang); fclose(f); }
}

/* What an AI feature is missing, for showing beside it. 0 if it can run. */
static const char *ai_need(void);

static int wifi_is_up(void) {
    if (access("/tmp/ink-test-nowifi", F_OK) == 0) return 0;    /* test hook: SSH needs the real thing */
    char v[16] = "";
    read_str_file("/sys/class/net/wlan0/operstate", v, sizeof v);
    return !strcmp(v, "up") || !strcmp(v, "dormant");
}

static int g_tr_show = 1;     /* the footer pill: translated, or a look at the original */
static int tr_enabled(void) { return !doc_fixed(g_cur) && g_tr_on && !g_tr_blocked && g_layout_valid && ai_key_present(); }
static int tr_active(void) { return tr_enabled() && g_tr_show; }

static void tr_cache_path(int chunk, char *p, size_t n) {
    snprintf(p, n, "%s/cache/%s.tr2/%s-%d.txt", g_home, g_cache_id, TR_LANGS[g_tr_lang], g_tr_chunks[chunk]);
}

static void tr_reset_book(void) {
    g_tr_nchunks = g_layout_valid && !doc_fixed(g_cur) ? layout_chunks(&g_L, TR_CHUNK, g_tr_chunks, TR_MAXCH) : 0;
    if (g_trL_chunk >= 0) layout_free(&g_trL);
    g_trL_chunk = -1; g_tr_page = 0; g_tr_blocked = 0; g_tr_err = 0; g_tr_join = -1;
    if (!g_tr_nchunks) return;
    char d[320];
    snprintf(d, sizeof d, "%s/cache/%s.tr2", g_home, g_cache_id);
    mkdir(d, 0755);
}

static int tr_chunk_of(int off) {
    int lo = 0, hi = g_tr_nchunks - 1;
    if (hi < 0) return 0;
    while (lo < hi) { int m = (lo + hi + 1) / 2; if (g_tr_chunks[m] <= off) lo = m; else hi = m - 1; }
    return lo;
}

static int tr_chunk_end(int c) { return c + 1 < g_tr_nchunks ? g_tr_chunks[c + 1] : (int)g_L.text_len; }

/* Follow the book position: after a jump, on entering translation, or after a font change. */
static void tr_sync_to_page(void) {
    g_tr_moved = now_ms();
    if (!g_tr_nchunks) return;
    /* Remember the exact place, so switching back and forth can't creep: each round trip
     * through page numbers rounds down. A page turn forgets it. */
    if (g_tr_anchor < 0) g_tr_anchor = layout_offset_of_page(&g_L, g_page);
    int off = g_tr_anchor;
    int c = tr_chunk_of(off);
    if (c != g_tr_cur) g_tr_page = 0;
    g_tr_cur = c;
    /* place inside the passage, proportionally; fixed up once its layout exists */
    g_tr_page = -1 - (off - g_tr_chunks[c]);
}

static int tr_cached(int c);

/* One passage's translation, in the shape layout_build takes. */
static char *tr_passage_text(int c) {
    char p[420];
    tr_cache_path(c, p, sizeof p);
    char *t = slurp(p, 0);
    if (!t) return 0;
    int a = g_tr_chunks[c], b = tr_chunk_end(c);
    size_t cap = (size_t)(b - a) * 3 + 8;
    char *src = malloc(cap), *merged = 0;
    if (src) {
        cp1252_to_utf8(g_L.text + a, (size_t)(b - a), src, cap);
        merged = ai_merge_blocks(src, t);
        free(src);
    }
    free(t);
    return merged;
}

static int tr_in_window(int c) { return g_trL_chunk >= 0 && c >= g_trL_chunk && c <= g_trL_last; }

/* Does a paragraph opening this passage follow another? A heading or an image takes the indent off. */
static int tr_follows_paragraph(int c) {
    int e = g_tr_chunks[c] - 1;     /* the newline before it */
    while (e > 0) {
        int a = e;
        while (a > 0 && g_L.text[a - 1] != '\n') a--;
        unsigned char k = (unsigned char)g_L.text[a];
        if (k != 3 && a < e) return k != 1 && k != 2 && k != 4;
        e = a - 1;
    }
    return 0;
}

/* Lay out from passage first through every translated passage after it. */
static int tr_build_window(int first, int face) {
    char *all = 0;
    size_t len = 0;
    int n = 0;
    int bound[TR_WIN + 1];
    size_t off = 0;
    for (int c = first; c < g_tr_nchunks && n < TR_WIN; c++, n++) {
        char *m = tr_passage_text(c);
        if (!m) break;
        size_t ml = strlen(m), nl = layout_normal_len(m);
        char *na = realloc(all, len + ml + 3);
        if (!na) { free(m); break; }
        all = na;
        memcpy(all + len, m, ml);
        len += ml;
        all[len++] = '\n';
        all[len] = 0;
        free(m);
        bound[n] = (int)off;
        if (nl) off += nl + 1;
    }
    if (!n) { free(all); return 0; }
    bound[n] = (int)off;
    if (g_trL_chunk >= 0) layout_free(&g_trL);
    g_trL_chunk = -1;
    layout_set_page_anchor(g_tr_join > first && g_tr_join < first + n ? bound[g_tr_join - first] : -1);
    layout_set_start_indent(tr_follows_paragraph(first));
    hy_set(g_hyphen ? TR_HYPH[g_tr_lang] : 0);
    int ok = layout_build(&g_trL, all, UI_W - 2 * UI_READ_MX, UI_H - UI_READ_T - UI_READ_B, g_line_h) >= 0;
    layout_set_page_anchor(-1);
    layout_set_start_indent(0);
    free(all);
    if (!ok) return 0;
    memcpy(g_tr_bound, bound, sizeof(int) * (size_t)(n + 1));
    g_trL_chunk = first; g_trL_last = first + n - 1; g_trL_face = face;
    return 1;
}

/* Which passage a place in the layout belongs to. */
static int tr_window_chunk(int off) {
    int c = g_trL_chunk;
    while (c < g_trL_last && g_tr_bound[c + 1 - g_trL_chunk] <= off) c++;
    return c;
}

/* About to lay out from the passage before the window. The landing point stays where it is, unless
 * that many passages back it no longer fits in one layout. */
static void tr_extend_back(int marker) {
    if (g_tr_join < 0 || g_tr_join - (g_trL_chunk - 1) >= TR_WIN) g_tr_join = g_trL_chunk;
    g_tr_cur = g_trL_chunk - 1;
    g_tr_page = marker;
}

/* Build what's needed for the current passage. 1 if it's on hand. */
static int tr_load_current(void) {
    if (!g_tr_nchunks) return 0;
    int face = ink_font_current();
    int have = g_trL_chunk >= 0 && g_trL_face == face;
    int cur_in = have && tr_in_window(g_tr_cur);
    /* the next passage has arrived and this one is nearly read: bring it in */
    int grow = cur_in && g_trL_last + 1 < g_tr_nchunks && g_trL_last + 1 - g_trL_chunk < TR_WIN &&
               g_tr_cur >= g_trL_last - 1 && tr_cached(g_trL_last + 1);
    if (!cur_in || grow) {
        /* Keep the first passage where that keeps the pages where they are. */
        int first = have && g_tr_cur >= g_trL_chunk && g_tr_cur <= g_trL_last + 1 &&
                    g_tr_cur - g_trL_chunk < TR_WIN - 1 ? g_trL_chunk : g_tr_cur;
        int keep = g_tr_page >= 0 && g_tr_page < TR_PAGE_FIRST && have && first != g_trL_chunk && tr_in_window(g_tr_cur);
        int into = keep ? layout_offset_of_page(&g_trL, g_tr_page) - g_tr_bound[g_tr_cur - g_trL_chunk] : 0;
        if (!tr_cached(g_tr_cur)) return 0;
        if (!(have && first == g_trL_chunk) && g_tr_page != TR_PAGE_LAST && g_tr_page != TR_PAGE_JOIN)
            g_tr_join = -1;     /* somewhere new */
        if (!tr_build_window(first, face)) return 0;
        if (keep) g_tr_page = layout_page_for_offset(&g_trL, g_tr_bound[g_tr_cur - first] + into);
    }
    int np = layout_page_count(&g_trL), i = g_tr_cur - g_trL_chunk;
    if (g_tr_page == TR_PAGE_LAST) g_tr_page = layout_page_for_offset(&g_trL, g_tr_bound[i + 1] - 2);
    else if (g_tr_page == TR_PAGE_JOIN) g_tr_page = layout_page_for_offset(&g_trL, g_tr_bound[i + 1]);
    else if (g_tr_page == TR_PAGE_FIRST) g_tr_page = layout_page_for_offset(&g_trL, g_tr_bound[i]);
    else if (g_tr_page < 0) {       /* same fraction through the passage */
        int into = -1 - g_tr_page, span = tr_chunk_end(g_tr_cur) - g_tr_chunks[g_tr_cur];
        int len = g_tr_bound[i + 1] - g_tr_bound[i];
        g_tr_page = layout_page_for_offset(&g_trL, g_tr_bound[i] + (span > 0 ? (int)((long long)into * len / span) : 0));
    }
    if (g_tr_page >= np) g_tr_page = np > 0 ? np - 1 : 0;
    if (g_tr_page < 0) g_tr_page = 0;
    /* The one page filling backward leaves short. Earlier text fills it; where there's none, because
     * it opens a chapter or the book, the pages can flow forward from it again. */
    if (g_tr_page == g_trL.short_page) {
        if (g_tr_page == 0 && !g_trL.short_chapter && g_trL_chunk > 0) {
            if (tr_cached(g_trL_chunk - 1)) {       /* else it's on its way, and repaints then */
                tr_extend_back(TR_PAGE_JOIN);
                return tr_load_current();
            }
        } else {
            int off = layout_offset_of_page(&g_trL, g_tr_page);
            g_tr_join = -1;
            if (!tr_build_window(g_trL_chunk, face)) return 0;
            g_tr_page = layout_page_for_offset(&g_trL, off);
        }
    }
    g_tr_cur = tr_window_chunk(layout_offset_of_page(&g_trL, g_tr_page));
    return 1;
}

/* The book page the current translated page corresponds to, for the footer and for saving. */
static void tr_update_book_page(void) {
    if (!tr_in_window(g_tr_cur)) return;
    if (g_tr_anchor >= 0) { g_page = layout_page_for_offset(&g_L, g_tr_anchor); return; }
    int i = g_tr_cur - g_trL_chunk, a = g_tr_chunks[g_tr_cur], span = tr_chunk_end(g_tr_cur) - a;
    int len = g_tr_bound[i + 1] - g_tr_bound[i];
    /* the middle of the translated page, so the rounding doesn't always go backwards */
    int p0 = layout_offset_of_page(&g_trL, g_tr_page);
    int p1 = g_tr_page + 1 < layout_page_count(&g_trL) ? layout_offset_of_page(&g_trL, g_tr_page + 1) : (int)g_trL.text_len;
    int into = (p0 + p1) / 2 - g_tr_bound[i];
    if (into < 0) into = 0;
    if (into > len) into = len;
    g_page = layout_page_for_offset(&g_L, a + (len > 0 ? (int)((long long)span * into / len) : 0));
}

static void tr_kill_slot(int i) {
    if (!g_tr_pids[i]) return;
    kill(g_tr_pids[i], SIGKILL);
    waitpid(g_tr_pids[i], 0, 0);
    g_tr_pids[i] = 0;
}

static void tr_stop(void) {
    for (int i = 0; i < TR_WORKERS; i++) tr_kill_slot(i);
}

static int tr_running(int chunk) {
    for (int i = 0; i < TR_WORKERS; i++)
        if (g_tr_pids[i] && g_tr_jobs[i] == chunk) return 1;
    return 0;
}

static int tr_free_slot(void) {
    for (int i = 0; i < TR_WORKERS; i++)
        if (!g_tr_pids[i]) return i;
    return -1;
}

/* Text the model sees: words only, from the book's own blocks. */
static void tr_start_job(int slot, int chunk) {
    int a = g_tr_chunks[chunk], b = tr_chunk_end(chunk);
    size_t cap = (size_t)(b - a) * 4 + 4096;
    char *src = malloc(cap), *u = malloc(cap);
    if (!src || !u) { free(src); free(u); return; }
    size_t w = 0;
    for (const char *p = g_L.text + a, *e = g_L.text + b; p < e; ) {
        const char *nl = memchr(p, '\n', (size_t)(e - p));
        size_t l = nl ? (size_t)(nl - p) : (size_t)(e - p);
        unsigned char k = (unsigned char)*p;
        if (l && k != 1 && k != 3) {
            const char *t = p; size_t tl = l;
            if (k == 2 || k == 4) { t++; tl--; }
            if (w) { src[w++] = '\n'; src[w++] = '\n'; }
            memcpy(src + w, t, tl);
            w += tl;
        }
        p += l + 1;
    }
    src[w] = 0;
    if (!w) {                       /* nothing but pictures: an empty translation, no request */
        char path[420];
        tr_cache_path(chunk, path, sizeof path);
        FILE *f = fopen(path, "w");
        if (f) { fputs(" ", f); fclose(f); }
        free(src); free(u);
        return;
    }
    cp1252_to_utf8(src, w, u, cap);

    int ctx0 = a > 300 ? a - 300 : 0, ctx1 = (size_t)b + 300 < g_L.text_len ? b + 300 : (int)g_L.text_len;
    char before[1000], after[1000], inpath[64], out[420];
    cp1252_to_utf8(g_L.text + ctx0, (size_t)(a - ctx0), before, sizeof before);
    cp1252_to_utf8(g_L.text + b, (size_t)(ctx1 - b), after, sizeof after);
    for (char *c = before; *c; c++) if ((unsigned char)*c < 0x20 && *c != '\n') *c = ' ';
    for (char *c = after; *c; c++) if ((unsigned char)*c < 0x20 && *c != '\n') *c = ' ';
    snprintf(inpath, sizeof inpath, "/tmp/ink-tr-%d.in", chunk);
    tr_cache_path(chunk, out, sizeof out);
    FILE *f = fopen(inpath, "wb");
    if (f) { fprintf(f, "%s\x1e%s\x1e%s", before, u, after); fclose(f); }
    free(src); free(u);
    if (!f) return;

    char ca[320];
    snprintf(ca, sizeof ca, BIN_TMP "/ca-bundle.pem");
    pid_t p = fork();
    if (p == 0) {
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) dup2(dn, 0);
        execl(g_self, "ink", "translate", inpath, out, tr_model_lang(), ca, (char *)0);
        _exit(AI_ERR_OTHER);
    }
    if (p > 0) { g_tr_pids[slot] = p; g_tr_jobs[slot] = chunk; fprintf(stderr, "translate: passage %d of %d\n", chunk + 1, g_tr_nchunks); }
}

static int tr_cached(int chunk) {
    char p[420];
    struct stat st;
    tr_cache_path(chunk, p, sizeof p);
    return stat(p, &st) == 0;
}

/* Main loop: reap the workers, fetch what's needed next. */
static void tr_tick(void) {
    for (int i = 0; i < TR_WORKERS; i++) {
        if (!g_tr_pids[i]) continue;
        int st = 0;
        pid_t r = waitpid(g_tr_pids[i], &st, WNOHANG);
        if (r != g_tr_pids[i]) continue;
        g_tr_pids[i] = 0;
        int job = g_tr_jobs[i], rc = WIFEXITED(st) ? WEXITSTATUS(st) : AI_ERR_OTHER;
        char in[64];
        snprintf(in, sizeof in, "/tmp/ink-tr-%d.in", job);
        remove(in);
        fprintf(stderr, "translate: passage %d rc=%d\n", job + 1, rc);
        /* the next passage fills out a last page that's waiting for it */
        if (rc == AI_OK) { g_tr_err = 0; if ((job == g_tr_cur || (job == g_trL_last + 1 && g_tr_cur >= g_trL_last - 1 && tr_in_window(g_tr_cur) && g_tr_page == layout_page_count(&g_trL) - 1) || (job == g_trL_chunk - 1 && g_tr_page == g_trL.short_page)) && g_screen == SC_READER) invalidate(MODE_PAGE); }
        else {
            g_tr_err = rc;
            if (rc == AI_ERR_AUTH || rc == AI_ERR_BILLING) {
                g_tr_blocked = 1;
                dlg_info(L("Translation stopped"), rc == AI_ERR_AUTH ?
                         ai_key_rejected(L(" Showing the original text.")) :
                         L("The account for this key is out of credit. Showing the original text."));
            }
            g_tr_retry = now_ms() + 30000;
            if (g_screen == SC_READER) invalidate(MODE_UI);
        }
    }
    if (g_screen != SC_READER || !tr_active() || now_ms() < g_tr_retry) return;
    if (now_ms() - g_tr_moved < TR_SETTLE_MS) return;      /* wait for them to stop turning pages */
    if (!wifi_is_up()) return;
    const int want[3] = { g_tr_cur, g_tr_cur + 1, g_tr_cur - 1 };   /* in that order */
    for (int k = 0; k < 3; k++) {
        int c = want[k];
        if (c < 0 || c >= g_tr_nchunks || tr_cached(c) || tr_running(c)) continue;
        int slot = tr_free_slot();
        if (slot < 0 && k == 0)            /* what they're reading comes first */
            for (int i = 0; i < TR_WORKERS && slot < 0; i++)
                if (g_tr_jobs[i] < g_tr_cur - 1 || g_tr_jobs[i] > g_tr_cur + 1) { tr_kill_slot(i); slot = i; }
        if (slot < 0) return;
        tr_start_job(slot, c);
    }
}

static void tr_book_closed(void) {
    tr_stop();
    g_tr_on = 0;
    g_tr_show = 1;
    g_tr_anchor = -1;
}

/* ---------- explain: ask about a selection ---------- */

static pid_t g_ex_pid = 0;
static char *g_ex_text = 0;
static char  g_ex_quote[400];
static const char *g_ex_title = N_("Language help");
static int  g_ex_task = AI_TASK_LEARN;
static int  g_ex_upto = 0;                 /* a recap covers the book up to here */

static void ex_stop(void) {
    if (!g_ex_pid) return;
    kill(g_ex_pid, SIGKILL);
    waitpid(g_ex_pid, 0, 0);
    g_ex_pid = 0;
}

/* Run one AI task in the background. text is UTF-8, sent as the passage; before is context. */
static void ai_task_run(int task, const char *title, const char *before, const char *text) {
    ex_stop();
    free(g_ex_text); g_ex_text = 0;
    g_ex_task = task;
    g_ex_title = title;
    FILE *f = fopen("/tmp/ink-ex.in", "wb");
    if (f) { fprintf(f, "%s\x1e%s\x1e", before, text); fclose(f); }   /* nothing after: it can't spoil what it isn't sent */
    remove("/tmp/ink-ex.out");
    static const char *const NAMES[] = { "translate", "learn", "recap", "digest", "fixlib" };
    pid_t p = fork();
    if (p == 0) {
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) dup2(dn, 0);
        execl(g_self, "ink", "ai", NAMES[task], "/tmp/ink-ex.in", "/tmp/ink-ex.out", tr_model_lang(),
              BIN_TMP "/ca-bundle.pem", (char *)0);
        _exit(AI_ERR_OTHER);
    }
    if (p > 0) g_ex_pid = p;
}

static void ex_clean(char *t) {
    for (char *c = t; *c; c++) if ((unsigned char)*c < 0x20 && *c != '\n') *c = ' ';
}

/* Language help on the selection. */
static void ex_start(void) {
    int a = g_sel_a, b = g_sel_b;
    if (b - a > 3000) b = a + 3000;
    int ctx = a > 1200 ? a - 1200 : 0;
    snprintf(g_ex_quote, sizeof g_ex_quote, "%.*s", b - a < 150 ? b - a : 150, g_L.text + a);
    for (char *c = g_ex_quote; *c; c++) if (*c == '\n') *c = ' ';
    size_t cap = (size_t)(b - ctx) * 4 + 64;
    char *u1 = malloc(cap), *u2 = malloc(cap);
    if (u1 && u2) {
        cp1252_to_utf8(g_L.text + ctx, (size_t)(a - ctx), u1, cap);
        cp1252_to_utf8(g_L.text + a, (size_t)(b - a), u2, cap);
        ex_clean(u1); ex_clean(u2);
        ai_task_run(AI_TASK_LEARN, L("Language help"), u1, u2);
    }
    free(u1); free(u2);
    g_overlay = OV_NONE;
    g_sel = 0;
    g_screen = SC_EXPLAIN;
    invalidate(MODE_SCREEN);
}

/* ---- Catch me up ----
 * The whole book up to the end of the current page, and not a word past it. It's a lot of tokens, so
 * a big one shows the estimate and waits for a yes. The result is saved with the place it reaches, and
 * asking again from about the same place shows it again for free. The title isn't sent separately. */
#define RECAP_ASK_TOKENS 12000

static void recap_path(char *p, size_t n) { snprintf(p, n, "%s/cache/%s.recap", g_home, g_cache_id); }

/* Book text between two offsets, as prose: no image lines, no contents marks. CP1252. */
static size_t recap_copy(char *o, size_t cap, int a, int b) {
    size_t w = 0;
    for (const char *p = g_L.text + a, *e = g_L.text + b; p < e && w + 1 < cap; ) {
        const char *nl = memchr(p, '\n', (size_t)(e - p));
        size_t l = nl ? (size_t)(nl - p) : (size_t)(e - p);
        unsigned char k = l ? (unsigned char)*p : 0;
        if (l && k != 1 && k != 3) {
            const char *t = p; size_t tl = l;
            if (k == 2 || k == 4) { t++; tl--; }
            if (w + tl + 2 >= cap) tl = cap > w + 2 ? cap - w - 2 : 0;
            memcpy(o + w, t, tl); w += tl; o[w++] = '\n';
        }
        p += l + 1;
    }
    o[w] = 0;
    return w;
}

static char *recap_build(int upto) {
    int from = upto > AI_MAX_RECAP_BYTES ? upto - AI_MAX_RECAP_BYTES : 0;
    size_t room = (size_t)(upto - from) + 8;
    char *m = malloc(room + 64);
    if (!m) return 0;
    size_t w = 0;
    if (from) {          /* start on a paragraph, and say it's partway */
        while (from < upto && g_L.text[from] != '\n') from++;
        w = (size_t)snprintf(m, 64, "[The earlier part of the book isn't included.]\n");
    }
    w += recap_copy(m + w, room, from, upto);
    size_t cap = w * 3 + 8;
    char *u = malloc(cap);
    if (u) { cp1252_to_utf8(m, w, u, cap); ex_clean(u); }
    free(m);
    return u;
}

static const char *ai_need(void) {
    return !ai_key_present() ? L("Needs an API key") : !wifi_is_up() ? L("Needs Wi-Fi") : 0;
}

static int ai_ready(const char *what) {
    if (!ai_key_present()) { dlg_info(what, L("Add an API key first, in ink/anthropic-key.txt or ink/openai-key.txt.")); return 0; }
    if (!wifi_is_up()) { dlg_info(what, L("This needs Wi-Fi. Turn it on in Settings, then try again.")); return 0; }
    return 1;
}

static int catch_up_end(void) {
    /* the end of the page they're on */
    return g_page + 1 < g_pages ? layout_offset_of_page(&g_L, g_page + 1) : (int)g_L.text_len;
}

static void catch_up_send(void) {
    int upto = catch_up_end();
    g_ex_upto = upto;
    snprintf(g_ex_quote, sizeof g_ex_quote, L("Up to page %d, with no spoilers"), g_page + 1);
    g_screen = SC_EXPLAIN;
    char *u = recap_build(upto);
    if (u) { ai_task_run(AI_TASK_RECAP, L("Catch me up"), "", u); free(u); }
    invalidate(MODE_SCREEN);
}

static void catch_up_start(void) {
    if (!g_layout_valid || !ai_ready(L("Catch me up"))) return;
    int upto = catch_up_end();
    /* barely moved since the last one: that recap is still good, and free */
    char path[320];
    recap_path(path, sizeof path);
    char *saved = slurp(path, 0);
    if (saved && atoi(saved) <= upto && upto - atoi(saved) < 1500 && strchr(saved, '\n')) {
        ex_stop();
        free(g_ex_text);
        g_ex_text = xstrdup(strchr(saved, '\n') + 1);
        free(saved);
        g_ex_title = L("Catch me up");
        g_ex_task = AI_TASK_RECAP;
        snprintf(g_ex_quote, sizeof g_ex_quote, L("Up to page %d, with no spoilers"), g_page + 1);
        g_screen = SC_EXPLAIN;
        invalidate(MODE_SCREEN);
        return;
    }
    free(saved);
    /* measured on real passages: about 3.4 bytes a token on Claude, 4.7 on OpenAI, in Latin text.
     * Other scripts use far more tokens per byte, so a book in them asks sooner. */
    int bytes = upto > AI_MAX_RECAP_BYTES ? AI_MAX_RECAP_BYTES : upto, multi = 0;
    for (int i = upto - bytes; i < upto; i++) if ((unsigned char)g_L.text[i] >= 0x80) multi++;
    long tok = ai_tokens_estimate(bytes - multi, multi, ai_effective(&g_ai, INK_KEYS) == AI_OPENAI);
    if (tok < RECAP_ASK_TOKENS) snprintf(g_dlg_body, sizeof g_dlg_body, "%s", AI_SEND_NOTICE);
    else snprintf(g_dlg_body, sizeof g_dlg_body, L("%s It covers all %d pages you've read, about %ld,000 tokens, and nothing past this page."),
                  AI_SEND_NOTICE, g_page + 1, (tok + 500) / 1000);
    g_dialog = DLG_RECAP;
    repaint(MODE_UI);
}

/* ---- Highlights digest ---- */
#define DIGEST_BUDGET 12000
#define DIGEST_MIN 3

static void digest_path(char *p, size_t n) {
    notes_path(p, n);
    char *dot = strrchr(p, '.');
    if (dot) snprintf(dot, n - (size_t)(dot - p), ".digest.txt");
}

static void digest_start(void) {
    /* one or two words give the model nothing to work with, and it says so */
    int highlights = 0;
    for (int i = 0; i < g_nmarks; i++) if (g_marks[i].type != MARK_BOOKMARK) highlights++;
    if (highlights < DIGEST_MIN) { dlg_info(L("Highlights digest"), L("Save at least 3 highlights or notes first. Hold a word while reading to add one.")); return; }
    if (!ai_ready(L("Highlights digest"))) return;
    g_dialog = DLG_SEND_DIGEST;
    repaint(MODE_UI);
}

static void digest_send(void) {
    char *m = malloc(DIGEST_BUDGET + 8);
    if (!m) return;
    m[0] = 0;
    size_t w = 0;
    int used = 0;
    /* over budget: the most recent in the book's order */
    size_t total = 0;
    int first = g_nmarks;
    while (first > 0) {
        Mark *k = &g_marks[first - 1];
        if (k->type == MARK_BOOKMARK) { first--; continue; }
        size_t l = (k->quote ? strlen(k->quote) : 0) + (k->note ? strlen(k->note) + 8 : 0) + 4;
        if (total + l > DIGEST_BUDGET - 16) break;
        total += l;
        first--;
    }
    if (!total) {                   /* nothing fits: never send an empty prompt, it costs money */
        free(m);
        dlg_info(L("Highlights digest"), L("Your latest highlight is too long to send."));
        return;
    }
    for (int i = first; i < g_nmarks; i++) {
        if (g_marks[i].type == MARK_BOOKMARK) continue;
        w += (size_t)snprintf(m + w, DIGEST_BUDGET - w, "- %s\n", g_marks[i].quote ? g_marks[i].quote : "");
        if (g_marks[i].note) w += (size_t)snprintf(m + w, DIGEST_BUDGET - w, "Note: %s\n", g_marks[i].note);
        used++;
    }
    ex_clean(m);
    snprintf(g_ex_quote, sizeof g_ex_quote, used == 1 ? L("From %d highlight") : L("From %d highlights"), used);
    ai_task_run(AI_TASK_DIGEST, L("Highlights digest"), "", m);
    free(m);
    g_screen = SC_EXPLAIN;
    invalidate(MODE_SCREEN);
}

/* ---- Fix my library: titles, authors and file names only. Never book text. ---- */
#define FIX_BUDGET 12000
#define FIX_MAX 200
typedef struct { int line; char *title, *author, *shown, *old; } Fix;
static Fix g_fix[FIX_MAX];
static int g_nfix, g_fix_first;

static void fix_clear(void) {
    for (int i = 0; i < g_nfix; i++) { free(g_fix[i].title); free(g_fix[i].author); free(g_fix[i].shown); free(g_fix[i].old); }
    g_nfix = 0; g_fix_first = 0;
}

static void fixlib_start(void) {
    if (!ai_ready(L("Fix my library"))) return;
    char path[320];
    snprintf(path, sizeof path, "%s/titles.txt", g_home);
    char *t = slurp(path, 0);
    if (!t) return;
    char *m = malloc(FIX_BUDGET + 8);
    if (!m) { free(t); return; }
    m[0] = 0;
    size_t w = 0;
    int n = 0;
    for (char *l = t; l && *l; n++) {
        char *nl = strchr(l, '\n');
        if (nl) *nl = 0;
        char *p1 = strchr(l, '|'), *p2 = p1 ? strrchr(l, '|') : 0;
        if (p2 && p2 > p1 && w + 400 < FIX_BUDGET) {
            *p1 = 0; *p2 = 0;
            const char *base = strrchr(p2 + 1, '/');
            w += (size_t)snprintf(m + w, FIX_BUDGET - w, "%d|%.140s|%.70s|%.150s\n", n, l, p1 + 1, base ? base + 1 : p2 + 1);
        }
        l = nl ? nl + 1 : 0;
    }
    free(t);
    if (!w) { free(m); dlg_info(L("Fix my library"), L("There are no books to check.")); return; }
    ex_clean(m);
    ai_task_run(AI_TASK_FIXLIB, L("Fix my library"), "", m);
    free(m);
    g_ex_quote[0] = 0;
    snprintf(g_ex_quote, sizeof g_ex_quote, L("Checking titles and authors. No book text is sent."));
    g_screen = SC_EXPLAIN;
    invalidate(MODE_SCREEN);
}

/* The model's lines against titles.txt. */
static void fixlib_parse(const char *reply) {
    fix_clear();
    char path[320];
    snprintf(path, sizeof path, "%s/titles.txt", g_home);
    char *t = slurp(path, 0), *r = xstrdup(reply);
    if (!t || !r) { free(t); free(r); return; }
    char *lines[2048]; int nl = 0;
    for (char *l = t; l && *l && nl < 2048; ) { char *e = strchr(l, '\n'); if (e) *e = 0; lines[nl++] = l; l = e ? e + 1 : 0; }
    for (char *l = r; l && *l && g_nfix < FIX_MAX; ) {
        char *e = strchr(l, '\n');
        if (e) *e = 0;
        char *a = strchr(l, '|'), *b = a ? strchr(a + 1, '|') : 0;
        int idx = atoi(l);
        if (a && b && isdigit((unsigned char)*l) && idx >= 0 && idx < nl && !strchr(b + 1, '|')) {
            *a = 0; *b = 0;
            size_t tl = strlen(a + 1), al = strlen(b + 1);
            char *old = xstrdup(lines[idx]);
            char *p1 = old ? strchr(old, '|') : 0, *p2 = p1 ? strrchr(old, '|') : 0;
            if (tl >= 1 && tl <= 180 && al <= 120 && p1 && p2 > p1) {
                *p1 = 0; *p2 = 0;
                char *ot = opds_xml_text(old, strlen(old)), *oa = opds_xml_text(p1 + 1, strlen(p1 + 1));
                if (strcmp(ot ? ot : old, a + 1) || strcmp(oa ? oa : p1 + 1, b + 1)) {
                    Fix *f = &g_fix[g_nfix++];
                    f->line = idx;
                    f->title = xstrdup(a + 1); f->author = xstrdup(b + 1);
                    char sh[320], was[400];
                    snprintf(sh, sizeof sh, "%s  \xC2\xB7  %s", a + 1, b + 1);
                    snprintf(was, sizeof was, L("Was: %s  \xC2\xB7  %s"), ot ? ot : old, oa ? oa : p1 + 1);
                    f->shown = enc(sh); f->old = enc(was);
                }
                free(ot); free(oa);
            }
            free(old);
        }
        l = e ? e + 1 : 0;
    }
    free(t); free(r);
}

static void xml_put(FILE *f, const char *s) {
    for (; *s; s++) { if (*s == '&') fputs("&amp;", f); else if (*s == '<') fputs("&lt;", f); else if (*s == '>') fputs("&gt;", f); else fputc(*s, f); }
}

static void fixlib_apply(void) {
    char path[320], tmp[330], bak[330];
    snprintf(path, sizeof path, "%s/titles.txt", g_home);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    snprintf(bak, sizeof bak, "%s/titles.before-fix.txt", g_home);
    char *t = slurp(path, 0);
    FILE *f = t ? fopen(tmp, "w") : 0, *k = t ? fopen(bak, "w") : 0;
    if (k) { fputs(t, k); fclose(k); }
    if (f) {
        int n = 0;
        for (char *l = t; l && *l; n++) {
            char *e = strchr(l, '\n');
            if (e) *e = 0;
            const Fix *fx = 0;
            for (int i = 0; i < g_nfix; i++) if (g_fix[i].line == n) fx = &g_fix[i];
            char *base = strrchr(l, '|');
            if (fx && base) { xml_put(f, fx->title); fputc('|', f); xml_put(f, fx->author); fprintf(f, "%s\n", base); }
            else fprintf(f, "%s\n", l);
            l = e ? e + 1 : 0;
        }
        if (fclose(f) == 0) rename(tmp, path);
        sync();
    }
    free(t);
    fix_clear();
    load_books();
}

static void ex_tick(void) {
    if (!g_ex_pid) return;
    int st = 0;
    if (waitpid(g_ex_pid, &st, WNOHANG) != g_ex_pid) return;
    g_ex_pid = 0;
    int rc = WIFEXITED(st) ? WEXITSTATUS(st) : AI_ERR_OTHER;
    fprintf(stderr, "ai task %d: rc=%d\n", g_ex_task, rc);
    free(g_ex_text);
    char *t = rc == AI_OK ? slurp("/tmp/ink-ex.out", 0) : 0;
    if (t && g_ex_task == AI_TASK_FIXLIB) {
        fixlib_parse(t);
        free(t); t = 0;
        g_ex_text = 0;
        remove("/tmp/ink-ex.in"); remove("/tmp/ink-ex.out");
        if (g_screen == SC_EXPLAIN) {
            if (g_nfix) { g_screen = SC_FIXLIB; invalidate(MODE_SCREEN); }
            else { g_screen = SC_AI; dlg_info(L("Fix my library"), L("Your titles and authors all look right.")); invalidate(MODE_SCREEN); }
        }
        return;
    }
    g_ex_text = t ? enc(t) : xstrdup(rc == AI_ERR_NET ? L("Couldn't reach the server. Is Wi-Fi on?") :
                                     rc == AI_ERR_AUTH ? ai_key_rejected("") :
                                     rc == AI_ERR_BILLING ? L("The account for this key is out of credit.") :
                                     rc == AI_ERR_BUSY ? L("The service is busy. Please try again.") :
                                     rc == AI_ERR_REFUSED ? L("The model declined to answer this one.") :
                                     L("That didn't work. Please try again."));
    if (t) {            /* models will use markdown emphasis anyway, and it shows on the page */
        char *w = g_ex_text;
        for (char *r = g_ex_text; *r; r++) if (*r != '*') *w++ = *r;
        *w = 0;
    }
    if (t && g_ex_task == AI_TASK_RECAP) {
        char p[320];
        recap_path(p, sizeof p);
        FILE *f = fopen(p, "w");
        if (f) { fprintf(f, "%d\n%s", g_ex_upto, g_ex_text); fclose(f); }
    }
    if (t && g_ex_task == AI_TASK_DIGEST) {
        char p[340];
        digest_path(p, sizeof p);
        FILE *f = fopen(p, "w");
        if (f) { fputs(t, f); fputc('\n', f); fclose(f); }
    }
    free(t);
    remove("/tmp/ink-ex.in");
    remove("/tmp/ink-ex.out");
    if (g_screen == SC_EXPLAIN) invalidate(MODE_UI);
}

/* ---- Notes and highlights, across every book ---- */
#define NOTEBOOK_MAX 300
static int g_nb_book[NOTEBOOK_MAX], g_nb_count[NOTEBOOK_MAX], g_nnb, g_nb_first;

/* How many bookmarks, highlights and notes a book has, without opening it. */
static int notes_count(const char *base) {
    char save[sizeof g_cur], p[320];
    snprintf(save, sizeof save, "%s", g_cur);
    snprintf(g_cur, sizeof g_cur, "%s", base);
    notes_path(p, sizeof p);
    snprintf(g_cur, sizeof g_cur, "%s", save);
    char *t = slurp(p, 0);
    if (!t) return 0;
    Mark *m = 0;
    int n = notes_parse(t, &m);
    notes_free(m, n);
    free(t);
    return n;
}

static void notebooks_open(void) {
    g_nnb = 0; g_nb_first = 0;
    for (int i = 0; i < g_nbooks && g_nnb < NOTEBOOK_MAX; i++) {
        int n = notes_count(g_books[i].base);
        if (n > 0) { g_nb_book[g_nnb] = i; g_nb_count[g_nnb] = n; g_nnb++; }
    }
    g_screen = SC_NOTEBOOKS;
    invalidate(MODE_SCREEN);
}

/* ---------- drawing ---------- */

static UiStatus g_shown;      /* what the masthead on screen says */

/* ---------- OPDS: config + background sync ---------- */

#define OPDS_EVERY_S  3600
#define OPDS_RETRY_S  900
#define OPDS_MAX_RUN_S (45 * 60)

static char g_opds_url[1024], g_opds_user[128], g_opds_pass[128];
static pid_t g_opds_pid = 0;
static long long g_opds_next = 0, g_opds_started = 0;
static int  g_opds_new_seen = 0, g_lib_stale = 0;
static long long g_lib_scanned = 0;
static char g_opds_status[400] = "";

static void opds_conf_load(void) {
    g_opds_url[0] = g_opds_user[0] = g_opds_pass[0] = 0;
    FILE *f = fopen(OPDS_CONF, "r");
    if (!f) return;
    char line[1200];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "url=", 4)) snprintf(g_opds_url, sizeof g_opds_url, "%s", line + 4);
        else if (!strncmp(line, "user=", 5)) snprintf(g_opds_user, sizeof g_opds_user, "%s", line + 5);
        else if (!strncmp(line, "pass=", 5)) snprintf(g_opds_pass, sizeof g_opds_pass, "%s", line + 5);
    }
    fclose(f);
}

/* On the root filesystem, mode 600: /mnt/onboard is what a computer sees over USB. */
static void opds_conf_save(void) {
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.new", OPDS_CONF);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return;
    FILE *f = fdopen(fd, "w");
    if (!f) { close(fd); return; }
    fprintf(f, "url=%s\nuser=%s\npass=%s\n", g_opds_url, g_opds_user, g_opds_pass);
    fclose(f);
    rename(tmp, OPDS_CONF);
    sync();
}

static void opds_host(char *out, size_t n) {
    const char *h = strstr(g_opds_url, "://");
    h = h ? h + 3 : g_opds_url;
    snprintf(out, n, "%.*s", (int)strcspn(h, "/?#"), h);
}

static void opds_start(void) {
    if (g_opds_pid || !g_opds_url[0]) return;
    remove(OPDS_STATUS);
    g_opds_new_seen = 0;
    pid_t p = fork();
    if (p < 0) return;
    if (p == 0) {
        setpgid(0, 0);
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) dup2(dn, 0);
        int lg = open("/tmp/ink-opds.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (lg >= 0) { dup2(lg, 1); dup2(lg, 2); }
        execl("/proc/self/exe", "ink", "opds-sync", (char *)0);
        _exit(127);
    }
    setpgid(p, p);
    g_opds_pid = p;
    g_opds_started = time(0);
    g_opds_next = g_opds_started + OPDS_EVERY_S;
    fprintf(stderr, "opds: sync started\n");
    if (g_screen == SC_HOME) invalidate(MODE_UI);   /* the indicator: only those pixels refresh */
}

/* Prepare every cover at low priority, so browsing doesn't wait for them. */
static pid_t g_cov_pid = 0;

static void covers_start(void) {
    if (g_cov_pid) return;
    pid_t p = fork();
    if (p < 0) return;
    if (p == 0) {
        setpgid(0, 0);
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) { dup2(dn, 0); dup2(dn, 1); dup2(dn, 2); }
        execl(g_self, "ink", "covers", (char *)0);
        _exit(127);
    }
    setpgid(p, p);
    g_cov_pid = p;
}

static void covers_stop(void) {
    if (!g_cov_pid) return;
    kill(-g_cov_pid, SIGKILL);
    waitpid(g_cov_pid, 0, 0);
    g_cov_pid = 0;
}

static int do_covers(void) {
    nice(15);
    chdir("/");
    load_books();
    for (int i = 0; i < g_nbooks; i++) {
        int w = 0, h = 0;
        free(cover_get(g_books[i].base, &w, &h));
    }
    return 0;
}

/* Must not return while the worker can still touch /mnt/onboard. */
static void opds_stop(void) {
    covers_stop();
    tr_stop();
    ex_stop();
    if (!g_opds_pid) return;
    kill(-g_opds_pid, SIGTERM);
    for (int i = 0; i < 30; i++) {
        if (waitpid(g_opds_pid, 0, WNOHANG) == g_opds_pid) { g_opds_pid = 0; break; }
        usleep(100000);
    }
    if (g_opds_pid) { kill(-g_opds_pid, SIGKILL); waitpid(g_opds_pid, 0, 0); g_opds_pid = 0; }
    g_opds_next = 0;      /* interrupted: start again as soon as we can */
    if (g_screen == SC_HOME) invalidate(MODE_UI);
    fprintf(stderr, "opds: sync stopped\n");
}

/* status file -> display text; returns its state letter, 0 if none */
static char opds_read_status(void) {
    char line[500];
    read_str_file(OPDS_STATUS, line, sizeof line);
    char state = 0, *title = line;
    int n = 0, msg = 0, x = 0, y = 0;
    for (int k = 0; k < 5 && title; k++) title = strchr(title + 1, '|');
    if (!title || sscanf(line, "%c|%d|%d|%d|%d|", &state, &n, &msg, &x, &y) != 5) return 0;
    if (n != g_opds_new_seen) { g_opds_new_seen = n; g_lib_stale = 1; }
    char *e = enc(title + 1);
    switch (msg) {
    case OPDS_MSG_NO_SERVER:   snprintf(g_opds_status, sizeof g_opds_status, "%s", L("No server set")); break;
    case OPDS_MSG_CHECKING:    snprintf(g_opds_status, sizeof g_opds_status, "%s", L("Checking server")); break;
    case OPDS_MSG_AUTH:        snprintf(g_opds_status, sizeof g_opds_status, "%s", L("Wrong username or password")); break;
    case OPDS_MSG_UNREACHABLE: snprintf(g_opds_status, sizeof g_opds_status, "%s", L("Couldn't reach the server")); break;
    case OPDS_MSG_NOT_OPDS:    snprintf(g_opds_status, sizeof g_opds_status, "%s", L("That address isn't an OPDS catalogue")); break;
    case OPDS_MSG_FULL:        snprintf(g_opds_status, sizeof g_opds_status, "%s", L("Storage is nearly full, sync stopped")); break;
    case OPDS_MSG_DOWNLOADING: snprintf(g_opds_status, sizeof g_opds_status, L("Downloading %d of %d: %.200s"), x, y, e ? e : ""); break;
    case OPDS_MSG_FAILED:      snprintf(g_opds_status, sizeof g_opds_status, L("%d of %d downloads failed, will retry"), x, y); break;
    case OPDS_MSG_DONE:        snprintf(g_opds_status, sizeof g_opds_status, x == 1 ? L("Up to date, %d book on server") : L("Up to date, %d books on server"), x); break;
    default: g_opds_status[0] = 0; break;
    }
    free(e);
    return state;
}

/* ---- typefaces: Literata, plus whatever is in ink/fonts ---- */
#define FONT_DIR "/mnt/onboard/ink/fonts"
#define TF_MAX 24
static char g_tf_files[TF_MAX][200], g_tf_names[TF_MAX][48];
static int  g_ntf, g_tf_i;

static int tf_cmp(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

static void typeface_scan(void) {
    g_ntf = 1;
    snprintf(g_tf_names[0], sizeof g_tf_names[0], "Literata");
    g_tf_files[0][0] = 0;
    DIR *d = opendir(FONT_DIR);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && g_ntf < TF_MAX) {
        const char *dot = strrchr(e->d_name, '.');
        if (e->d_name[0] == '.' || !dot || (strcasecmp(dot, ".ttf") && strcasecmp(dot, ".otf"))) continue;
        if (strlen(e->d_name) >= sizeof g_tf_files[0]) continue;
        snprintf(g_tf_files[g_ntf], sizeof g_tf_files[0], "%s", e->d_name);
        g_ntf++;
    }
    closedir(d);
    qsort(g_tf_files[1], (size_t)(g_ntf - 1), sizeof g_tf_files[0], tf_cmp);
    for (int i = 1; i < g_ntf; i++) {
        char n[200];
        snprintf(n, sizeof n, "%s", g_tf_files[i]);
        char *dot = strrchr(n, '.');
        if (dot) *dot = 0;
        for (char *p = n; *p; p++) if (*p == '-' || *p == '_') *p = ' ';
        char *en = enc(n);
        snprintf(g_tf_names[i], sizeof g_tf_names[i], "%s", en ? en : n);
        free(en);
    }
}

/* In a child first: a broken font file mustn't be able to take ink down on every boot. */
static int typeface_try(const char *path) {
    pid_t p = fork();
    if (p == 0) {
        alarm(20);
        _exit(ink_typeface_load(path) ? 0 : 1);
    }
    if (p < 0) return 0;
    int st = 0;
    waitpid(p, &st, 0);
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

static int typeface_use(int i) {
    if (i <= 0 || i >= g_ntf) { ink_typeface_load(0); g_tf_i = 0; return 1; }
    char path[320];
    snprintf(path, sizeof path, FONT_DIR "/%s", g_tf_files[i]);
    if (!typeface_try(path) || !ink_typeface_load(path)) {
        fprintf(stderr, "font: can't use %s\n", g_tf_files[i]);
        return 0;
    }
    g_tf_i = i;
    return 1;
}

static void typeface_save(void) {
    char p[320];
    snprintf(p, sizeof p, "%s/typeface", g_home);
    FILE *f = fopen(p, "w");
    if (f) { fprintf(f, "%s\n", g_tf_files[g_tf_i]); fclose(f); }
}

/* the next one that loads */
static void typeface_next(void) {
    typeface_scan();
    if (g_tf_i >= g_ntf) g_tf_i = 0;
    for (int k = 1; k <= g_ntf; k++)
        if (typeface_use((g_tf_i + k) % g_ntf)) break;
    typeface_save();
}

static const char *const WEIGHT_NAMES[3] = { N_("Regular"), N_("Medium"), N_("Dark") };
static void reading_prefs_apply(void) {
    ui_read_mx = MARGIN_PX[g_margin_i];
    ink_set_text_weight(g_weight_i);
    layout_set_justify(g_justify_on);
}

/* ---- Settings > General ---- */
enum { GEN_TZ, GEN_SLEEP, GEN_TAP, GEN_NIGHT, GEN_COLOR, GEN_DELETE, GEN_RESUME, GEN_LANGUAGE, GEN_RESET, GEN_ABOUT, GEN_ROWS };
static int g_tz = -1;               /* in ZONES; -1 not chosen, which is UTC */
static const int SLEEP_MIN[] = { 5, 10, 20, 30, 60 };
#define SLEEP_N 5
static int g_sleep_i = 2, g_tap_mode_i = UI_TAP_STANDARD, g_tz_first;
/* About > Licences: a list, and each one's text in pages. */
static int g_lic_first, g_lic_i, g_lic_page;
static Layout g_licL;
#define LIC_PER 14
#define LIC_ROW_H 73      /* fourteen fit at this height, and they aren't worth a second page */
#define LIC_FACE 0
static const char *const TAP_NAMES[3] = { N_("Standard"), N_("Swapped"), N_("Always forward") };

static void tz_apply(void) {
    setenv("TZ", g_tz >= 0 ? ZONES[g_tz].posix : "UTC0", 1);
    tzset();
}

static void general_save(void) {
    char p[320];
    snprintf(p, sizeof p, "%s/general", g_home);
    FILE *f = fopen(p, "w");
    if (f) { fprintf(f, "%d %d %d\n%s\n", g_night, SLEEP_MIN[g_sleep_i], g_tap_mode_i, g_tz >= 0 ? ZONES[g_tz].name : ""); fclose(f); }
}

static void general_load(void) {
    char p[320], line[80];
    snprintf(p, sizeof p, "%s/general", g_home);
    FILE *f = fopen(p, "r");
    if (f) {
        int n = 0, m = 20, t = 0;
        char first[40] = "";
        if (fgets(first, sizeof first, f) && sscanf(first, "%d %d %d", &n, &m, &t) == 3) {
            g_night = n != 0;
            for (int i = 0; i < SLEEP_N; i++) if (SLEEP_MIN[i] == m) g_sleep_i = i;
            if (t >= 0 && t <= UI_TAP_FORWARD) g_tap_mode_i = t;
        }
        if (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\n")] = 0;
            for (int i = 0; i < ZONES_N; i++) if (!strcmp(ZONES[i].name, line)) g_tz = i;
        }
        fclose(f);
    }
    ink_set_image_invert(g_night);
    ui_set_tap_mode(g_tap_mode_i);
    tz_apply();
}

static void reading_prefs_save(void) {
    char p[320];
    snprintf(p, sizeof p, "%s/reading", g_home);
    FILE *f = fopen(p, "w");
    if (f) { fprintf(f, "%d %d %d %d %d\n", g_spacing_i, g_margin_i, g_weight_i, g_justify_on, g_hyphen); fclose(f); }
}

static void libsort_save(void) {
    char p[320];
    snprintf(p, sizeof p, "%s/libsort", g_home);
    FILE *f = fopen(p, "w");
    if (f) { fprintf(f, "%d\n", g_sort); fclose(f); }
}

static const int REFRESH_STEPS[] = { 1, 2, 4, 8, 16, 0 };
#define REFRESH_N 6
static void refresh_save(void) {
    char p[320];
    snprintf(p, sizeof p, "%s/refresh", g_home);
    FILE *f = fopen(p, "w");
    if (f) { fprintf(f, "%d\n", g_refresh_every); fclose(f); }
}

static void reading_prefs_load(void) {
    char p[320];
    snprintf(p, sizeof p, "%s/reading", g_home);
    FILE *f = fopen(p, "r");
    if (f) {
        int a = 1, b = 1, w = 0, j = 1, h = 1;
        int got = fscanf(f, "%d %d %d %d %d", &a, &b, &w, &j, &h);     /* older files have only the first two */
        if (got >= 2 && a >= 0 && a < 3 && b >= 0 && b < 3) { g_spacing_i = a; g_margin_i = b; }
        if (got == 5 && w >= 0 && w < 3) { g_weight_i = w; g_justify_on = j != 0; g_hyphen = h != 0; }
        fclose(f);
    }
    reading_prefs_apply();
    general_load();
    snprintf(p, sizeof p, "%s/libsort", g_home);
    int so = read_int_file(p, SORT_RECENT);
    if (so >= 0 && so < SORT_COUNT) g_sort = so;
    snprintf(p, sizeof p, "%s/keyboard", g_home);
    int kl = read_int_file(p, KB_LATIN);
    if (kl >= 0 && kl < kb_count()) g_kb_lang = kl;
    snprintf(p, sizeof p, "%s/refresh", g_home);
    int re = read_int_file(p, 8);
    for (int i = 0; i < REFRESH_N; i++) if (REFRESH_STEPS[i] == re) g_refresh_every = re;
    typeface_scan();
    snprintf(p, sizeof p, "%s/typeface", g_home);
    char want[200] = "";
    read_str_file(p, want, sizeof want);
    if (want[0])
        for (int i = 1; i < g_ntf; i++)
            if (!strcmp(g_tf_files[i], want)) { typeface_use(i); break; }
}

/* ---- search results ---- */
static int reader_rtl(void) { return doc_fixed(g_cur) ? g_manga : tr_active() && g_trL_chunk >= 0 ? g_trL.rtl : g_L.rtl; }

static void render_search(Surface *s, const UiStatus *st) {
    UiTocRow *rows = calloc((size_t)(g_nfound ? g_nfound : 1), sizeof *rows);
    static char snip[UI_RESULTS_PER + 1][330];
    int per = UI_RESULTS_PER;
    for (int r = 0; rows && r < per && g_found_first + r < g_nfound; r++) {
        int i = g_found_first + r, off = g_found[i], a = off, b = off, n = 0;
        while (a > 0 && off - a < 28 && (unsigned char)g_L.text[a - 1] >= 32) a--;
        while (a < off && g_L.text[a] != ' ') a++;     /* start on a word */
        if (a < off) a++;
        while (a > 0 && ((unsigned char)g_L.text[a] & 0xC0) == 0x80) a--;      /* never mid-character */
        if (a > 0 && (unsigned char)g_L.text[a - 1] >= 32) snip[r][n++] = '\x85';
        for (b = a; (size_t)b < g_L.text_len && b - a < 300 && n < 328; b++)
            snip[r][n++] = (unsigned char)g_L.text[b] < 32 ? ' ' : g_L.text[b];
        snip[r][n] = 0;
        rows[i].title = snip[r];
        rows[i].page = layout_page_for_offset(&g_L, off);
    }
    char *eq = enc(g_found_q);
    char title[100];
    snprintf(title, sizeof title, "%s", L("Search"));
    char sub[400];
    snprintf(sub, sizeof sub, L("%s for \x93%s\x94"), g_found_sub, eq ? eq : "");
    if (rows) ui_results(s, title, sub, rows, g_nfound, g_found_first, L("Back to reading"), L("Nothing found in this book."), st);
    free(eq); free(rows);
}

/* ---- device: everything the hardware will say, on one page ---- */
enum { DEV_POWER, DEV_VOLTS, DEV_HEALTH, DEV_TEMPS, DEV_REFRESH, DEV_WAKES, DEV_CALIB, DEV_SLEEP, DEV_ROWS };

static int thermal_c(int zone) {
    char p[80];
    snprintf(p, sizeof p, "/sys/class/thermal/thermal_zone%d/temp", zone);
    return (read_int_file(p, -1000000) + 500) / 1000;
}

static void render_device(Surface *s, const UiStatus *st) {
    char power[120], volts[32], health[120], temps[120], refresh[100], state[32] = "";
    read_str_file(BAT_DIR "status", state, sizeof state);
    int ma = read_int_file(BAT_DIR "current_now", 0) / 1000, cap = read_int_file(BAT_DIR "capacity", -1);
    if (ma < 0) ma = -ma;
    snprintf(power, sizeof power, !strncmp(state, "Charging", 8) ? L("%d%%, charging %d mA") : !strncmp(state, "Full", 4) ? L("%d%%, full %d mA") : L("%d%%, using %d mA"), cap, ma);
    snprintf(volts, sizeof volts, "%.2f V", read_int_file(BAT_DIR "voltage_now", 0) / 1e6);
    int full = read_int_file(BAT_DIR "charge_full", 0) / 1000, design = read_int_file(BAT_DIR "charge_full_design", 0) / 1000;
    if (design > 0) snprintf(health, sizeof health, L("%d%%, %d of %d mAh"), full * 100 / design, full, design);
    else snprintf(health, sizeof health, L("Unknown"));
    snprintf(temps, sizeof temps, L("Battery %d\xB0  \xB7  CPU %d\xB0"), thermal_c(1), thermal_c(0));
    if (!g_refresh_every) snprintf(refresh, sizeof refresh, L("Never"));
    else if (g_refresh_every == 1) snprintf(refresh, sizeof refresh, L("Every page"));
    else snprintf(refresh, sizeof refresh, L("Every %d pages"), g_refresh_every);
    UiRow r[DEV_ROWS] = {
        [DEV_POWER]   = { ICO_BOLT,    L("Battery"),        power, 0 },
        [DEV_VOLTS]   = { ICO_BATTERY, L("Voltage"),        volts, 0 },
        [DEV_HEALTH]  = { ICO_BATTERY, L("Battery health"), health, 0 },
        [DEV_TEMPS]   = { ICO_INFO,    L("Temperature"),    temps, 0 },
        [DEV_REFRESH] = { ICO_REFRESH, L("Full refresh"),   refresh, 0 },
        [DEV_WAKES]   = { ICO_MOON,    L("Wake history"),   "", 1 },
        [DEV_CALIB]   = { ICO_TARGET,  L("Calibrate touch"), "", 1 },
        [DEV_SLEEP]   = { ICO_MOON,    L("Sleep"), "", 0 },
    };
    ui_settings(s, ui_label("Device"), L("Live readings from the hardware"), r, DEV_ROWS, L("Back to Settings"), st);
}

/* ---- reading stats ---- */
static void render_stats(Surface *s, const UiStatus *st) {
    long ds, dp, ws, wp, as, ap;
    stats_sum(1, &ds, &dp); stats_sum(7, &ws, &wp); stats_sum(0, &as, &ap);
    char today[120], week[120], all[120], days[16], fin[16], going[16], d[64];
    fmt_duration(ds, d, sizeof d); snprintf(today, sizeof today, L("%s  \xB7  %ld pages"), d, dp);
    fmt_duration(ws, d, sizeof d); snprintf(week, sizeof week, L("%s  \xB7  %ld pages"), d, wp);
    fmt_duration(as, d, sizeof d); snprintf(all, sizeof all, L("%s  \xB7  %ld pages"), d, ap);
    int finished = 0, reading = 0;
    for (int i = 0; i < g_nbooks; i++) {
        if (book_status(&g_books[i])==3) finished++;
        else if (book_status(&g_books[i])==2) reading++;
    }
    snprintf(days, sizeof days, "%d", g_nstats);
    snprintf(fin, sizeof fin, "%d", finished);
    snprintf(going, sizeof going, "%d", reading);
    UiRow r[] = {
        { ICO_CLOCK, L("Today"),         today, 0 },
        { ICO_CLOCK, L("Last 7 days"),   week, 0 },
        { ICO_CLOCK, L("All time"),      all, 0 },
        { ICO_LIST,  L("Days reading"),  days, 0 },
        { ICO_CHECK, L("Books finished"), fin, 0 },
        { ICO_BOOK,  L("Books in progress"), going, 0 },
        { ICO_TRASH, L("Clear reading stats"), "", 0 },
    };
    ui_settings(s, ui_label("Reading stats"), L("Counted as you turn pages"), r, 7, L("Back to Settings"), st);
}

/* ---- wake history, from the power log ---- */
#define WAKE_ROWS 11
static void render_wakes(Surface *s, const UiStatus *st) {
    static char label[WAKE_ROWS][100], value[WAKE_ROWS][100];
    UiRow r[WAKE_ROWS];
    int n = 0;
    size_t len = 0;
    char *log = slurp("/ink-power.log", &len);
    /* newest first: walk the lines backwards */
    for (long i = (long)len - 1; log && i >= 0 && n < WAKE_ROWS; i--) {
        if (i > 0 && log[i - 1] != '\n') continue;
        char *line = log + i, *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *w = strstr(line, "woke after ");
        int bat = -1, irq = 0;
        long secs = 0;
        char when[16] = "";
        if (w && sscanf(line, "%11[-0-9: ]", when) == 1 && sscanf(w, "woke after %lds", &secs) == 1) {
            char *b = strstr(line, "bat="), *q = strstr(w, "irq=");
            if (b) bat = atoi(b + 4);
            if (q) irq = atoi(q + 4);
            char d[64];
            fmt_duration(secs, d, sizeof d);
            snprintf(label[n], sizeof label[n], "%s  \xB7  %s", when, d);
            snprintf(value[n], sizeof value[n], "%s, %d%%", irq == 58 ? L("Cover") : irq == 90 ? L("Power or clock") : L("Other"), bat);
            r[n].icon = ICO_MOON; r[n].label = label[n]; r[n].value = value[n]; r[n].chevron = 0;
            n++;
        }
    }
    free(log);
    ui_settings(s, L("Wake history"), n ? L("When it woke, how long it slept, what woke it") : L("Nothing recorded yet"), r, n, L("Back to Device"), st);
}

/* the model in use, for the Settings row */
static const char *ai_summary(void) {
    int p = ai_effective(&g_ai, INK_KEYS);
    return p < 0 ? L("No key") : ai_model_find(p, g_ai.model[p])->name;
}

/* ---- Settings > AI ---- */
static int g_ai_pick = AI_CLAUDE;
enum { AIR_CLAUDE, AIR_OPENAI, AIR_USE, AIR_KEY1, AIR_KEY2, AIR_FIXLIB, AIR_ROWS };

static void effort_text(int p, char *o, size_t n) {
    const char *e = ai_effort_for(&g_ai, p);
    const char *name = !strcmp(e, "low") ? L("Low") : !strcmp(e, "medium") ? L("Medium") : L("High");
    snprintf(o, n, g_ai.effort[p][0] ? "%s" : L("Auto: %s"), name);
}

static void render_ai(Surface *s, const UiStatus *st) {
    int p = ai_effective(&g_ai, INK_KEYS);
    char sub[200];
    if (p >= 0) snprintf(sub, sizeof sub, L("Reading with %s"), ai_model_find(p, g_ai.model[p])->name);
    else snprintf(sub, sizeof sub, "%s", L("Add a key to translate and explain"));
    UiRow r[AIR_ROWS] = {
        [AIR_CLAUDE] = { UI_LOGO_CLAUDE, L("Claude model"), ai_model_find(AI_CLAUDE, g_ai.model[AI_CLAUDE])->name, 1 },
        [AIR_OPENAI] = { UI_LOGO_OPENAI, L("OpenAI model"), ai_model_find(AI_OPENAI, g_ai.model[AI_OPENAI])->name, 1 },
        [AIR_USE]    = { ICO_CHECK, L("Use"), ai_provider_name(g_ai.provider), 0 },
        [AIR_KEY1]   = { ICO_LOCK, L("Claude key"), ai_has_key(AI_CLAUDE, INK_KEYS) ? L("Set") : L("Not set"), 0 },
        [AIR_KEY2]   = { ICO_LOCK, L("OpenAI key"), ai_has_key(AI_OPENAI, INK_KEYS) ? L("Set") : L("Not set"), 0 },
        [AIR_FIXLIB] = { ICO_SPARKLES, L("Fix my library"), ai_need() ? ai_need() : L("Titles and authors"), 1 },
    };
    ui_settings(s, L("AI"), sub, r, AIR_ROWS, L("Back to Settings"), st);
}

static void render_ai_pick(Surface *s, const UiStatus *st) {
    const AiModel *m = ai_models(g_ai_pick);
    UiRow r[AI_MODELS_PER + 1];
    char eff[100];
    effort_text(g_ai_pick, eff, sizeof eff);
    r[AI_MODELS_PER] = (UiRow){ ICO_BOLT, L("Effort"), eff, 0 };
    int logo = g_ai_pick == AI_OPENAI ? UI_LOGO_OPENAI : UI_LOGO_CLAUDE;
    for (int i = 0; i < AI_MODELS_PER; i++) {
        r[i].icon = logo;
        r[i].label = m[i].name;
        r[i].value = strcmp(m[i].id, g_ai.model[g_ai_pick]) ? ui_label(m[i].note) : i == 0 ? L("Recommended, selected") : L("Selected");
        r[i].chevron = 0;
    }
    ui_settings(s, ai_provider_name(g_ai_pick), L("The first is the cheapest, and all most books need."), r, AI_MODELS_PER + 1, L("Back to AI"), st);
}

static void settings_rows(UiRow *r, char *wifi, size_t wn, char *fl, size_t fn, char *txt, size_t tn) {
    wifi_state_line();
    char ssid[128], st[48], ip[48];
    wifi_status(ssid, sizeof ssid, st, sizeof st, ip, sizeof ip);
    char *e = enc(ssid);
    snprintf(wifi, wn, "%s", !strcmp(st, "COMPLETED") ? e : st[0] ? L("Not connected") : L("Off"));
    free(e);
    snprintf(fl, fn, "%d%%", frontlight_get());
    snprintf(txt, tn, L("%d of %d"), ink_font_current() + 1, ink_font_count());
    static char stats_today[100];
    stats_today_text(stats_today, sizeof stats_today);
    UiRow rows[] = {
        { ICO_SETTINGS, L("General"),        "",   1 },
        { ICO_WIFI,   L("Wi-Fi"),            wifi, 1 },
        { ICO_BOOK,   L("Book sync"),        g_opds_url[0] ? (g_opds_pid ? L("Syncing") : L("On")) : L("Off"), 1 },
        { ICO_BRIGHT, L("Light"),            fl,   1 },
        { ICO_FONT,   L("Text size"),        txt,  1 },
        { ICO_SPARKLES, L("AI"),             ai_summary(), 1 },
        { ICO_USB,    L("USB storage"),      "",   1 },
        { ICO_CLOCK,  L("Reading stats"),    stats_today, 1 },
        { ICO_BATTERY, L("Device"),          "",   1 },
        { ICO_LIST,   L("Notes and highlights"), "", 1 },
        { ICO_POWER,  L("Restart or power off"), "", 0 },
    };
    memcpy(r, rows, sizeof rows);
}
#define SETTINGS_N 11
enum { ROW_GENERAL, ROW_WIFI, ROW_SYNC, ROW_LIGHT, ROW_TEXT, ROW_AI, ROW_USB, ROW_STATS, ROW_DEVICE, ROW_NOTES, ROW_POWER };

/* Only enter the cache folders. Never follow a link from USB storage. */
static double cache_walk(int parent,const char *name,int depth,int clear,int *failed) {
    int fd=openat(parent,name,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if (fd<0) { if (errno!=ENOENT) *failed=1; return 0; }
    DIR *dir=fdopendir(fd);
    if (!dir) { close(fd); *failed=1; return 0; }
    struct dirent *entry;
    double bytes=0;
    while ((entry=readdir(dir))) {
        const char *leaf=entry->d_name;
        if (!strcmp(leaf,".") || !strcmp(leaf,"..")) continue;
        struct stat sb;
        if (fstatat(fd,leaf,&sb,AT_SYMLINK_NOFOLLOW)) { *failed=1; continue; }
        if (S_ISDIR(sb.st_mode)) {
            if (depth>=3) { *failed=1; continue; }
            bytes+=cache_walk(fd,leaf,depth+1,clear,failed);
        } else bytes+=(double)sb.st_size;
        if (clear && unlinkat(fd,leaf,S_ISDIR(sb.st_mode)?AT_REMOVEDIR:0)) *failed=1;
    }
    closedir(dir);
    return bytes;
}

static char g_cache_size[100];
static void cache_usage(int clear) {
    int fd=open(g_home,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if (fd<0) { snprintf(g_cache_size,sizeof g_cache_size,L("Unavailable")); return; }
    /* Workers write into these folders: stop them first. Translation stays off until asked
     * for again, so nothing is sent twice without the reader knowing. */
    if (clear) { opds_stop(); imgs_clear(); tr_book_closed(); ex_stop(); covers_stop(); }
    int failed=0;
    double bytes=cache_walk(fd,"cache",0,clear,&failed);
    bytes+=cache_walk(fd,"covers3",0,clear,&failed);
    const char *sleep_cache[]={"sleepcover.raw","sleepcover.dim"};
    for (int i=0;i<2;i++) {
        struct stat sb;
        if (!fstatat(fd,sleep_cache[i],&sb,AT_SYMLINK_NOFOLLOW)) {
            bytes+=(double)sb.st_size;
            if (clear && unlinkat(fd,sleep_cache[i],0)) failed=1;
        } else if (errno!=ENOENT) failed=1;
    }
    close(fd);
    if (clear) covers_start();
    if (failed) snprintf(g_cache_size,sizeof g_cache_size,L("Incomplete"));
    else snprintf(g_cache_size,sizeof g_cache_size,"%.1f MB",clear ? 0.0 : bytes/1e6);
    if (clear) { go_home(); if (failed) dlg_info(L("Cache"),L("Some files could not be removed.")); }
}

static void render_base(void) {
    Surface *s = &g_base;
    UiStatus st; read_status(&st);
    st.syncing = g_opds_pid != 0;
    g_shown = st;
    surf_clear(s, COL_PAPER);
    switch (g_screen) {
    case SC_COLLECTIONS: {
        /* names stay UTF-8 for matching; only the rows on this page are converted to show */
        UiTocRow *shown=g_ngroups ? malloc((size_t)g_ngroups*sizeof *shown) : NULL;
        if (g_ngroups && !shown) break;
        if (shown) memcpy(shown,g_groups,(size_t)g_ngroups*sizeof *shown);
        int last=g_group_first+UI_RESULTS_PER < g_ngroups ? g_group_first+UI_RESULTS_PER : g_ngroups;
        for (int i=g_group_first;i<last;i++) shown[i].title=enc(g_groups[i].title);
        ui_results(s,ui_label("Collections"),ui_label("Books in each collection"),shown,g_ngroups,
                   g_group_first,ui_label("Library options"),ui_label("Hold a book to organise it"),&st);
        for (int i=g_group_first;i<last;i++) free((char *)shown[i].title);
        free(shown);
        break;
    }
    case SC_VIEW: {
        UiRow r[]={
            {ICO_LIST,L("View"),g_list ? L("List") : L("Covers"),0},
            {ICO_BOOK,L("All books"),"",1},{ICO_BOOK,L("Unread"),"",1},{ICO_BOOK,L("Reading"),"",1},
            {ICO_CHECK,L("Finished"),"",1},{ICO_CHECK,L("Favourites"),"",1},{ICO_CLOCK,L("History"),"",1},
            {ICO_LIST,L("Collections"),"",1},
            {ICO_REFRESH,L("Clear filters"),"",0}
        };
        ui_settings(s,ui_label("Library options"),ui_label("Hold a book to organise it"),r,9,L("Back to library"),&st);
        break;
    }
    case SC_DETAILS: {
        Book *b=&g_books[g_detail];
        char *collection=enc(b->collection), marks[16];
        snprintf(marks,sizeof marks,"%d",g_detail_marks);
        UiRow r[DET_ROWS]={
            [DET_OPEN]={ICO_BOOK,L("Open"),g_size,1},
            [DET_NOTES]={ICO_LIST,L("Notes & bookmarks"),g_detail_marks?marks:ui_label("None"),1},
            [DET_FAVOURITE]={ICO_CHECK,L("Favourite"),b->favourite?L("Yes"):L("No"),0},
            [DET_STATUS]={ICO_BOOK,L("Status"),ui_label(STATUS[b->status]),0},
            [DET_COLLECTION]={ICO_LIST,L("Collection"),collection,1},
            [DET_SHOW]={ICO_LIST,L("Show collection"),b->collection[0]?"":ui_label("None"),1},
            [DET_PUBLISHER]={ICO_INFO,L("Publisher"),g_info.publisher,0},
            [DET_SERIES]={ICO_INFO,L("Series"),g_info.series,0},
            [DET_LANGUAGE]={ICO_INFO,L("Language"),g_info.language,0},
            [DET_SYNOPSIS]={ICO_BOOK,L("Synopsis"),g_info.synopsis[0]?"":ui_label("Unavailable"),1},
            [DET_DELETE]={ICO_TRASH,L("Delete book"),"",1}
        };
        ui_settings(s,b->title,b->author,r,DET_ROWS,L("Back to library"),&st);
        free(collection);
        break;
    }
    case SC_SUMMARY:
        ui_explain(s,ui_label("Synopsis"),g_books[g_detail].title,g_info.synopsis,&st);
        break;
    case SC_HOME: {
        int per = UI_GRID_COLS * UI_GRID_ROWS;
        int pages = (g_nview + per - 1) / per;
        if (pages < 1) pages = 1;
        if (g_grid_page >= pages) g_grid_page = pages - 1;
        ui_home_filter(g_lib_note[0] ? g_lib_note : 0);
        ui_home(s, g_nview, g_grid_page, pages, &st);
        for (int c = 0; c < per; c++) {
            int i = g_grid_page * per + c;
            if (i >= g_nview) break;
            int w = 0, h = 0;
            if (list_mode() && g_overlay!=OV_LIBSEARCH) {
                Book *b=&g_books[i];
                char detail[64];
                if (g_filter==5) {
                    struct tm tmv; localtime_r(&b->last,&tmv);
                    strftime(detail,sizeof detail,"%d %b %Y  %H:%M",&tmv);
                } else snprintf(detail,sizeof detail,"%s  %d%%",ui_label(STATUS[book_status(b)]),b->progress<0?0:b->progress/10);
                ui_book_row(s,c,b->title,b->author,detail,b->favourite);
                continue;
            }
            unsigned char *rgb = cover_get(g_books[i].base, &w, &h);
            ui_cover(s, c, rgb, w, h, g_books[i].progress, g_books[i].title, g_books[i].author);
            free(rgb);
        }
        break;
    }
    case SC_READER:
        if (g_layout_valid) {
            if (doc_fixed(g_cur) || g_zoom_image>=0) {
                draw_book_image(NULL,s,g_zoom_image>=0 ? g_zoom_image : g_page,0,0,UI_W,UI_H);
                break;
            }
            static LayoutMark lm[256];
            int nm = 0;
            if (tr_active() && tr_load_current()) {
                tr_update_book_page();
                layout_set_marks(0, 0);          /* highlights belong to the original text */
                g_tr_chip = 0;
                ui_reader(s, &g_trL, g_tr_page, g_cur_title, draw_book_image, 0, g_page, -g_pages, ui_label(TR_LANGS[g_tr_lang]));
            } else {
                for (int i = 0; i < g_nmarks && nm < 254; i++) {
                    if (g_marks[i].type==MARK_BOOKMARK || layout_page_for_offset(&g_L,g_marks[i].off)>g_page ||
                        layout_page_for_offset(&g_L,g_marks[i].off+g_marks[i].len-1)<g_page) continue;
                    lm[nm].off = g_marks[i].off; lm[nm].len = g_marks[i].len;
                    lm[nm++].color = g_marks[i].type == MARK_NOTE ? COL_MARK_NOTE : COL_MARK_HL;
                }
                if (g_sel) { lm[nm].off = g_sel_a; lm[nm].len = g_sel_b - g_sel_a; lm[nm++].color = COL_MARK_SEL; }
                if (g_hit_len > 0) { lm[nm].off = g_hit_off; lm[nm].len = g_hit_len; lm[nm++].color = COL_MARK_SEL; }
                layout_set_marks(lm, nm);
                const char *title = g_cur_title;
                if (tr_active()) title = !wifi_is_up() ? L("Translation paused: no Wi-Fi") :
                                         g_tr_err == AI_ERR_NET ? L("Translation: can't reach the server") :
                                         g_tr_err ? L("Translation failed, will try again") : L("Translating\x85");
                ui_reader(s, &g_L, g_page, title, draw_book_image, 0, g_page, tr_active() ? -g_pages : g_pages,
                          tr_enabled() ? (g_tr_show ? ui_label(TR_LANGS[g_tr_lang]) : L("Original")) : 0);
            }
            layout_set_marks(0, 0);
        }
        break;
    case SC_SETTINGS: {
        UiRow r[SETTINGS_N];
        char wifi[200], fl[16], txt[64], foot[256];
        settings_rows(r, wifi, sizeof wifi, fl, sizeof fl, txt, sizeof txt);
        struct statvfs v;
        double gb = statvfs("/mnt/onboard", &v) == 0 ? (double)v.f_bavail * v.f_frsize / 1e9 : 0;
        snprintf(foot, sizeof foot, L("%.1f GB free   \xB7   %d books   \xB7   ink %s"), gb, g_nbooks, INK_VERSION);
        ui_settings(s, ui_label("Settings"), 0, r, SETTINGS_N, foot, &st);
        break;
    }
    case SC_TOC: {
        int n = g_toc_tab ? g_nmarks : (g_layout_valid ? g_L.nchapters : 0);
        UiTocRow *rows = malloc(sizeof(UiTocRow) * (n ? n : 1));
        char **own = calloc((size_t)(n ? n : 1), sizeof(char *));
        if (rows && own) {
            for (int i = 0; i < n; i++) {
                if (g_toc_tab) {
                    own[i] = g_marks[i].type==MARK_BOOKMARK ? xstrdup(ui_label("Bookmark")) : enc(g_marks[i].note ? g_marks[i].note : (g_marks[i].quote ? g_marks[i].quote : ""));
                    rows[i].title = own[i];
                    rows[i].page = layout_page_for_offset(&g_L, g_marks[i].off);
                } else {
                    rows[i].title = g_L.chapters[i].title;
                    rows[i].page = layout_page_of_line(&g_L, g_L.chapters[i].line);
                }
            }
            ui_toc(s, g_cur_title, rows, n, g_toc_first, g_toc_tab ? -1 : layout_chapter_of_page(&g_L, g_page),
                   g_toc_tab, g_nmarks, &st);
        }
        for (int i = 0; own && i < n; i++) free(own[i]);
        free(rows); free(own);
        break;
    }
    case SC_EXPLAIN:
        ui_explain(s, ui_label(g_ex_title), g_ex_quote, g_ex_text, &st);
        break;
    case SC_SEARCH:
        render_search(s, &st);
        break;
    case SC_BOOKAI: {
        ui_book_ai(s, g_cur_title, ai_need(), g_tr_on, ui_label(TR_LANGS[g_tr_lang]), &st);
        break;
    }
    case SC_NOTEBOOKS: {
        UiTocRow rows[NOTEBOOK_MAX];
        for (int i = 0; i < g_nnb; i++) { rows[i].title = g_books[g_nb_book[i]].title; rows[i].page = g_nb_count[i] - 1; }
        ui_results(s, L("Notes and highlights"), g_nnb ? L("Tap a book, and the number is how many you've kept") : "", rows, g_nnb, g_nb_first,
                   L("Back to Settings"), L("Nothing yet. Hold a word while reading to highlight it or add a note."), &st);
        break;
    }
    case SC_FIXLIB: {
        UiFixRow rows[FIX_MAX];
        for (int i = 0; i < g_nfix; i++) { rows[i].fresh = g_fix[i].shown; rows[i].old = g_fix[i].old; }
        ui_fixlib(s, rows, g_nfix, g_fix_first, &st);
        break;
    }
    case SC_DEVICE:
        render_device(s, &st);
        break;
    case SC_GENERAL: {
        char mins[64];
        snprintf(mins, sizeof mins, L("%d minutes"), SLEEP_MIN[g_sleep_i]);
        UiRow r[GEN_ROWS] = {
            [GEN_TZ]     = { ICO_CLOCK, L("Time zone"), g_tz >= 0 ? ZONES[g_tz].name : L("UTC"), 1 },
            [GEN_SLEEP]  = { ICO_MOON, L("Sleep after"), mins, 0 },
            [GEN_TAP]    = { ICO_BOOK, L("Page turns"), ui_label(TAP_NAMES[g_tap_mode_i]), 0 },
            [GEN_NIGHT]  = { ICO_MOON, L("Night mode"), g_night ? L("On") : L("Off"), 0 },
            [GEN_COLOR]  = { ICO_BRIGHT, L("Colourful mode"), ui_colorful() ? L("On") : L("Off"), 0 },
            [GEN_DELETE] = { ICO_TRASH, L("Delete a book"), "", 1 },
            [GEN_RESUME] = { ICO_BOOK,L("Resume on startup"),g_resume?L("On"):L("Off"),0 },
            [GEN_LANGUAGE] = { ICO_LIST,L("Language"),ui_lang_name(ui_lang()),1 },
            [GEN_RESET]  = { ICO_REFRESH, L("Factory reset"), "", 1 },
            [GEN_ABOUT]  = { ICO_INFO, L("About"), "", 1 },
        };
        ui_settings(s, ui_label("General"), 0, r, GEN_ROWS, L("Back to Settings"), &st);
        break;
    }
    case SC_TZ: {
        UiRow r[UI_TZ_PER];
        static char off[UI_TZ_PER][16];
        int n = 0;
        for (int i = g_tz_first; i < ZONES_N && n < UI_TZ_PER; i++, n++) {
            int m = ZONES[i].std_min, am = m < 0 ? -m : m;
            if (!m) snprintf(off[n], sizeof off[n], "UTC");
            else if (am % 60) snprintf(off[n], sizeof off[n], "UTC%c%d:%02d", m < 0 ? '-' : '+', am / 60, am % 60);
            else snprintf(off[n], sizeof off[n], "UTC%c%d", m < 0 ? '-' : '+', am / 60);
            r[n] = (UiRow){ i == g_tz || (g_tz < 0 && !strcmp(ZONES[i].name, "UTC")) ? ICO_CHECK : UI_ICON_NONE, ZONES[i].name, off[n], 0 };
        }
        char foot[160];
        snprintf(foot, sizeof foot, L("Back to General  \xB7  page %d of %d"), g_tz_first / UI_TZ_PER + 1, (ZONES_N + UI_TZ_PER - 1) / UI_TZ_PER);
        ui_settings(s, ui_label("Time zone"), L("Clocks follow daylight saving. Swipe for more."), r, n, foot, &st);
        break;
    }
    case SC_LICENSES: {
        UiRow r[LIC_PER];
        int n = 0;
        for (int i = g_lic_first; i < LICENSES_N && n < LIC_PER; i++, n++)
            r[n] = (UiRow){ UI_ICON_NONE, LICENSES[i].name, LICENSES[i].kind, 1 };
        char foot[160];
        if (LICENSES_N > LIC_PER) snprintf(foot, sizeof foot, L("Back to About  \xB7  page %d of %d"), g_lic_first / LIC_PER + 1, (LICENSES_N + LIC_PER - 1) / LIC_PER);
        else snprintf(foot, sizeof foot, L("Back to About"));
        ui_settings_row_h(LIC_ROW_H);
        ui_settings(s, ui_label("Licences"), L("ink, and the open-source work it is built on"), r, n, foot, &st);
        ui_settings_row_h(UI_ROW_H);
        break;
    }
    case SC_LICENSE: {
        char sub[100];
        snprintf(sub, sizeof sub, L("Page %d of %d"), g_lic_page + 1, layout_page_count(&g_licL));
        int old = ink_font_current();
        ink_font_select(LIC_FACE);
        layout_set_justify(0);
        ui_license(s, &g_licL, g_lic_page, LICENSES[g_lic_i].name, sub, &st);
        layout_set_justify(g_justify_on);
        ink_font_select(old);
        break;
    }
    case SC_ABOUT: {
        char store[120], books[16], ver[24];
        struct statvfs v;
        if (statvfs("/mnt/onboard", &v) == 0)
            snprintf(store, sizeof store, L("%.1f GB free of %.1f"), (double)v.f_bavail * v.f_frsize / 1e9, (double)v.f_blocks * v.f_frsize / 1e9);
        else snprintf(store, sizeof store, L("Unknown"));
        snprintf(books, sizeof books, "%d", g_nbooks);
        snprintf(ver, sizeof ver, "ink %s", INK_VERSION);
        UiRow r[] = {
            { ICO_INFO, L("Version"), ver, 0 },
            { ICO_BOOK, L("Device"), "Kobo Clara Colour", 0 },
            { ICO_USB, L("Storage"), store, 0 },
            { ICO_BOOK, L("Books"), books, 0 },
            { ICO_LIST, L("Licences"), L("ink is GPL-3.0-or-later"), 1 },
            { ICO_TRASH, L("Clear cache"), g_cache_size, 1 },
        };
        ui_settings(s, ui_label("About"), 0, r, 6, L("Back to General"), &st);
        break;
    }
    case SC_AI:
        render_ai(s, &st);
        break;
    case SC_AIPICK:
        render_ai_pick(s, &st);
        break;
    case SC_STATS:
        render_stats(s, &st);
        break;
    case SC_WAKES:
        render_wakes(s, &st);
        break;
    case SC_LANG: {
        UiRow r[TR_LANG_PER];
        int n = 0;
        for (int p = g_lang_first; p < TR_NLANGS && n < TR_LANG_PER; p++, n++) {
            int i = g_lang_order[p];
            r[n].icon = i == g_tr_lang ? ICO_CHECK : UI_ICON_NONE;
            r[n].label = ui_label(TR_LANGS[i]); r[n].value = TR_NATIVE[i]; r[n].chevron = 0;
        }
        char foot[160];
        snprintf(foot, sizeof foot, L("Back to AI  \xB7  page %d of %d"), g_lang_first / TR_LANG_PER + 1, (TR_NLANGS + TR_LANG_PER - 1) / TR_LANG_PER);
        ui_settings(s, ui_label("Language"), L("Translate pages into this. Swipe for more."), r, n, foot, &st);
        break;
    }
    case SC_UILANG: {
        UiRow r[UILANG_PER];
        int n = 0;
        for (int i = g_uilang_first; i < ui_lang_count() && n < UILANG_PER; i++, n++)
            r[n] = (UiRow){ i == ui_lang() ? ICO_CHECK : UI_ICON_NONE, ui_lang_name(i), "", 0 };
        char foot[160];
        snprintf(foot, sizeof foot, L("Back to General  \xB7  page %d of %d"), g_uilang_first / UILANG_PER + 1, (ui_lang_count() + UILANG_PER - 1) / UILANG_PER);
        ui_settings(s, L("Language"), L("Swipe for more."), r, n, foot, &st);
        break;
    }
    case SC_OPDS: {
        char host[200];
        opds_host(host, sizeof host);
        char *eh = enc(host), *eu = enc(g_opds_user);
        UiRow r[] = {
            { ICO_LIST,    L("Server"),   g_opds_url[0] ? eh : L("Not set"), 1 },
            { ICO_INFO,    L("Username"), g_opds_user[0] ? eu : L("None"), 1 },
            { ICO_LOCK,    L("Password"), g_opds_pass[0] ? L("Set") : L("None"), 1 },
            { ICO_REFRESH, L("Sync now"), "", 0 },
        };
        ui_settings(s, ui_label("Book sync"),
                    g_opds_status[0] ? g_opds_status : (g_opds_url[0] ? L("Waiting for Wi-Fi") : L("Add your OPDS catalogue address")),
                    r, 4, g_opds_url[0] ? L("Checks every hour on Wi-Fi. New books appear in your library.") : 0, &st);
        free(eh); free(eu);
        break;
    }
    case SC_WIFI: {
        UiNet n[WIFI_MAX];
        for (int i = 0; i < g_wn; i++) {
            n[i].name = g_nets[i].shown; n[i].rssi = g_nets[i].rssi;
            n[i].secured = g_nets[i].secured; n[i].connected = g_nets[i].connected;
            n[i].saved = g_nets[i].known;
        }
        wifi_state_line();
        ui_wifi(s, n, g_wn, !g_wifi_off, g_wstate, g_wifi_off ? L("Wi-Fi is off.") : L("No networks found."), &st);
        break;
    }
    case SC_PASS:
        ui_password_kb(s, g_kb_for == KB_COLLECTION ? L("Library") : g_kb_for == KB_WIFI ? L("Password for") : g_kb_for == KB_NOTE || g_kb_for == KB_SEARCH ? (g_cur_title ? g_cur_title : "") : L("Book sync"),
                    g_kb_for == KB_COLLECTION ? L("Collection") : g_kb_for == KB_NOTE ? L("Note") : g_kb_for == KB_SEARCH ? L("Search") :
                    g_kb_for == KB_URL ? L("Catalogue address") : g_kb_for == KB_USER ? L("Username") :
                    g_kb_for == KB_SECRET ? L("Password") : (g_pass_shown ? g_pass_shown : ""),
                    g_pass_buf, kb_preedit(), kb_cur(), g_pass_shift, g_pass_caps, g_pass_sym, g_pass_hint,
                    g_kb_for == KB_WIFI || g_kb_for == KB_SECRET ? g_kb_reveal : -1, kb_globe());
        if (g_kb_choosing) ui_kb_chooser(s, g_kb_lang);
        break;
    case SC_USB:
        ui_usb(s, L("You can copy books across now. Eject the Kobo on your computer, then tap Done or unplug the cable."));
        break;
    }
}

static int in_book(void) { return (g_screen == SC_READER || g_screen == SC_TOC) && g_layout_valid; }

static int active_tile(void) {
    switch (g_screen) {
    case SC_COLLECTIONS: case SC_VIEW: case SC_SUMMARY: case SC_DETAILS: case SC_HOME: return MENU_HOME;
    case SC_SETTINGS: return MENU_SETTINGS;
    case SC_WIFI: return MENU_WIFI;
    case SC_PASS: return g_kb_for == KB_WIFI ? MENU_WIFI : MENU_SETTINGS;
    case SC_OPDS: case SC_DEVICE: case SC_STATS: case SC_WAKES: case SC_AI: case SC_AIPICK: case SC_NOTEBOOKS: case SC_FIXLIB: case SC_GENERAL: case SC_ABOUT: case SC_TZ: case SC_UILANG: case SC_LICENSES: case SC_LICENSE: return MENU_SETTINGS;
    default: return 0;
    }
}

static int font_frac(void) {
    int n = ink_font_count();
    return n > 1 ? ink_font_current() * 1000 / (n - 1) : 0;
}

static void render(void) {
    ui_set_reader_rtl(g_screen == SC_READER && g_layout_valid && reader_rtl());
    if (g_base_dirty) {
        if (g_pre_ok && g_pre_page == g_page && g_screen == SC_READER) {
            uint32_t *t = g_base.px; g_base.px = g_pre.px; g_pre.px = t;
            if (g_trace) fprintf(stderr, "frame: drawn ahead\n");
        } else render_base();
        g_pre_ok = 0;
        g_base_dirty = 0;
    }
    if (g_overlay == OV_NONE && g_dialog == DLG_NONE) { g_src = g_base.px; return; }
    memcpy(g_s.px, g_base.px, (size_t)g_s.h * g_s.stride * 4);

    if (g_overlay == OV_LIBSEARCH) {
        ui_lib_search(&g_s, g_pass_buf, SORT_NAMES, SORT_COUNT, g_sort, g_pass_shift, g_pass_caps, g_pass_sym);
    } else if (g_overlay == OV_MENU) {
        ui_menu(&g_s, in_book() && g_cur_title ? g_cur_title : L("Menu"), active_tile(), in_book());
    } else if (g_overlay == OV_BRIGHT) {
        ui_light(&g_s, frontlight_get(), nl_current(), g_nl_auto);
    } else if (g_overlay == OV_FONT) {
        char v[100];
        snprintf(v, sizeof v, L("Size %d of %d"), ink_font_current() + 1, ink_font_count());
        ui_text_sheet(&g_s, v, font_frac(), ink_font_count(), g_tf_names[g_tf_i], SPACING_NAMES[g_spacing_i],
                      MARGIN_NAMES[g_margin_i], WEIGHT_NAMES[g_weight_i], g_justify_on ? L("On") : L("Off"), g_hyphen ? L("On") : L("Off"));
    }
    if (g_overlay == OV_CARD)
        ui_card(&g_s, g_card_title, g_card_body, g_card_mark >= 0 ? L("Remove") : L("Highlight"),
                g_card_mark >= 0 ? (g_marks[g_card_mark].note ? L("Edit note") : L("Add note")) : L("Add note"),
                L("*Learn"), g_card_mark >= 0 ? 0 : L("Select paragraph"));
    if (g_overlay == OV_GOTO && g_layout_valid) {
        int ch = layout_chapter_of_page(&g_L, g_goto_page);
        int nm = g_L.nchapters > 80 ? 0 : g_L.nchapters;   /* a tick forest helps nobody */
        int marks[80];
        for (int i = 0; i < nm; i++) {
            int pg = layout_page_of_line(&g_L, g_L.chapters[i].line);
            marks[i] = g_pages > 1 ? (int)((long long)pg * 1000 / (g_pages - 1)) : 0;
        }
        char eta[160]="";
        long secs, pages;
        stats_sum(30,&secs,&pages);
        if (pages>0 && secs>0) {
            int end=ch>=0 && ch+1<g_L.nchapters ? layout_page_of_line(&g_L,g_L.chapters[ch+1].line) : g_pages;
            long long minutes=(((long long)end-g_goto_page)*secs/pages+59)/60;
            snprintf(eta,sizeof eta,ch<0 ? L("%lld min left in book") : L("%lld min left in chapter"),minutes);
        }
        ui_goto(&g_s,ch>=0 ? g_L.chapters[ch].title : "",g_goto_page,g_pages,marks,nm,g_back_page,
                bookmark(g_goto_page)>=0,eta,doc_fixed(g_cur),g_zoom,g_manga);
    }
    if (g_dialog == DLG_RECAP)
        ui_dialog(&g_s, L("Catch me up"), g_dlg_body, L("Not now"), L("*Send"));
    else if (g_dialog == DLG_SEND_TR || g_dialog == DLG_SEND_LANG)
        ui_dialog(&g_s, L("Translate pages"), AI_SEND_NOTICE, L("Not now"), L("*Send"));
    else if (g_dialog == DLG_RESET1)
        ui_dialog(&g_s, L("Factory reset?"), L("This erases all your books, notes and settings, and reinstalls the system from recovery."), L("Cancel"), L("Continue"));
    else if (g_dialog == DLG_RESET2)
        ui_dialog(&g_s, L("Erase everything?"), L("This can't be undone. Copy anything you want to keep first. It takes a few minutes, then the Kobo powers off."), L("Cancel"), L("Erase"));
    else if (g_dialog == DLG_CACHE)
        ui_dialog(&g_s,L("Clear cache?"),L("Removes extracted pages, covers, recaps and translations. Translating again costs money. Books, notes and positions stay."),L("Cancel"),L("Clear"));
    else if (g_dialog == DLG_DELETE)
        ui_dialog(&g_s, L("Delete this book?"), g_dlg_body, L("Cancel"), L("Delete"));
    else if (g_dialog == DLG_SEND_DIGEST)
        ui_dialog(&g_s, L("Highlights digest"), AI_SEND_NOTICE, L("Not now"), L("*Send"));
    else if (g_dialog == DLG_CATCHUP)
        ui_dialog(&g_s, L("Welcome back"), L("It's been a few days. Want a quick recap of the story so far, with no spoilers?"), L("Not now"), L("*Catch me up"));
    else if (g_dialog == DLG_KEY_REMOVE)
        ui_dialog(&g_s, g_key_rm == AI_OPENAI ? L("Remove OpenAI key?") : L("Remove Claude key?"), L("ink forgets this key. It stays valid on your account until you revoke it there."), L("Cancel"), L("Remove"));
    else if (g_dialog == DLG_CLEAR_STATS)
        ui_dialog(&g_s, L("Clear reading stats?"), L("This deletes your reading time and pages for every day. Your books and places are kept."), L("Cancel"), L("Clear"));
    else if (g_dialog == DLG_POWER)
        ui_dialog(&g_s, L("Restart or power off?"), L("Your place in the book is saved. Tap outside this box to cancel."), L("Restart"), L("Power off"));
    else if (g_dialog == DLG_USB)
        ui_dialog(&g_s, L("Connect to computer?"), L("Your books can't be read here while the Kobo is connected."), L("Not now"), L("Connect"));
    else if (g_dialog == DLG_INFO)
        ui_dialog(&g_s, g_dlg_title, g_dlg_body, "", L("OK"));
    else if (g_dialog == DLG_NET)
        ui_dialog(&g_s, g_dlg_title, g_dlg_body, L("Forget"), g_dlg_net_connected ? L("Disconnect") : L("Connect"));
}

/* ---------- power ---------- */

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static long long g_last_input = 0;
static long long g_ignore_power_until = 0;
static int g_fd_power = -1, g_fd_cover = -1;
#define COVER_CODE_(c) ((c) == 35 || (c) == 59)

static void wifi_up_bg(void) {
    if (g_wifi_off) return;       /* off means off, across sleep and restarts */
    run_bg("exec " BIN_TMP "/wifi-up.sh >>/tmp/ink-wifi.log 2>&1");
}

static void shutdown_common(void) {
    opds_stop();
    save_position();
    stats_save();
    frontlight_persist();
    sync();
}

/* Power history on the root filesystem: it must survive a restart, and /tmp doesn't. */
#define PLOG "/ink-power.log"
__attribute__((format(printf, 1, 2))) static void plog(const char *fmt, ...) {
    struct stat st;
    if (stat(PLOG, &st) == 0 && st.st_size > 256 * 1024) rename(PLOG, PLOG ".old");
    FILE *f = fopen(PLOG, "a");
    if (!f) return;
    char when[32], load[64] = "";
    time_t t = time(0); struct tm tmv; localtime_r(&t, &tmv);
    strftime(when, sizeof when, "%m-%d %H:%M:%S", &tmv);
    read_str_file("/proc/loadavg", load, sizeof load);
    fprintf(f, "%s bat=%d%% load=%s | ", when, read_int_file(BAT_DIR "capacity", -1), load);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
    sync();
}

static const char *wake_irq(void) {
    static char b[32];
    read_str_file("/sys/power/pm_wakeup_irq", b, sizeof b);
    return b[0] ? b : "?";
}

/* During sleep: 1 if the power key or opening the cover means someone is back. */
static int sleep_events(struct pollfd *pf) {
    int back = 0;
    for (int k = 0; k < 2; k++) {
        if (!(pf[k].revents & POLLIN)) continue;
        struct input_event e[16];
        ssize_t n = read(pf[k].fd, e, sizeof e);
        for (int i = 0; n > 0 && i < n / (ssize_t)sizeof e[0]; i++) {
            if (e[i].type != EV_KEY) continue;
            if (k == 0 && e[i].code == KEY_POWER && e[i].value == 1) back = 1;
            if (k == 1 && COVER_CODE_(e[i].code) && e[i].value == 0) back = 1;
        }
    }
    return back;
}

/* The cover's real position, from the Hall sensor's pin: "gpio-426 (|Hall) in hi IRQ".
 * Don't use EVIOCGKEY or events for this: the input core releases held keys on suspend,
 * so across a sleep the key state reads "open" and opening sends no event at all.
 * Low is closed (active low). */
static int cover_closed(void) {
    FILE *f = fopen("/sys/kernel/debug/gpio", "r");
    if (!f) return 0;
    char line[160];
    int closed = 0;
    while (fgets(line, sizeof line, f))
        if (strstr(line, "|Hall")) { closed = strstr(line, " lo") != 0; break; }
    fclose(f);
    return closed;
}

/* The book for the sleep screen: the open one, or whichever was read last. */
static const char *sleep_book(void) {
    if (g_cur[0]) return g_cur;
    const char *best = 0;
    time_t when = 0;
    for (int i = 0; i < g_nbooks; i++)
        if (g_books[i].last > when) { when = g_books[i].last; best = g_books[i].base; }
    return best;
}

/* A screen-sized cover. It is kept for one book at a time, because it is big. */
static unsigned char *sleep_cover(int *ow, int *oh) {
    const char *base = sleep_book();
    if (!base) return 0;
    char file[900]; struct stat sb;
    snprintf(file,sizeof file,"/mnt/onboard/%s",base);
    unsigned int h0 = fnv1a(base);
    if (!stat(file,&sb)) h0 ^= (unsigned)sb.st_size ^ (unsigned)sb.st_mtime;
    char raw[320], dim[320];
    snprintf(raw, sizeof raw, "%s/sleepcover.raw", g_home);
    snprintf(dim, sizeof dim, "%s/sleepcover.dim", g_home);
    unsigned int was = 0;
    int w = 0, h = 0;
    unsigned char *rgb = 0;
    FILE *d = fopen(dim, "r");
    if (d) {
        if (fscanf(d, "%x %d %d", &was, &w, &h) != 3) was = 0;
        fclose(d);
    }
    if (was == h0 && w > 0 && h > 0 && w <= UI_W && h <= UI_H) {
        size_t need = (size_t)w * h * 3;
        FILE *r = fopen(raw, "rb");
        if (r) {
            rgb = malloc(need);
            if (rgb && fread(rgb, 1, need, r) != need) { free(rgb); rgb = 0; }
            fclose(r);
        }
        if (rgb) { *ow = w; *oh = h; return rgb; }
    }
    char epub[900], tmpimg[64], err[160] = "";
    snprintf(epub, sizeof epub, "/mnt/onboard/%s", base);
    if (doc_fixed(base)) return doc_render(BIN_TMP "/ink-pages",epub,0,UI_W,UI_H-130,ow,oh);
    if (doc_format(base)>DOC_KEPUB) return NULL;
    snprintf(tmpimg, sizeof tmpimg, "/tmp/ink-sleep-%08x.img", h0);
    int rc = COVER_NONE;
    pid_t pid = fork();
    if (pid == 0) {
        alarm(20);
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) dup2(dn, 1);
        execl(g_self, "ink", "cover", epub, tmpimg, "/tmp/ink-sleep.d", (char *)0);
        _exit(COVER_NONE);
    }
    if (pid > 0) {
        int st = 0;
        waitpid(pid, &st, 0);
        if (WIFEXITED(st)) rc = WEXITSTATUS(st);
    }
    w = h = 0;
    if (cover_too_small(tmpimg)) rc = COVER_NONE;
    if (rc == COVER_DECLARED) rgb = img_load_fit(tmpimg, UI_W, UI_H - 130, &w, &h);
    else if (rc == COVER_GUESS) rgb = img_load_scaled(tmpimg, UI_W, UI_H - 130, &w, &h, err, sizeof err);
    remove(tmpimg);
    if (rgb) {
        FILE *wr = fopen(raw, "wb");
        if (wr) { fwrite(rgb, 1, (size_t)w * h * 3, wr); fclose(wr); }
        FILE *wd = fopen(dim, "w");
        if (wd) { fprintf(wd, "%x %d %d\n", h0, w, h); fclose(wd); }
        *ow = w; *oh = h;
        return rgb;
    }
    return cover_get(base, ow, oh);       /* the small one, as a fallback */
}

static void do_sleep(void) {
    fprintf(stderr, "power: sleep\n");
    opds_stop();
    save_position();
    stats_save();
    g_stat_last = 0;
    frontlight_persist();
    int w = 0, h = 0;
    unsigned char *rgb=img_load_fit(INK_PUB "/sleep.jpg",UI_W,UI_H-130,&w,&h);
    if (!rgb) rgb=img_load_fit(INK_PUB "/sleep.png",UI_W,UI_H-130,&w,&h);
    if (!rgb) rgb=sleep_cover(&w,&h);
    ui_sleep(&g_s, rgb, w, h);
    free(rgb);
    present(MODE_SCREEN);
    sleep(1);                       /* let the panel finish before power goes */

    int fl = frontlight_get();
    frontlight_set(0);
    system(BIN_TMP "/wifi-down.sh >>/tmp/ink-wifi.log 2>&1");

    /* Same order Nickel and KOReader use on MTK */
    write_str_file("/sys/power/state-extended", "1");
    sleep(2);
    sync();
    /* The e-ink controller refuses to suspend while its power-down timer runs
     * ("hwtcon_fb_suspend xon off timer pending"), which it does for some seconds
     * after a refresh. A refused attempt costs nothing, so keep trying; the power
     * button cancels. On success the write blocks until the device wakes. */
    /* Stay here until a person is actually back. Anything else that wakes the hardware
     * gets no light, no Wi-Fi and no redraw, just another suspend. */
    int ok = 0, refused = 0, cancel = 0, wakes = 0;
    plog("sleep start");
    while (!cancel) {
        time_t t0 = time(0);
        int was_closed = cover_closed();
        ok = write_str_file("/sys/power/state", "mem");
        if (!ok) {
            /* the panel's power-down timer, usually: keep trying, more slowly if it persists */
            if (++refused == 12 || refused % 60 == 0) plog("suspend refused %d times", refused);
            long long until = now_ms() + (refused < 12 ? 3000 : 30000);
            while (!cancel && now_ms() < until) {
                struct pollfd pf[2] = { { g_fd_power, POLLIN, 0 }, { g_fd_cover, POLLIN, 0 } };
                int left = (int)(until - now_ms());
                /* bounded: an opening cover sends no event, so look at the pin as well */
                int r = poll(pf, 2, left > 500 ? 500 : (left > 0 ? left : 0));
                if (r > 0) cancel = sleep_events(pf);
                if (was_closed && !cover_closed()) cancel = 1;
            }
            continue;
        }
        wakes++;
        int closed = cover_closed();
        plog("woke after %lds, wakeup #%d, irq=%s, cover %s -> %s", (long)(time(0) - t0), wakes, wake_irq(),
             was_closed ? "closed" : "open", closed ? "closed" : "open");
        refused = 0;
        if (was_closed && !closed) break;       /* someone opened it */
        /* Did someone do this? The power key's event arrives just after resume, so give it a
         * moment; touch works now too. The cover being shut outranks all of it. */
        long long until = now_ms() + (closed ? 1000 : 5000);
        while (!cancel && now_ms() < until) {
            struct pollfd pf[3] = { { g_fd_power, POLLIN, 0 }, { g_fd_cover, POLLIN, 0 }, { g_touch_fd, POLLIN, 0 } };
            int left = (int)(until - now_ms());
            if (poll(pf, 3, left > 0 ? left : 0) <= 0) continue;
            if (sleep_events(pf)) cancel = 1;
            if (pf[2].revents & POLLIN) cancel = !cover_closed();
            if (pf[2].revents & POLLIN) input_discard(g_touch_fd);
        }
    }
    plog("awake: wakes=%d refused=%d", wakes, refused);
    write_str_file("/sys/power/state-extended", "0");
    fprintf(stderr, "power: awake (wakes=%d)\n", wakes);

    frontlight_set(fl);
    wifi_up_bg();
    input_discard(g_touch_fd);
    long long now = now_ms();
    g_ignore_power_until = now + 2000;
    g_last_input = now;
    g_overlay = OV_NONE; g_dialog = DLG_NONE;
    invalidate(MODE_SCREEN);
}

/* /mnt/onboard must be read-only before the power goes. The boot script checks that partition
 * at every start, and a failed check leads to its factory-reset screen. reboot(2) doesn't
 * unmount anything, so without this every restart risks exactly that. 1 if it's safe. */
static int storage_quiesce(void) {
    system("pkill -f boot-trace >/dev/null 2>&1");
    sync();
    for (int i = 0; i < 5; i++) {
        if (system("mount -o remount,ro /mnt/onboard >/dev/null 2>&1") == 0) {
            /* a test aid: with /ink-fsck-on present, record the state the next boot will find,
             * here, because that boot's dosfsck -a would silently repair it */
            if (access("/ink-fsck-on", F_OK) == 0) {
                system("{ date; dosfsck -n /dev/mmcblk0p12; echo \"dosfsck rc=$?\"; } >> /ink-fsck.log 2>&1; sync");
            }
            return 1;
        }
        fprintf(stderr, "power: storage busy, attempt %d\n", i + 1);
        sync();
        sleep(1);
    }
    return 0;
}

static void do_reboot_or_off(int off) {
    shutdown_common();
    /* E-ink keeps its last picture with the power off, so that picture is worth having. */
    int w = 0, h = 0;
    unsigned char *art=off ? img_load_fit(INK_PUB "/off.jpg",UI_W,UI_H,&w,&h) : NULL;
    if (off && !art) art=img_load_fit(INK_PUB "/off.png",UI_W,UI_H,&w,&h);
    if (off && !art) art=img_load_mem(OFF_ART,(int)sizeof OFF_ART,&w,&h);
    if (art) {
        surf_clear(&g_s, COL_PAPER);
        blit_rgb(&g_s, (UI_W - w) / 2, (UI_H - h) / 2, art, w, h);
        free(art);
    } else ui_message(&g_s, off ? ICO_POWER : ICO_ROTATE, off ? L("Powering off") : L("Restarting"), "");
    present(MODE_SCREEN);
    if (!storage_quiesce()) {
        /* never force it: a person restarting can wait, a corrupted partition can't be undone */
        plog("restart refused: storage still busy");
        dlg_info(L("Couldn't restart yet"), L("Something is still writing to storage. Wait a moment and try again."));
        invalidate(MODE_SCREEN);
        return;
    }
    if (system("mount -o remount,ro / >/dev/null 2>&1")!=0) {
        system("mount -o remount,rw /mnt/onboard >/dev/null 2>&1");
        dlg_info(L("Shutdown cancelled"),L("The system is still writing. Please try again."));
        invalidate(MODE_SCREEN); return;
    }
    sync();
    sleep(1);
    /* Directly, not through /sbin/reboot: that only signals init, and when rcS started us
     * init is still waiting for rcS to finish, which it can't while we're alive. */
    reboot(off ? RB_POWER_OFF : RB_AUTOBOOT);
    fprintf(stderr, "power: reboot syscall failed: %s\n", strerror(errno));
    system("mount -o remount,rw / >/dev/null 2>&1; mount -o remount,rw /mnt/onboard >/dev/null 2>&1");
    g_screen = SC_HOME;
    invalidate(MODE_SCREEN);
}

/* ---------- USB storage ---------- */

static void usb_start(void) {
    opds_stop();
    save_position();
    frontlight_persist();
    sync();
    int rc = system(BIN_TMP "/ink-usb.sh add >>/tmp/ink.usb.log 2>&1");
    fprintf(stderr, "usb: add rc=%d\n", rc);
    g_overlay = OV_NONE; g_dialog = DLG_NONE;
    g_screen = SC_USB;
    invalidate(MODE_SCREEN);
}

static void usb_stop(void) {
    show_message(ICO_USB, L("Updating library"), "");
    int rc = system(BIN_TMP "/ink-usb.sh remove >>/tmp/ink.usb.log 2>&1");
    fprintf(stderr, "usb: remove rc=%d\n", rc);
    library_scan();
    covers_start();
    /* USB may have replaced or removed the open file. Reopen it before using any offsets. */
    tr_book_closed();
    if (g_layout_valid) { layout_free(&g_L); g_layout_valid=0; }
    free(g_text); g_text=NULL; g_cur[0]=0; imgs_clear();
    input_discard(g_touch_fd);
    g_grid_page = 0;
    g_screen = SC_HOME;
    invalidate(MODE_SCREEN);
    if (ai_keys_absorb()) dlg_info(L("API key saved"), L("It's now stored in the Kobo's system, and the file is gone from storage."));
}

static void key_row(int provider) {
    g_key_rm = provider;
    if (ai_has_key(provider, INK_KEYS)) { g_dialog = DLG_KEY_REMOVE; repaint(MODE_UI); }
    else dlg_info(L("API keys"), L("Connect over USB and put each key, on one line, in ink/anthropic-key.txt or ink/openai-key.txt. ink stores it and deletes the file."));
}

/* ---------- input handling ---------- */

static void dlg_info(const char *t, const char *b) {
    snprintf(g_dlg_title, sizeof g_dlg_title, "%s", t);
    snprintf(g_dlg_body, sizeof g_dlg_body, "%s", b);
    g_dialog = DLG_INFO;
    repaint(MODE_UI);
}

static void book_opened(void) {
    marks_load();
    tr_book_closed();
    g_tr_show = 1;
    g_tr_anchor = -1;
    g_sel = 0;
    tr_reset_book();
    tr_sync_to_page();
}

static void page_to(int p) {
    g_hit_len = 0;
    stats_turn();
    g_tr_anchor = -1;
    g_tr_moved = now_ms();
    if (tr_active() && tr_load_current()) {
        /* turn within the translated text, which has its own pages */
        int dir = p > g_page ? 1 : p < g_page ? -1 : 0;
        if (!dir) dir = p >= g_pages ? 1 : -1;
        int np = layout_page_count(&g_trL), want = g_tr_page + dir;
        if (want >= 0 && want < np) g_tr_page = want;
        else if (want < 0 && g_trL_chunk > 0) tr_extend_back(TR_PAGE_LAST);
        else if (want >= np && g_trL_last + 1 < g_tr_nchunks) { g_tr_cur = g_trL_last + 1; g_tr_page = TR_PAGE_FIRST; }
        else return;
        if (want >= 0 && want < np) g_tr_cur = tr_window_chunk(layout_offset_of_page(&g_trL, g_tr_page));
        if (tr_in_window(g_tr_cur) && g_tr_page < TR_PAGE_FIRST) {
            tr_update_book_page();
            if (g_trace)
                fprintf(stderr, "trpage: w=%d-%d cur=%d page=%d/%d off=%d\n", g_trL_chunk, g_trL_last, g_tr_cur, g_tr_page,
                        layout_page_count(&g_trL), layout_offset_of_page(&g_trL, g_tr_page));
        } else g_page = layout_page_for_offset(&g_L, g_tr_chunks[g_tr_cur]);
        save_position();
        if (g_back_page >= 0 && ++g_back_turns >= 5) g_back_page = -1;
        invalidate(MODE_PAGE);
        return;
    }
    if (p < 0 || p >= g_pages || p == g_page) return;
    g_pan_x=g_pan_y=0;
    g_pre_dir = p > g_page ? 1 : -1;
    /* colour art ghosts badly: flash on the way on to or off a page with an image */
    int art = layout_page_has_image(&g_L, g_page) || layout_page_has_image(&g_L, p);
    g_page = p;
    /* Still fetching: translation follows the book. Left behind, the passage would pull them
     * back to where they were when it arrived. */
    if (tr_active()) tr_sync_to_page();
    save_position();
    if (g_back_page >= 0 && ++g_back_turns >= 5) g_back_page = -1;  /* moved on from there */
    g_pre_keep = 1; invalidate(art ? MODE_SCREEN : MODE_PAGE); g_pre_keep = 0;
}

/* A jump, as opposed to a page turn: remember where we came from. */
static void jump_to(int p) {
    if (p < 0) p = 0;
    if (p >= g_pages) p = g_pages - 1;
    if (p == g_page) return;
    if (g_back_page < 0 || g_back_turns > 0) g_back_page = g_page;
    g_back_turns = 0;
    g_page = p;
    g_zoom_image=-1; g_pan_x=g_pan_y=0;
    if (!doc_fixed(g_cur)) g_zoom=0;
    g_goto_page = p;
    g_tr_anchor = -1;
    tr_sync_to_page();
    save_position();
    invalidate(MODE_SCREEN);
}

static void open_goto(void) {
    g_goto_page = g_page;
    g_overlay = OV_GOTO;
    repaint(MODE_UI);
}

static void open_toc(void) {
    int cur = layout_chapter_of_page(&g_L, g_page), per = UI_TOC_PER;
    g_toc_first = cur > 0 ? cur / per * per : 0;
    g_toc_tab = 0;
    g_overlay = OV_NONE;
    g_screen = SC_TOC;
    invalidate(MODE_SCREEN);
}

/* Straight to a book's notes and bookmarks. If it won't open, open_book has said so. */
static void open_book_notes(int i) {
    open_book(i);
    if (g_screen != SC_READER) return;
    g_dialog = DLG_NONE; g_toc_first = 0; g_toc_tab = 1;
    g_screen = SC_TOC;
    invalidate(MODE_SCREEN);
}

static int goto_chapter_page(int dir) {
    if (g_L.nchapters < 2) {               /* no chapters: a sensible stride instead */
        int stride = g_pages / 20 ? g_pages / 20 : 1;
        return g_page + dir * stride;
    }
    int cur = layout_chapter_of_page(&g_L, g_page);
    if (dir > 0) {
        for (int i = cur + 1; i < g_L.nchapters; i++) {
            int pg = layout_page_of_line(&g_L, g_L.chapters[i].line);
            if (pg > g_page) return pg;
        }
        return g_page;
    }
    /* back: the start of this chapter first, then the one before */
    for (int i = cur; i >= 0; i--) {
        int pg = layout_page_of_line(&g_L, g_L.chapters[i].line);
        if (pg < g_page) return pg;
    }
    return 0;
}

static void wifi_connect_flow(const char *raw, const char *shown, const char *psk) {
    char t[160];
    snprintf(t, sizeof t, "%s", shown);
    show_message(ICO_WIFI, L("Connecting"), t);
    int ok = wifi_join(raw, psk);
    wifi_scan();
    input_discard(g_touch_fd);
    g_screen = SC_WIFI;
    if (!ok) {
        if (psk && *psk) dlg_info(L("Couldn't connect"), L("Check the password and try again."));
        else dlg_info(L("Couldn't connect"), L("The network didn't respond."));
    }
    invalidate(MODE_SCREEN);
}

static void dlg_info(const char *t, const char *b);
static void on_tap_settings(int sy) {
    switch (ui_list_hit(sy, UI_ROW_H, SETTINGS_N)) {
    case ROW_WIFI:    go_wifi(); break;
    case ROW_SYNC:    g_screen = SC_OPDS; invalidate(MODE_SCREEN); break;
    case ROW_LIGHT:   g_overlay = OV_BRIGHT; repaint(MODE_UI); break;
    case ROW_TEXT:    g_overlay = OV_FONT; repaint(MODE_UI); break;
    case ROW_USB:     g_dialog = DLG_USB; repaint(MODE_UI); break;
    case ROW_STATS:   g_screen = SC_STATS; invalidate(MODE_SCREEN); break;
    case ROW_GENERAL: g_screen = SC_GENERAL; invalidate(MODE_SCREEN); break;
    case ROW_DEVICE:  g_screen = SC_DEVICE; invalidate(MODE_SCREEN); break;
    case ROW_NOTES:   notebooks_open(); break;
    case ROW_AI: g_screen = SC_AI; invalidate(MODE_SCREEN); break;
    case ROW_POWER:   g_dialog = DLG_POWER; repaint(MODE_UI); break;
    default: break;
    }
}

static void dlg_info(const char *t, const char *b);
static void kb_open(int target, const char *initial) {
    g_kb_for = target;
    snprintf(g_pass_buf, sizeof g_pass_buf, "%s", initial);
    g_pass_shift = g_pass_caps = 0;
    g_pass_sym = target == KB_URL ? 1 : 0;
    g_kb_reveal = 0;
    g_kb_choosing = 0;
    kb_reset();
    ui_kb_cand_rewind();
    g_pass_hint = target == KB_URL ? L("For example https://books.example.com/opds") : "";
    g_screen = SC_PASS;
    invalidate(MODE_SCREEN);
}

static void on_tap_general(int sy) {
    switch (ui_list_hit(sy, UI_ROW_H, GEN_ROWS)) {
    case GEN_TZ:
        g_tz_first = g_tz >= 0 ? g_tz / UI_TZ_PER * UI_TZ_PER : 0;
        g_screen = SC_TZ;
        invalidate(MODE_SCREEN);
        break;
    case GEN_SLEEP: g_sleep_i = (g_sleep_i + 1) % SLEEP_N; general_save(); invalidate(MODE_UI); break;
    case GEN_TAP:
        g_tap_mode_i = (g_tap_mode_i + 1) % 3;
        ui_set_tap_mode(g_tap_mode_i);
        general_save();
        invalidate(MODE_UI);
        break;
    case GEN_NIGHT:
        g_night = !g_night;
        ink_set_image_invert(g_night);
        imgs_clear();
        general_save();
        invalidate(MODE_SCREEN);
        break;
    case GEN_COLOR: {
        ui_set_colorful(!ui_colorful());
        char p[320];
        snprintf(p, sizeof p, "%s/colorful", g_home);
        if (ui_colorful()) { FILE *f = fopen(p, "w"); if (f) fclose(f); }
        else remove(p);
        invalidate(MODE_UI);
        break;
    }
    case GEN_RESUME: g_resume=!g_resume; options(1); invalidate(MODE_UI); break;
    case GEN_LANGUAGE:
        g_uilang_first = ui_lang() / UILANG_PER * UILANG_PER;
        g_screen = SC_UILANG;
        invalidate(MODE_SCREEN);
        break;
    case GEN_DELETE: dlg_info(L("Delete a book"), L("Hold a book in the library, then choose Delete book.")); break;
    case GEN_RESET: g_dialog = DLG_RESET1; repaint(MODE_UI); break;
    case GEN_ABOUT: cache_usage(0); g_screen = SC_ABOUT; invalidate(MODE_SCREEN); break;
    default: break;
    }
}

static void on_tap_opds(int sy) {
    switch (ui_list_hit(sy, UI_ROW_H, 4)) {
    case 0: kb_open(KB_URL, g_opds_url[0] ? g_opds_url : "https://"); break;
    case 1: kb_open(KB_USER, g_opds_user); break;
    case 2: kb_open(KB_SECRET, ""); break;
    case 3:
        if (!g_opds_url[0]) { dlg_info(L("No server yet"), L("Add your OPDS catalogue address first.")); break; }
        if (!g_opds_pid) { opds_start(); snprintf(g_opds_status, sizeof g_opds_status, L("Checking server")); }
        invalidate(MODE_UI);
        break;
    default: break;
    }
}

static void kb_lang_save(void) {
    char p[320];
    snprintf(p, sizeof p, "%s/keyboard", g_home);
    FILE *f = fopen(p, "w");
    if (f) { fprintf(f, "%d\n", g_kb_lang); fclose(f); }
}

static void on_tap_keyboard(int sx, int sy) {
    if ((g_kb_for == KB_WIFI || g_kb_for == KB_SECRET) && ui_password_eye_hit(sx, sy)) {
        g_kb_reveal = !g_kb_reveal;
        invalidate(MODE_UI);
        return;
    }
    if (g_kb_choosing) {
        int c = ui_kb_chooser_hit(sx, sy);
        g_kb_choosing = 0;
        if (c >= 0) {
            kb_commit(g_pass_buf, sizeof g_pass_buf);
            kb_reset();
            ui_kb_cand_rewind();
            g_kb_lang = c;
            g_pass_sym = 0; g_pass_shift = 0; g_pass_caps = 0;
            kb_lang_save();
        }
        invalidate(MODE_UI);
        return;
    }
    const char *ktext = 0;
    int kb = kb_cur(), k = ui_kb_hit(sx, sy, kb, g_pass_shift || g_pass_caps, g_pass_sym, kb_globe(), &ktext);
    if (!k) return;
    if (k == KB_RET_GLOBE) { g_kb_choosing = 1; invalidate(MODE_UI); return; }
    if (k == KB_RET_CAND_NEXT) { invalidate(MODE_UI); return; }
    /* what's still composing goes in with Done, and is dropped with Cancel */
    if (k == KB_RET_ENTER) { kb_commit(g_pass_buf, sizeof g_pass_buf); kb_reset(); }
    if (k == KB_RET_CANCEL) kb_reset();
    size_t bl = strlen(g_pass_buf);
    if (g_kb_for==KB_COLLECTION && (k==KB_RET_CANCEL || k==KB_RET_ENTER)) {
        Book *b=&g_books[g_detail];
        if (k==KB_RET_ENTER) {
            if (bl>=sizeof b->collection) { g_pass_hint=L("Choose a shorter name."); invalidate(MODE_UI); return; }
            memcpy(b->collection,g_pass_buf,bl+1);
            shelf_save(b);
        }
        g_screen=SC_DETAILS;
        invalidate(MODE_SCREEN); return;
    }
    if (g_kb_for == KB_LIBQ && (k == KB_RET_CANCEL || k == KB_RET_ENTER)) {
        /* Done keeps the filter, Cancel clears it. Either way the library is what's left. */
        if (k == KB_RET_CANCEL) g_lib_q[0] = 0;
        memset(g_pass_buf, 0, sizeof g_pass_buf);
        books_filter();
        g_grid_page = 0;
        g_overlay = OV_NONE;
        invalidate(MODE_SCREEN);
        return;
    }
    if (k == KB_RET_CANCEL) {
        g_screen = g_kb_for == KB_WIFI ? SC_WIFI : g_kb_for == KB_NOTE || g_kb_for == KB_SEARCH ? SC_READER : SC_OPDS;
        g_sel = 0;
        memset(g_pass_buf, 0, sizeof g_pass_buf);
        invalidate(MODE_SCREEN);
        return;
    }
    if (k == KB_RET_ENTER && g_kb_for == KB_NOTE) {
        if (g_card_mark >= 0 && g_card_mark < g_nmarks) {
            Mark *m = &g_marks[g_card_mark];
            free(m->note);
            m->note = g_pass_buf[0] ? xstrdup(g_pass_buf) : 0;
            m->type = m->note ? MARK_NOTE : MARK_HIGHLIGHT;
            marks_save();
        } else if (g_pass_buf[0]) {
            mark_add(MARK_NOTE, g_sel_a, g_sel_b - g_sel_a, g_pass_buf);
        }
        g_sel = 0;
        memset(g_pass_buf, 0, sizeof g_pass_buf);
        g_screen = SC_READER;
        invalidate(MODE_SCREEN);
        return;
    }
    if (k == KB_RET_ENTER && g_kb_for == KB_SEARCH) {
        snprintf(g_found_q, sizeof g_found_q, "%s", g_pass_buf);
        memset(g_pass_buf, 0, sizeof g_pass_buf);
        g_nfound = g_layout_valid ? ink_find(g_L.text, g_L.text_len, g_found_q, g_found, FOUND_MAX) : 0;
        g_found_first = 0;
        snprintf(g_found_sub, sizeof g_found_sub, g_nfound == FOUND_MAX ? L("The first %d matches") : g_nfound == 1 ? L("%d match") : L("%d matches"), g_nfound);
        fprintf(stderr, "search: %d found\n", g_nfound);
        g_screen = g_found_q[0] ? SC_SEARCH : SC_READER;
        invalidate(MODE_SCREEN);
        return;
    }
    if (k == KB_RET_ENTER && g_kb_for != KB_WIFI) {
        if (g_kb_for == KB_URL) {
            if (bl && strncasecmp(g_pass_buf, "http://", 7) && strncasecmp(g_pass_buf, "https://", 8)) {
                g_pass_hint = L("The address starts with http:// or https://");
                invalidate(MODE_UI);
                return;
            }
            if (!strcasecmp(g_pass_buf, "http://") || !strcasecmp(g_pass_buf, "https://")) g_pass_buf[0] = 0;
            snprintf(g_opds_url, sizeof g_opds_url, "%s", g_pass_buf);
        } else if (g_kb_for == KB_USER) {
            snprintf(g_opds_user, sizeof g_opds_user, "%s", g_pass_buf);
        } else {
            snprintf(g_opds_pass, sizeof g_opds_pass, "%s", g_pass_buf);
        }
        memset(g_pass_buf, 0, sizeof g_pass_buf);
        opds_conf_save();
        g_opds_status[0] = 0;
        opds_stop();                  /* settings changed: next tick runs with them */
        g_screen = SC_OPDS;
        invalidate(MODE_SCREEN);
        if (!strncasecmp(g_opds_url, "http://", 7) && (g_opds_user[0] || g_opds_pass[0]))
            dlg_info(L("Not encrypted"), L("This address uses http, so anyone on your network can read your username and password. Use https if your server has it."));
        return;
    }
    if (k == KB_RET_ENTER) {
        if (bl < 8 || bl > 63) { g_pass_hint = L("A Wi-Fi password has 8 to 63 characters."); invalidate(MODE_UI); return; }
        char shown[160];
        snprintf(shown, sizeof shown, "%s", g_pass_shown ? g_pass_shown : "");
        wifi_connect_flow(g_pass_ssid, shown, g_pass_buf);
        memset(g_pass_buf, 0, sizeof g_pass_buf);
        return;
    }
    if (k == KB_RET_SHIFT) {
        if (g_pass_caps) { g_pass_caps = 0; g_pass_shift = 0; }
        else if (g_pass_shift) { g_pass_shift = 0; g_pass_caps = 1; }
        else g_pass_shift = 1;
    } else if (k == KB_RET_LAYER) { g_pass_sym = g_pass_sym == 0 ? 1 : g_pass_sym == 1 ? 2 : 0; g_pass_shift = 0; g_pass_caps = 0; }
    else if (k == KB_RET_ACCENT) { g_pass_sym = kb_next_accent(kb, g_pass_sym); }
    else if (k == KB_RET_BACK) { kb_backspace(g_pass_buf); ui_kb_cand_rewind(); }
    else if (k == KB_RET_SPACE) { kb_space(kb, g_pass_buf, sizeof g_pass_buf); ui_kb_cand_rewind(); }
    else if (k <= KB_RET_CAND) { kb_pick(KB_RET_CAND - k, g_pass_buf, sizeof g_pass_buf); ui_kb_cand_rewind(); }
    else if (k == KB_RET_KEY) {
        kb_type(kb, ktext, g_pass_buf, sizeof g_pass_buf);
        ui_kb_cand_rewind();
        if (g_pass_shift) g_pass_shift = 0;
    }
    g_pass_hint = "";
    if (g_kb_for == KB_LIBQ) {          /* the covers follow every key */
        snprintf(g_lib_q, sizeof g_lib_q, "%s", g_pass_buf);
        books_filter();
        g_grid_page = 0;
    }
    /* Only the changed rectangle refreshes, without flashing. */
    invalidate(MODE_UI);
}

static void wifi_toggle(void) {
    g_wifi_off = !g_wifi_off;
    wifi_off_save();
    fprintf(stderr, "wifi: %s\n", g_wifi_off ? "off" : "on");
    if (g_wifi_off) {
        show_message(ICO_WIFI, L("Turning Wi-Fi off"), "");
        opds_stop();
        system(BIN_TMP "/wifi-down.sh >>/tmp/ink-wifi.log 2>&1");
        for (int i = 0; i < g_wn; i++) free(g_nets[i].shown);
        g_wn = 0;
        g_screen = SC_WIFI;
        input_discard(g_touch_fd);
        invalidate(MODE_SCREEN);
    } else {
        show_message(ICO_WIFI, L("Turning Wi-Fi on"), "");
        system(BIN_TMP "/wifi-up.sh >>/tmp/ink-wifi.log 2>&1");
        sleep(3);          /* give it a moment to rejoin, so the list shows that */
        go_wifi();
    }
}

static void reading_reflow(void) {
    g_trL_face = -1;        /* a translated page has its own layout, which this invalidates too */
    int off = g_tr_anchor >= 0 ? g_tr_anchor : g_layout_valid ? layout_offset_of_page(&g_L, g_page) : 0;
    imgs_clear();
    layout_reader(off);
    g_tr_anchor = off;
    tr_sync_to_page();
    invalidate(MODE_SCREEN);
}

static void on_tap_device(int sy) {
    switch (ui_list_hit(sy, UI_ROW_H, DEV_ROWS)) {
    case DEV_REFRESH: {
        int i = 0;
        while (i < REFRESH_N - 1 && REFRESH_STEPS[i] != g_refresh_every) i++;
        g_refresh_every = REFRESH_STEPS[(i + 1) % REFRESH_N];
        refresh_save();
        invalidate(MODE_UI);
        break;
    }
    case DEV_WAKES: g_screen = SC_WAKES; invalidate(MODE_SCREEN); break;
    case DEV_SLEEP: do_sleep(); break;
    case DEV_CALIB: {
        do_calib2_entry();
        invalidate(MODE_SCREEN);
        break;
    }
    default: break;
    }
}

/* The file and everything kept about it. Highlights and notes stay: they're the reader's own writing, and
 * come back if the book does. A synced book stays in opds.seen, so it doesn't download again. */
static char g_del_base[800];
static void book_delete(const char *base) {
    char p[1000], id[36];
    show_message(ICO_TRASH, L("Deleting"), "");
    snprintf(p, sizeof p, "/mnt/onboard/%s", base);
    /* The caches are named after the contents and the cover after the file, so work both out first. */
    struct stat sb;
    unsigned int cover = fnv1a(base);
    int known = !stat(p, &sb), cached = known && cache_id_of(base, id);
    if (known) cover ^= (unsigned)sb.st_size ^ (unsigned)sb.st_mtime;
    /* Another copy of the same book shares the cache, and its translations. */
    for (int i = 0; cached && !doc_fixed(base) && i < g_nbooks; i++) {
        char other[900], oid[36];
        struct stat ob;
        if (!strcmp(g_books[i].base, base) || doc_format(g_books[i].base) != doc_format(base)) continue;
        snprintf(other, sizeof other, "/mnt/onboard/%s", g_books[i].base);
        if (!stat(other, &ob) && ob.st_size == sb.st_size && cache_id_of(g_books[i].base, oid) && !strcmp(oid, id)) cached = 0;
    }
    if (remove(p) != 0 && errno != ENOENT) { dlg_info(L("Couldn't delete this book"), L("The file could not be removed.")); return; }
    if (!strcmp(g_cur, base)) {
        tr_stop();
        g_tr_on = 0;
        if (g_trL_chunk >= 0) { layout_free(&g_trL); g_trL_chunk = -1; }
        if (g_layout_valid) { layout_free(&g_L); g_layout_valid = 0; }
        free(g_text); g_text = 0;
        imgs_clear();
        g_cur[0] = 0;
    }
    state_path(base,"at",p,sizeof p); remove(p);
    state_path(base,"shelf",p,sizeof p); remove(p);
    state_path(base,"rtl",p,sizeof p); remove(p);
    if (cached) cache_forget(id);
    char legacy[9];
    if (cache_legacy_id(base, legacy)) cache_forget(legacy);
    if (known) {
        snprintf(p, sizeof p, "%s/covers3/%08x.raw", g_home, cover); remove(p);
        snprintf(p, sizeof p, "%s/covers3/%08x.dim", g_home, cover); remove(p);
    }
    library_scan();
    books_filter();
    int per = UI_GRID_COLS * UI_GRID_ROWS, pages = (g_nview + per - 1) / per;
    if (g_grid_page >= pages) g_grid_page = pages > 0 ? pages - 1 : 0;
    input_discard(g_touch_fd);
    g_screen = SC_HOME;
    invalidate(MODE_SCREEN);
}

static void license_open(int i) {
    int old = ink_font_current();
    hy_set(0);          /* the next book's layout sets its own */
    ink_font_select(LIC_FACE);
    g_lic_i = i; g_lic_page = 0;
    int ok = layout_build(&g_licL, LICENSES[i].text, UI_W - 2 * UI_MX, UI_FOOT_Y - UI_LIST_Y - 24, ink_font_px() * 135 / 100) > 0;
    ink_font_select(old);
    if (!ok) { layout_free(&g_licL); return; }
    g_screen = SC_LICENSE;
    invalidate(MODE_SCREEN);
}

static void license_turn(int dir) {
    int n = layout_page_count(&g_licL), p = g_lic_page + dir;
    if (p >= 0 && p < n) { g_lic_page = p; invalidate(MODE_PAGE); }
}

/* Arm recovery, then restart into it. If the restart is refused, disarm: nothing may be left to erase the device at some later boot. */
static void factory_reset(void) {
    show_message(ICO_REFRESH, L("Checking recovery"), "");
    if (getenv("INK_NO_RESET") || system(BIN_TMP "/factory-reset.sh arm >>/tmp/ink.log 2>&1") != 0) {
        dlg_info(L("Can't reset"), L("The recovery partition doesn't look complete, so nothing was erased."));
        invalidate(MODE_SCREEN);
        return;
    }
    do_reboot_or_off(0);
    system(BIN_TMP "/factory-reset.sh disarm >>/tmp/ink.log 2>&1");
}

/* Between turns, with nothing else to do: draw the page they'll probably want next. */
static void pre_render(void) {
    if (g_zoom_image>=0 || doc_fixed(g_cur)) return;
    if (g_pre_ok || !g_pre.px || g_screen != SC_READER || !g_layout_valid || g_overlay != OV_NONE || g_dialog != DLG_NONE) return;
    if (g_sel || g_hit_len > 0 || tr_active()) return;
    int next = g_page + g_pre_dir;
    if (next < 0 || next >= g_pages) return;
    int keep = g_page;
    uint32_t *t = g_base.px;
    g_base.px = g_pre.px;
    g_page = next;
    render_base();
    g_page = keep;
    g_pre.px = g_base.px;
    g_base.px = t;
    g_pre_page = next;
    g_pre_ok = 1;
}

static void tr_lang_apply(int i) {
    if (i != g_tr_lang) { tr_stop(); g_tr_err = 0; g_tr_retry = 0; g_trL_chunk = g_trL_chunk >= 0 ? (layout_free(&g_trL), -1) : -1; }
    g_tr_lang = i;
    tr_prefs_save();
    tr_sync_to_page();
    g_screen = SC_BOOKAI;
    invalidate(MODE_SCREEN);
}

static void on_tap(int sx, int sy) {
    /* A dialog is modal. */
    if (g_dialog != DLG_NONE) {
        int a = ui_dialog_hit(sx, sy);
        if (a == DIALOG_NONE) return;
        int d = g_dialog;
        g_dialog = DLG_NONE;
        repaint(MODE_UI);
        if (d == DLG_POWER) {
            if (a == DIALOG_A) do_reboot_or_off(0);
            else if (a == DIALOG_B) do_reboot_or_off(1);
            return;
        }
        if (d == DLG_NET && a != DIALOG_DISMISS) {
            char raw[128], shown[160];
            snprintf(raw, sizeof raw, "%s", g_dlg_net_raw);
            snprintf(shown, sizeof shown, "%s", g_dlg_title);
            if (a == DIALOG_A) {
                show_message(ICO_WIFI, L("Forgetting"), shown);
                wifi_forget(raw);
            } else if (g_dlg_net_connected) {
                show_message(ICO_WIFI, L("Disconnecting"), shown);
                wifi_disconnect();
            } else {
                wifi_connect_flow(raw, shown, 0);
                return;
            }
            sleep(1);
            wifi_scan();
            input_discard(g_touch_fd);
            g_screen = SC_WIFI;
            invalidate(MODE_SCREEN);
            return;
        }
        if (a != DIALOG_B) return;
        if (d == DLG_USB) usb_start();
        else if (d == DLG_CATCHUP) catch_up_start();
        else if (d == DLG_RECAP) catch_up_send();
        else if (d == DLG_SEND_TR) {
            g_tr_on = 1;
            g_tr_show = 1;
            g_tr_blocked = 0; g_tr_err = 0; g_tr_retry = 0;
            tr_prefs_save();
            tr_sync_to_page();
            g_screen = SC_READER;
            invalidate(MODE_SCREEN);
        }
        else if (d == DLG_SEND_LANG) tr_lang_apply(g_lang_pending);
        else if (d == DLG_SEND_DIGEST) digest_send();
        else if (d == DLG_CACHE) cache_usage(1);
        else if (d == DLG_DELETE) book_delete(g_del_base);
        else if (d == DLG_RESET1) { g_dialog = DLG_RESET2; repaint(MODE_UI); }
        else if (d == DLG_RESET2) factory_reset();
        else if (d == DLG_CLEAR_STATS) { stats_clear(); invalidate(MODE_SCREEN); }
        else if (d == DLG_KEY_REMOVE) { ai_key_remove(g_key_rm, INK_KEYS); invalidate(MODE_SCREEN); }
        return;
    }

    if (g_screen == SC_USB) {
        if (ui_usb_hit(sx, sy)) usb_stop();
        return;
    }

    /* An open overlay consumes the tap. Nothing passes through to the page. */
    if (g_overlay == OV_LIBSEARCH) {
        int chip = ui_lib_search_hit(sx, sy, SORT_COUNT);
        if (chip >= 0) {
            g_sort = chip;
            libsort_save();
            books_filter();
            g_grid_page = 0;
            invalidate(MODE_UI);
        } else if (sy >= UI_LS_KEYS_Y) {
            /* the whole panel belongs to the keyboard: a tap that isn't a key closes it, and never
             * reaches a book beneath */
            if (sy >= UI_KB_Y - 2 && ui_keyboard_hit(sx, sy, g_pass_sym)) on_tap_keyboard(sx, sy);
            else { memset(g_pass_buf, 0, sizeof g_pass_buf); g_overlay = OV_NONE; invalidate(MODE_SCREEN); }
        } else if (sy >= UI_ZONE) {
            /* the row of covers still showing: a tap opens the book; anywhere else keeps the filter and closes */
            int h = ui_home_hit(sx, sy);
            memset(g_pass_buf, 0, sizeof g_pass_buf);
            g_overlay = OV_NONE;
            if (h >= 0 && h < UI_GRID_COLS && h < g_nview) open_book(h);
            else invalidate(MODE_SCREEN);
        }
        return;
    }
    if (g_screen == SC_HOME && g_overlay == OV_NONE && g_nbooks && ui_home_search_hit(sx, sy)) {
        g_kb_for = KB_LIBQ;
        kb_reset();
        snprintf(g_pass_buf, sizeof g_pass_buf, "%s", g_lib_q);
        g_pass_shift = g_pass_caps = g_pass_sym = 0;
        g_overlay = OV_LIBSEARCH;
        g_grid_page=0; invalidate(MODE_UI);
        return;
    }
    if (g_overlay == OV_MENU) {
        int a = ui_menu_hit(sx, sy);
        g_overlay = OV_NONE;
        repaint(MODE_UI);
        switch (a) {
        case MENU_HOME:     go_home(); break;
        case MENU_BRIGHT:   g_overlay = OV_BRIGHT; break;
        case MENU_FONT:     g_overlay = OV_FONT; break;
        case MENU_WIFI:
            if (in_book()) { g_screen = SC_READER; invalidate(MODE_UI); open_goto(); }
            else go_wifi();
            break;
        case MENU_SETTINGS: g_screen = SC_SETTINGS; invalidate(MODE_SCREEN); break;
        default: break;     /* MENU_CLOSE, MENU_DISMISS */
        }
        return;
    }
    if (g_overlay == OV_BRIGHT) {
        int h = ui_light_hit(sx, sy);
        if (h == LIGHT_CLOSE) { g_overlay = OV_NONE; repaint(MODE_UI); }
        else if (h == LIGHT_AUTO) {
            g_nl_auto = !g_nl_auto;
            nl_write(nl_current());
            nl_save();
            repaint(MODE_UI);
        }
        return;
    }
    if (g_overlay == OV_FONT) {
        switch (ui_text_sheet_hit(sx, sy)) {
        case TEXT_CLOSE: g_overlay = OV_NONE; repaint(MODE_UI); break;
        case TEXT_WEIGHT:
            g_weight_i = (g_weight_i + 1) % 3;
            reading_prefs_apply();
            reading_prefs_save();
            invalidate(MODE_SCREEN);        /* same layout, darker: the whole page goes again */
            break;
        case TEXT_JUSTIFY:
            g_justify_on = !g_justify_on;
            reading_prefs_apply();
            reading_prefs_save();
            invalidate(MODE_SCREEN);
            break;
        case TEXT_HYPHEN:
            g_hyphen = !g_hyphen;
            reading_prefs_save();
            reading_reflow();
            break;
        case TEXT_TYPEFACE: typeface_next(); reading_reflow(); break;
        case TEXT_SPACING:
            g_spacing_i = (g_spacing_i + 1) % 3;
            reading_prefs_apply();
            reading_prefs_save();
            reading_reflow();
            break;
        case TEXT_MARGIN:
            g_margin_i = (g_margin_i + 1) % 3;
            reading_prefs_apply();
            reading_prefs_save();
            reading_reflow();
            break;
        default: break;
        }
        return;
    }
    if (g_overlay == OV_CARD) {
        int has_c = 1, has_link = g_card_mark < 0;
        switch (ui_card_hit(sx, sy, has_c, has_link)) {
        case CARD_CLOSE:
            g_overlay = OV_NONE; g_sel = 0;
            invalidate(MODE_UI);
            break;
        case CARD_LINK: {
            /* the block around the selection */
            int a = g_sel_a, b = g_sel_b;
            while (a > 0 && g_L.text[a - 1] != '\n') a--;
            while ((size_t)b < g_L.text_len && g_L.text[b] != '\n') b++;
            g_sel_a = a; g_sel_b = b;
            card_open();
            invalidate(MODE_UI);
            break;
        }
        case CARD_A:
            if (g_card_mark >= 0) mark_remove(g_card_mark);
            else mark_add(MARK_HIGHLIGHT, g_sel_a, g_sel_b - g_sel_a, 0);
            g_overlay = OV_NONE; g_sel = 0;
            invalidate(MODE_UI);
            break;
        case CARD_B:
            g_overlay = OV_NONE;
            kb_open(KB_NOTE, g_card_mark >= 0 && g_marks[g_card_mark].note ? g_marks[g_card_mark].note : "");
            g_pass_hint = L("Saved to ink/notes, as plain text.");
            g_pass_sym = 0;
            break;
        case CARD_C:
            if (!ai_ready(L("Learn"))) break;
            if (g_card_mark >= 0) { g_sel_a = g_marks[g_card_mark].off; g_sel_b = g_sel_a + g_marks[g_card_mark].len; }
            ex_start();
            break;
        default: break;
        }
        return;
    }

    if (g_overlay == OV_GOTO) {
        switch (ui_goto_hit(sx, sy, g_back_page >= 0)) {
        case GOTO_CLOSE: g_overlay = OV_NONE; repaint(MODE_UI); break;
        case GOTO_PREV:  jump_to(goto_chapter_page(-1)); break;
        case GOTO_NEXT:  jump_to(goto_chapter_page(1)); break;
        case GOTO_MARK: {
            int i=bookmark(g_page);
            if (i>=0) mark_remove(i);
            else mark_add(MARK_BOOKMARK,layout_offset_of_page(&g_L,g_page),1,NULL);
            invalidate(MODE_UI); break;
        }
        case GOTO_CONTENTS: open_toc(); if (doc_fixed(g_cur)) g_toc_tab=1; break;
        case GOTO_AI:
            if (doc_fixed(g_cur)) {
                char path[320]; state_path(g_cur,"rtl",path,sizeof path);
                g_manga=!g_manga;
                FILE *f=fopen(path,"w");
                if (f) { fprintf(f,"%d",g_manga); fclose(f); }
                invalidate(MODE_UI); break;
            }
            g_overlay = OV_NONE;
            g_screen = SC_BOOKAI;
            invalidate(MODE_SCREEN);
            break;
        case GOTO_SEARCH:
            g_overlay = OV_NONE;
            if (doc_fixed(g_cur)) {
                g_zoom=(g_zoom+1)%3; g_pan_x=g_pan_y=0;
                invalidate(MODE_SCREEN); break;
            }
            kb_open(KB_SEARCH, g_found_q);
            g_pass_hint = L("Ignores capitals and accents");
            break;
        case GOTO_BACK: {
            int b = g_back_page, here = g_page;
            g_page = b; g_goto_page = b;
            g_tr_anchor=-1; g_pan_x=g_pan_y=0; g_hit_len=0;
            tr_sync_to_page();
            g_back_page = here;              /* and forward again, if you want */
            g_back_turns = 0;
            save_position();
            invalidate(MODE_SCREEN);
            break;
        }
        default: break;
        }
        return;
    }

    /* THE rule: the top fifth toggles the menu, on every screen. */
    if (ui_in_menu_zone(sy)) { g_overlay = OV_MENU; repaint(MODE_UI); return; }

    switch (g_screen) {
    case SC_HOME: {
        int h = ui_library_hit(sx, sy,list_mode()), per = UI_GRID_COLS * UI_GRID_ROWS;
        if (h==HOME_OPTIONS) { g_screen=SC_VIEW; invalidate(MODE_SCREEN); break; }
        if (h == HOME_PREV) { if (g_grid_page > 0) { g_grid_page--; invalidate(MODE_SCREEN); } }
        else if (h == HOME_NEXT) { if ((g_grid_page + 1) * per < g_nview) { g_grid_page++; invalidate(MODE_SCREEN); } }
        else if (h >= 0) {
            int i = g_grid_page * per + h;
            if (i < g_nview) open_book(i);
        }
        break;
    }
    case SC_VIEW: {
        int row=ui_list_hit(sy,UI_ROW_H,9);
        if (row==0) { g_list=!g_list; options(1); }
        else if (row==7) {
            free(g_groups);
            g_groups=calloc((size_t)g_nbooks+1,sizeof *g_groups);
            if (!g_groups) { dlg_info(L("Collections"),L("Out of memory.")); break; }
            for (int i=0;i<g_nbooks;i++) g_groups[i].title=g_books[i].collection;
            g_ngroups=ui_collections(g_groups,g_nbooks);
            g_group_first=0;
            g_screen=SC_COLLECTIONS;
            invalidate(MODE_SCREEN);
            break;
        } else if (row>=1 && row<=6) g_filter=row-1;
        else if (row==8) { g_filter=0; g_lib_q[0]=0; }
        else if (sy<UI_FOOT_Y) break;
        g_grid_page=0;
        go_home(); break;
    }
    case SC_COLLECTIONS: {
        int h=ui_results_hit(sx,sy,g_ngroups,g_group_first);
        if (h==TOC_BACK) g_screen=SC_VIEW;
        else if (h==TOC_PREV && g_group_first>0) g_group_first-=UI_RESULTS_PER;
        else if (h==TOC_NEXT && g_group_first+UI_RESULTS_PER<g_ngroups) g_group_first+=UI_RESULTS_PER;
        else if (h>=0 && h<g_ngroups) {
            snprintf(g_collection,sizeof g_collection,"%s",g_groups[h].title);
            g_filter=6;
            g_lib_q[0]=0;
            go_home();
            break;
        }
        invalidate(MODE_SCREEN);
        break;
    }
    case SC_DETAILS: {
        Book *b=&g_books[g_detail];
        int row=ui_list_hit(sy,UI_ROW_H,DET_ROWS);
        if (sy>=UI_FOOT_Y) { go_home(); break; }
        if (row==DET_OPEN) { open_book(g_detail); break; }
        if (row==DET_NOTES && g_detail_marks) { open_book_notes(g_detail); break; }
        if (row==DET_FAVOURITE) b->favourite=!b->favourite;
        if (row==DET_STATUS) b->status=(b->status+1)%4;
        if (row==DET_FAVOURITE || row==DET_STATUS) shelf_save(b);
        if (row==DET_COLLECTION) { kb_open(KB_COLLECTION,b->collection); g_pass_hint=L("Leave blank to remove."); }
        if (row==DET_SHOW && b->collection[0]) {
            snprintf(g_collection,sizeof g_collection,"%s",b->collection);
            g_filter=6; g_lib_q[0]=0; go_home(); break;
        }
        if (row==DET_SYNOPSIS && g_info.synopsis[0]) g_screen=SC_SUMMARY;
        if (row==DET_DELETE) {
            snprintf(g_del_base,sizeof g_del_base,"%s",b->base);
            snprintf(g_dlg_body,sizeof g_dlg_body,L("Remove %.200s from this Kobo? Your notes are kept."),b->title);
            g_dialog=DLG_DELETE;
        }
        invalidate(MODE_SCREEN); break;
    }
    case SC_SUMMARY: g_screen=SC_DETAILS; invalidate(MODE_SCREEN); break;
    case SC_EXPLAIN:
        ex_stop();
        g_screen = SC_READER;
        invalidate(MODE_SCREEN);
        break;
    case SC_LANG: {
        if (sy >= UI_FOOT_Y) { g_screen = SC_BOOKAI; invalidate(MODE_SCREEN); break; }
        int i = ui_list_hit(sy, UI_ROW_H, TR_LANG_PER);
        if (i >= 0) i += g_lang_first;
        if (i >= 0 && i < TR_NLANGS) {
            i = g_lang_order[i];
            /* with translation on, a new language sends the page again */
            if (g_tr_on && i != g_tr_lang) { g_lang_pending = i; g_dialog = DLG_SEND_LANG; repaint(MODE_UI); }
            else tr_lang_apply(i);
        }
        break;
    }
    case SC_READER:
        if (g_zoom_image>=0) { g_zoom_image=-1; g_zoom=0; invalidate(MODE_SCREEN); break; }
        if (!tr_active() && !doc_fixed(g_cur) && sy<UI_H-UI_READ_FOOT) {
            int off=layout_hit(&g_L,g_page,UI_READ_MX,UI_READ_T,sx,sy);
            int target=layout_link(&g_L,off);
            if (target>=0) {
                while ((size_t)target < g_L.text_len && isspace((unsigned char)g_L.text[target])) target++;
                int start, end;
                layout_word_at(&g_L,target,&start,&end);
                g_hit_off = start;
                g_hit_len = start < 0 ? 0 : end - start;
                jump_to(layout_page_for_offset(&g_L,target));
                invalidate(MODE_SCREEN);
                break;
            }
        }
        if (sy >= UI_H - UI_READ_FOOT && tr_enabled() && ui_view_chip_hit(sx, sy)) {
            g_tr_show = !g_tr_show;
            tr_sync_to_page();
            invalidate(MODE_SCREEN);
        } else if (sy >= UI_H - UI_READ_FOOT) open_goto();
        else page_to(g_page + ui_reader_tap_dir(sx, reader_rtl()));
        break;
    case SC_TOC: {
        int n = g_toc_tab ? g_nmarks : g_L.nchapters, per = UI_TOC_PER;
        int h = ui_toc_hit(sx, sy, n, g_toc_first);
        if (h == TOC_TAB0 || h == TOC_TAB1) {
            g_toc_tab = h == TOC_TAB1;
            g_toc_first = 0;
            invalidate(MODE_UI);
            break;
        }
        if (h == TOC_PREV) { if (g_toc_first > 0) { g_toc_first -= per; invalidate(MODE_SCREEN); } }
        else if (h == TOC_NEXT) { if (g_toc_first + per < n) { g_toc_first += per; invalidate(MODE_SCREEN); } }
        else if (h == TOC_BACK) { g_screen = SC_READER; invalidate(MODE_SCREEN); }
        else if (h >= 0) {
            g_screen = SC_READER;
            jump_to(g_toc_tab ? layout_page_for_offset(&g_L, g_marks[h].off)
                              : layout_page_of_line(&g_L, g_L.chapters[h].line));
            invalidate(MODE_SCREEN);
        }
        break;
    }
    case SC_SETTINGS:
        on_tap_settings(sy);
        break;
    case SC_SEARCH: {
        int per = UI_RESULTS_PER, h = ui_results_hit(sx, sy, g_nfound, g_found_first);
        if (h == TOC_PREV) { if (g_found_first > 0) { g_found_first -= per; invalidate(MODE_SCREEN); } }
        else if (h == TOC_NEXT) { if (g_found_first + per < g_nfound) { g_found_first += per; invalidate(MODE_SCREEN); } }
        else if (h == TOC_BACK) { g_screen = SC_READER; invalidate(MODE_SCREEN); }
        else if (h >= 0) {
            char *q = enc(g_found_q);
            g_screen = SC_READER;
            g_hit_off = g_found[h];
            g_hit_len = (int)strlen(q);
            free(q);
            jump_to(layout_page_for_offset(&g_L, g_hit_off));
            invalidate(MODE_SCREEN);
        }
        break;
    }
    case SC_DEVICE:
        if (sy >= UI_FOOT_Y) { g_screen = SC_SETTINGS; invalidate(MODE_SCREEN); break; }
        on_tap_device(sy);
        break;
    case SC_GENERAL:
        if (sy >= UI_FOOT_Y) { g_screen = SC_SETTINGS; invalidate(MODE_SCREEN); break; }
        on_tap_general(sy);
        break;
    case SC_ABOUT:
        if (sy >= UI_FOOT_Y) { g_screen = SC_GENERAL; invalidate(MODE_SCREEN); break; }
        if (ui_list_hit(sy,UI_ROW_H,6)==5) { g_dialog=DLG_CACHE; repaint(MODE_UI); }
        if (ui_list_hit(sy, UI_ROW_H, 5) == 4) { g_lic_first = 0; g_screen = SC_LICENSES; invalidate(MODE_SCREEN); }
        break;
    case SC_LICENSES: {
        if (sy >= UI_FOOT_Y) { g_screen = SC_ABOUT; invalidate(MODE_SCREEN); break; }
        int i = ui_list_hit(sy, LIC_ROW_H, LIC_PER);
        if (i >= 0 && g_lic_first + i < LICENSES_N) license_open(g_lic_first + i);
        break;
    }
    case SC_LICENSE:
        if (sy >= UI_FOOT_Y) { layout_free(&g_licL); g_screen = SC_LICENSES; invalidate(MODE_SCREEN); break; }
        license_turn(sx < UI_W * 35 / 100 ? -1 : 1);
        break;
    case SC_UILANG: {
        if (sy >= UI_FOOT_Y) { g_screen = SC_GENERAL; invalidate(MODE_SCREEN); break; }
        int i = ui_list_hit(sy, UI_ROW_H, UILANG_PER);
        if (i >= 0 && g_uilang_first + i < ui_lang_count()) {
            ui_set_lang(g_uilang_first + i);
            options(1);
            g_screen = SC_GENERAL;
            invalidate(MODE_SCREEN);
        }
        break;
    }
    case SC_TZ: {
        if (sy >= UI_FOOT_Y) { g_screen = SC_GENERAL; invalidate(MODE_SCREEN); break; }
        int i = ui_list_hit(sy, UI_ROW_H, UI_TZ_PER);
        if (i >= 0 && g_tz_first + i < ZONES_N) {
            g_tz = g_tz_first + i;
            tz_apply();
            general_save();
            g_screen = SC_GENERAL;
            invalidate(MODE_SCREEN);
        }
        break;
    }
    case SC_BOOKAI:
        switch (ui_book_ai_hit(sy)) {
        case BAI_BACK: g_screen = SC_READER; invalidate(MODE_SCREEN); break;
        case BAI_TRANSLATE:
            if (!g_tr_on) {
                if (ai_ready(L("Translate pages"))) { g_dialog = DLG_SEND_TR; repaint(MODE_UI); }
                break;
            }
            g_tr_on = 0;
            g_tr_show = 1;
            g_tr_blocked = 0; g_tr_err = 0; g_tr_retry = 0;
            tr_prefs_save();
            tr_sync_to_page();
            g_screen = SC_READER;
            invalidate(MODE_SCREEN);
            break;
        case BAI_LANGUAGE:
            lang_order_init();
            for (int p = 0; p < TR_NLANGS; p++)
                if (g_lang_order[p] == g_tr_lang) g_lang_first = p / TR_LANG_PER * TR_LANG_PER;
            g_screen = SC_LANG;
            invalidate(MODE_SCREEN);
            break;
        case BAI_RECAP: catch_up_start(); break;
        case BAI_DIGEST: digest_start(); break;
        default: break;
        }
        break;
    case SC_NOTEBOOKS: {
        int per = UI_RESULTS_PER, h = ui_results_hit(sx, sy, g_nnb, g_nb_first);
        if (h == TOC_PREV) { if (g_nb_first > 0) { g_nb_first -= per; invalidate(MODE_SCREEN); } }
        else if (h == TOC_NEXT) { if (g_nb_first + per < g_nnb) { g_nb_first += per; invalidate(MODE_SCREEN); } }
        else if (h == TOC_BACK) { g_screen = SC_SETTINGS; invalidate(MODE_SCREEN); }
        else if (h >= 0) open_book_notes(g_nb_book[h]);
        break;
    }
    case SC_FIXLIB:
        switch (ui_fixlib_hit(sx, sy)) {
        case FIX_CANCEL: fix_clear(); g_screen = SC_AI; invalidate(MODE_SCREEN); break;
        case FIX_APPLY: fixlib_apply(); g_screen = SC_HOME; g_grid_page = 0; invalidate(MODE_SCREEN); break;
        default: break;
        }
        break;
    case SC_AI:
        if (sy >= UI_FOOT_Y) { g_screen = SC_SETTINGS; invalidate(MODE_SCREEN); break; }
        switch (ui_list_hit(sy, UI_ROW_H, AIR_ROWS)) {
        case AIR_CLAUDE: g_ai_pick = AI_CLAUDE; g_screen = SC_AIPICK; invalidate(MODE_SCREEN); break;
        case AIR_OPENAI: g_ai_pick = AI_OPENAI; g_screen = SC_AIPICK; invalidate(MODE_SCREEN); break;
        case AIR_USE:
            g_ai.provider = g_ai.provider == AI_OPENAI ? AI_CLAUDE : AI_OPENAI;
            ai_settings_save(g_home, &g_ai);
            invalidate(MODE_UI);
            break;
        case AIR_FIXLIB: fixlib_start(); break;
        case AIR_KEY1: key_row(AI_CLAUDE); break;
        case AIR_KEY2: key_row(AI_OPENAI); break;
        default: break;
        }
        break;
    case SC_AIPICK:
        if (sy >= UI_FOOT_Y) { g_screen = SC_AI; invalidate(MODE_SCREEN); break; }
        {
            int i = ui_list_hit(sy, UI_ROW_H, AI_MODELS_PER + 1);
            if (i == AI_MODELS_PER) {
                ai_effort_next(&g_ai, g_ai_pick);
                ai_settings_save(g_home, &g_ai);
                invalidate(MODE_UI);
            } else if (i >= 0) {
                snprintf(g_ai.model[g_ai_pick], sizeof g_ai.model[0], "%s", ai_models(g_ai_pick)[i].id);
                ai_settings_save(g_home, &g_ai);
                invalidate(MODE_UI);
            }
        }
        break;
    case SC_STATS:
        if (sy >= UI_FOOT_Y) { g_screen = SC_SETTINGS; invalidate(MODE_SCREEN); }
        else if (ui_list_hit(sy, UI_ROW_H, 7) == 6) { g_dialog = DLG_CLEAR_STATS; repaint(MODE_UI); }
        break;
    case SC_WAKES:
        if (sy >= UI_FOOT_Y) { g_screen = SC_DEVICE; invalidate(MODE_SCREEN); }
        break;
    case SC_WIFI:
        {
            int i = ui_wifi_hit(sy, g_wn, !g_wifi_off);
            if (i == WIFI_SCAN) { go_wifi(); break; }
            if (i == WIFI_TOGGLE) { wifi_toggle(); break; }
            if (i < 0) break;
            if (g_nets[i].connected || g_nets[i].known) {
                snprintf(g_dlg_net_raw, sizeof g_dlg_net_raw, "%s", g_nets[i].raw);
                snprintf(g_dlg_title, sizeof g_dlg_title, "%s", g_nets[i].shown);
                g_dlg_net_connected = g_nets[i].connected;
                snprintf(g_dlg_body, sizeof g_dlg_body, "%s", g_nets[i].connected ?
                         L("You're connected to this network.") : L("This network is saved."));
                g_dialog = DLG_NET;
                repaint(MODE_UI);
                break;
            }
            if (g_nets[i].secured && !g_nets[i].known) {
                snprintf(g_pass_ssid, sizeof g_pass_ssid, "%s", g_nets[i].raw);
                free(g_pass_shown); g_pass_shown = xstrdup(g_nets[i].shown);
                kb_open(KB_WIFI, "");
            } else {
                char shown[160];
                snprintf(shown, sizeof shown, "%s", g_nets[i].shown);
                wifi_connect_flow(g_nets[i].raw, shown, g_nets[i].secured ? 0 : "");
            }
        }
        break;
    case SC_PASS:
        on_tap_keyboard(sx, sy);
        break;
    case SC_OPDS:
        on_tap_opds(sy);
        break;
    }
}

static void on_swipe(int dir) {
    if (g_overlay != OV_NONE || g_dialog != DLG_NONE) return;
    int per = UI_GRID_COLS * UI_GRID_ROWS;
    if (g_screen == SC_FIXLIB) {
        if (dir == GESTURE_SWIPE_LEFT && g_fix_first + UI_FIX_PER < g_nfix) { g_fix_first += UI_FIX_PER; invalidate(MODE_SCREEN); }
        if (dir == GESTURE_SWIPE_RIGHT && g_fix_first > 0) { g_fix_first -= UI_FIX_PER; invalidate(MODE_SCREEN); }
    } else if (g_screen == SC_COLLECTIONS) {
        if (dir == GESTURE_SWIPE_LEFT && g_group_first + UI_RESULTS_PER < g_ngroups) { g_group_first += UI_RESULTS_PER; invalidate(MODE_SCREEN); }
        if (dir == GESTURE_SWIPE_RIGHT && g_group_first > 0) { g_group_first -= UI_RESULTS_PER; invalidate(MODE_SCREEN); }
    } else if (g_screen == SC_NOTEBOOKS) {
        if (dir == GESTURE_SWIPE_LEFT && g_nb_first + UI_RESULTS_PER < g_nnb) { g_nb_first += UI_RESULTS_PER; invalidate(MODE_SCREEN); }
        if (dir == GESTURE_SWIPE_RIGHT && g_nb_first > 0) { g_nb_first -= UI_RESULTS_PER; invalidate(MODE_SCREEN); }
    } else if (g_screen == SC_TOC) {
        if (dir == GESTURE_SWIPE_LEFT && g_toc_first + UI_TOC_PER < (g_toc_tab ? g_nmarks : g_L.nchapters)) { g_toc_first += UI_TOC_PER; invalidate(MODE_SCREEN); }
        if (dir == GESTURE_SWIPE_RIGHT && g_toc_first > 0) { g_toc_first -= UI_TOC_PER; invalidate(MODE_SCREEN); }
    } else if (g_screen == SC_SEARCH) {
        if (dir == GESTURE_SWIPE_LEFT && g_found_first + UI_RESULTS_PER < g_nfound) { g_found_first += UI_RESULTS_PER; invalidate(MODE_SCREEN); }
        if (dir == GESTURE_SWIPE_RIGHT && g_found_first > 0) { g_found_first -= UI_RESULTS_PER; invalidate(MODE_SCREEN); }
    } else if (g_screen == SC_LICENSE) {
        license_turn(dir == GESTURE_SWIPE_LEFT ? 1 : -1);
    } else if (g_screen == SC_LICENSES) {
        if (dir == GESTURE_SWIPE_LEFT && g_lic_first + LIC_PER < LICENSES_N) { g_lic_first += LIC_PER; invalidate(MODE_SCREEN); }
        else if (dir != GESTURE_SWIPE_LEFT && g_lic_first > 0) { g_lic_first -= LIC_PER; invalidate(MODE_SCREEN); }
    } else if (g_screen == SC_TZ) {
        if (dir == GESTURE_SWIPE_LEFT && g_tz_first + UI_TZ_PER < ZONES_N) { g_tz_first += UI_TZ_PER; invalidate(MODE_SCREEN); }
        else if (dir != GESTURE_SWIPE_LEFT && g_tz_first > 0) { g_tz_first -= UI_TZ_PER; invalidate(MODE_SCREEN); }
    } else if (g_screen == SC_UILANG) {
        if (dir == GESTURE_SWIPE_LEFT && g_uilang_first + UILANG_PER < ui_lang_count()) { g_uilang_first += UILANG_PER; invalidate(MODE_SCREEN); }
        else if (dir != GESTURE_SWIPE_LEFT && g_uilang_first > 0) { g_uilang_first -= UILANG_PER; invalidate(MODE_SCREEN); }
    } else if (g_screen == SC_LANG) {
        if (dir == GESTURE_SWIPE_LEFT && g_lang_first + TR_LANG_PER < TR_NLANGS) { g_lang_first += TR_LANG_PER; invalidate(MODE_SCREEN); }
        else if (dir != GESTURE_SWIPE_LEFT && g_lang_first > 0) { g_lang_first -= TR_LANG_PER; invalidate(MODE_SCREEN); }
    } else if (g_screen == SC_READER) page_to(g_page + ui_reader_swipe_dir(dir == GESTURE_SWIPE_LEFT, reader_rtl()));
    else if (g_screen == SC_HOME) {
        if (dir == GESTURE_SWIPE_LEFT && (g_grid_page + 1) * per < g_nview) { g_grid_page++; invalidate(MODE_SCREEN); }
        if (dir == GESTURE_SWIPE_RIGHT && g_grid_page > 0) { g_grid_page--; invalidate(MODE_SCREEN); }
    }
}

static void slider_apply(int sx, int commit) {
    if (g_overlay == OV_GOTO) {
        int f = ui_goto_frac(sx);
        int p = g_pages > 1 ? (int)((long long)f * (g_pages - 1) / 1000) : 0;
        if (commit) {
            g_goto_page = p;
            jump_to(p);            /* the page beneath updates; the sheet stays for another go */
            repaint(MODE_SCREEN);
        } else if (p != g_goto_page) { g_goto_page = p; repaint(MODE_FAST); }
        return;
    }
    int f = ui_slider_frac(sx);
    if (g_overlay == OV_BRIGHT && g_drag == 2) {
        /* moving it by hand means you want this: Auto goes off, as on Kobo */
        g_nl_auto = 0;
        g_nl_warm = (f + 50) / 100;
        nl_write(g_nl_warm);
        if (commit) nl_save();
        repaint(commit ? MODE_UI : MODE_FAST);
    } else if (g_overlay == OV_BRIGHT) {
        frontlight_set(f / 10);
        if (commit) frontlight_persist();
        repaint(commit ? MODE_UI : MODE_FAST);
    } else if (g_overlay == OV_FONT) {
        int n = ink_font_count();
        int i = (f * (n - 1) + 500) / 1000;
        int cur = ink_font_current();
        if (i != cur) { ink_font_select(i); repaint(MODE_FAST); }
        if (commit) {
            /* Reflow on release, not per step: reflow is the expensive part. */
            font_save();
            reading_reflow();
        }
    }
}

/* ---------- main loop ---------- */

static void on_power_key(int fd, long long *pressed) {
    struct input_event e[16];
    ssize_t n = read(fd, e, sizeof e);
    for (int i = 0; n > 0 && i < n / (ssize_t)sizeof e[0]; i++) {
        if (e[i].type != EV_KEY) continue;
        fprintf(stderr, "key: code=%d value=%d\n", e[i].code, e[i].value);
        if (e[i].code != KEY_POWER) continue;
        if (now_ms() < g_ignore_power_until) continue;
        if (e[i].value == 1) *pressed = now_ms();
        else if (e[i].value == 0 && *pressed) {
            long long held = now_ms() - *pressed;
            *pressed = 0;
            if (g_screen == SC_USB) continue;
            if (held >= 3000) { g_dialog = DLG_POWER; repaint(MODE_UI); }
            else do_sleep();
        }
    }
}

/* Sleep cover hall sensor. This device's kernel reports it as gpio-keys code 35;
 * KOReader's other Kobos use 59. Closing sleeps; opening wakes the hardware itself,
 * and counts as the reader being here. */
#define COVER_CODE(c) COVER_CODE_(c)
static void on_cover_key(int fd) {
    struct input_event e[16];
    ssize_t n = read(fd, e, sizeof e);
    for (int i = 0; n > 0 && i < n / (ssize_t)sizeof e[0]; i++) {
        if (e[i].type != EV_KEY) continue;
        fprintf(stderr, "cover: code=%d value=%d\n", e[i].code, e[i].value);
        if (!COVER_CODE(e[i].code)) continue;
        if (e[i].value == 0) { g_last_input = now_ms(); continue; }
        if (e[i].value == 1 && g_screen != SC_USB && now_ms() >= g_ignore_power_until) do_sleep();
    }
}

/* rcS's udev scripts write here. Reading it also unblocks their writers. A read
 * can end mid-line, so partial lines are held until the rest arrives. */
static void on_hw_line(const char *l) {
    if (!strncmp(l, "bat ", 4)) return;      /* constant chatter */
    fprintf(stderr, "hw: %s\n", l);
    if (!strncmp(l, "usb plug add", 12) && g_screen != SC_USB) {
        g_dialog = DLG_USB;
        repaint(MODE_UI);
    } else if (!strncmp(l, "usb plug remove", 15)) {
        if (g_screen == SC_USB) usb_stop();
        else if (g_dialog == DLG_USB) { g_dialog = DLG_NONE; repaint(MODE_UI); }
    }
}

static void on_hw_status(int fd) {
    static char line[256];
    static size_t len = 0;
    char b[512];
    ssize_t n = read(fd, b, sizeof b);
    for (ssize_t i = 0; i < n; i++) {
        if (b[i] == '\n') { line[len] = 0; if (len) on_hw_line(line); len = 0; }
        else if (len + 1 < sizeof line) line[len++] = b[i];
    }
}

/* Called on every pass of the main loop: reap the worker, keep the screen current,
 * and start a sync when one is due and the network is really there. */
/* Status is drawn at one moment and then goes stale: Wi-Fi reconnects seconds after a
 * wake, and the clock moves on. Redraw when what's shown is no longer true; the diff
 * means only those few pixels refresh. */
static void battery_tick(void) {
    static long long next;
    static int warned, critical;
    long long now=now_ms();
    if (g_screen==SC_USB || now<next) return;
    next=now+30000;
    UiStatus st; read_status(&st);
    int action=ui_battery_action(st.battery,st.charging);
    if (action!=2) critical=0;
    if (!action) { warned=0; return; }
    if (action==2 && critical) {
        critical=0;
        do_reboot_or_off(1);
        return;
    }
    if (action==2) { critical=1; save_position(); stats_save(); }
    if ((!warned || critical) && g_dialog==DLG_NONE && !g_drag) {
        warned=1;
        dlg_info(L("Low battery"),critical ? L("Connect power now. ink will shut down in 30 seconds.") : L("Please connect your Kobo to power."));
    }
}

static void status_tick(void) {
    if (g_screen == SC_DEVICE) {
        /* the live readings, every few seconds */
        static time_t last;
        time_t now = time(0);
        if (g_drag || g_dirty || g_overlay != OV_NONE || g_dialog != DLG_NONE || now - last < 5) return;
        last = now;
        invalidate(MODE_UI);
        return;
    }
    if (g_screen != SC_COLLECTIONS && g_screen != SC_VIEW && g_screen != SC_DETAILS && g_screen != SC_GENERAL && g_screen != SC_ABOUT && g_screen != SC_TZ && g_screen != SC_UILANG && g_screen != SC_LICENSES && g_screen != SC_LICENSE && g_screen != SC_BOOKAI && g_screen != SC_NOTEBOOKS && g_screen != SC_AI && g_screen != SC_AIPICK && g_screen != SC_STATS && g_screen != SC_WAKES && g_screen != SC_SEARCH && g_screen != SC_HOME && g_screen != SC_SETTINGS && g_screen != SC_WIFI &&
        g_screen != SC_TOC && g_screen != SC_OPDS && g_screen != SC_LANG) return;
    if (g_drag || g_dirty) return;
    UiStatus st; read_status(&st);
    int net = st.wifi != g_shown.wifi;
    if (!net && st.battery == g_shown.battery && st.charging == g_shown.charging &&
        !strcmp(st.clock, g_shown.clock)) return;
    if (net && g_screen == SC_WIFI) wifi_state_line();
    invalidate(MODE_UI);
}

static void opds_tick(void) {
    long long now = time(0);
    if (g_cov_pid && waitpid(g_cov_pid, 0, WNOHANG) == g_cov_pid) g_cov_pid = 0;
    if (g_opds_pid) {
        char before[400];
        snprintf(before, sizeof before, "%s", g_opds_status);
        int st = 0;
        pid_t r = waitpid(g_opds_pid, &st, WNOHANG);
        opds_read_status();
        if (r == g_opds_pid) {
            g_opds_pid = 0;
            if (g_screen == SC_HOME) invalidate(MODE_UI);
            int ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;
            fprintf(stderr, "opds: sync finished ok=%d new=%d\n", ok, g_opds_new_seen);
            if (!ok) g_opds_next = now + OPDS_RETRY_S;
            if (g_opds_new_seen) g_lib_scanned = 0;   /* show the last books right away */
        } else if (now - g_opds_started > OPDS_MAX_RUN_S) {
            opds_stop();
            g_opds_next = now + OPDS_RETRY_S;
        }
        if (g_screen == SC_OPDS && g_overlay == OV_NONE && g_dialog == DLG_NONE &&
            strcmp(before, g_opds_status)) invalidate(MODE_UI);
    } else if (g_opds_url[0] && now >= g_opds_next && g_screen != SC_USB) {
        UiStatus st; read_status(&st);
        if (st.wifi) {
            char ssid[128], ws[48], ip[48];
            wifi_status(ssid, sizeof ssid, ws, sizeof ws, ip, sizeof ip);
            if (!strcmp(ws, "COMPLETED") && ip[0]) opds_start();
            else g_opds_next = now + 5;     /* not online yet: look again shortly */
        } else g_opds_next = now + 5;
    }
    /* Mix new books into the library, only on Home and never under an open sheet;
     * opening the book being read must not shift beneath the reader. */
    if (g_lib_stale && g_screen == SC_HOME && g_overlay == OV_NONE && g_dialog == DLG_NONE &&
        now - g_lib_scanned >= 20) {
        g_lib_stale = 0;
        g_lib_scanned = now;
        library_scan();
        covers_start();
        invalidate(MODE_UI);
        fprintf(stderr, "opds: library now %d books\n", g_nbooks);
    }
}

/* kill -USR1: go to sleep, as the power button does. For testing suspend over SSH without
 * replacing the running copy, which under rcS would hand over to Nickel. */
static volatile sig_atomic_t g_want_sleep = 0;
static void on_usr1(int sig) { (void)sig; g_want_sleep = 1; }
/* kill -USR2: restart cleanly. The only way to restart this device over SSH: see AGENTS.md. */
static volatile sig_atomic_t g_want_restart = 0;
static void on_usr2(int sig) { (void)sig; g_want_restart = 1; }

/* Two interfaces must never share the screen, whoever starts them and however. */
static int another_ui_running(void) {
    /* /proc/<pid>/comm directly: busybox pgrep -x doesn't match a full path */
    DIR *d = opendir("/proc");
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        char p[64], comm[32];
        snprintf(p, sizeof p, "/proc/%.20s/comm", e->d_name);
        read_str_file(p, comm, sizeof comm);
        if (!strcmp(comm, "nickel")) {
            fprintf(stderr, "ink: Nickel is running, refusing to start\n");
            closedir(d);
            return 1;
        }
    }
    if (d) closedir(d);
    int fd = open("/tmp/ink.lock", O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) < 0) {
        fprintf(stderr, "ink: another ink is running, refusing to start\n");
        return 1;
    }
    return 0;               /* fd stays open: the lock lives as long as we do */
}

/* /tmp is a small tmpfs, and a full one silently breaks extraction. The page worker is the
 * largest helper: copy it only with room to spare, and never leave a partial one in place. */
static void worker_install(void) {
    char from[320];
    snprintf(from, sizeof from, "%s/bin/ink-pages", g_home);
    const char *to = BIN_TMP "/ink-pages", *part = BIN_TMP "/ink-pages.part";
    struct stat src, had;
    struct statvfs v;
    unlink(part);
    if (stat(from, &src) || !S_ISREG(src.st_mode) || statvfs(BIN_TMP, &v)) return;
    double room = (double)v.f_bavail * v.f_frsize + (stat(to, &had) ? 0 : (double)had.st_size);
    if (room < (double)src.st_size + 4e6) {
        unlink(to);
        fprintf(stderr, "pages: not enough room in /tmp for the PDF and CBZ worker\n");
        return;
    }
    int in = open(from, O_RDONLY | O_CLOEXEC), out = open(part, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0700);
    int ok = in >= 0 && out >= 0;
    char buf[65536];
    ssize_t n;
    while (ok && (n = read(in, buf, sizeof buf)) != 0) {
        if (n < 0 || write(out, buf, (size_t)n) != n) ok = 0;
    }
    if (in >= 0) close(in);
    if (out >= 0 && close(out)) ok = 0;
    if (ok && !chmod(part, 0755) && !rename(part, to)) return;
    unlink(part);
    unlink(to);
    fprintf(stderr, "pages: couldn't copy the PDF and CBZ worker\n");
}

static int do_run(void) {
    signal(SIGPIPE, SIG_IGN);
    signal(SIGUSR1, on_usr1);
    signal(SIGUSR2, on_usr2);
    if (another_ui_running()) return 4;
    g_trace = getenv("INK_TRACE") != 0;
    chdir("/");
    {
        char cmd[1200];
        snprintf(cmd, sizeof cmd,
                 "mkdir -p " BIN_TMP "; cp -f %s/bin/ink-usb.sh %s/bin/factory-reset.sh %s/bin/wifi-up.sh %s/bin/wifi-down.sh %s/bin/boot-trace.sh %s/bin/ca-bundle.pem " BIN_TMP "/ ; "
                 "mkdir -p %s/covers3 %s/cache", g_home, g_home, g_home, g_home, g_home, g_home, g_home, g_home);
        system(cmd);
        worker_install();
    }

    g_touch_fd = input_open(touch_dev());
    if (g_touch_fd < 0) { fprintf(stderr, "no touch device\n"); return 1; }
    if (open_fb_raw(&g_fb, &g_map, &g_maplen, &g_fbfd) < 0) return 1;

    size_t bytes = (size_t)g_fb.h * g_fb.stride * 4;
    surf_init(&g_s, g_fb.w, g_fb.h, malloc(bytes), g_fb.stride);
    surf_init(&g_base, g_fb.w, g_fb.h, malloc(bytes), g_fb.stride);
    surf_init(&g_pre, g_fb.w, g_fb.h, malloc(bytes), g_fb.stride);
    g_shadow = malloc(bytes);
    if (!g_s.px || !g_base.px || !g_shadow) return 1;
    for (int y = 0; y < g_fb.h; y++)
        memcpy(g_shadow + (size_t)y * g_fb.w, g_fb.px + (size_t)y * g_fb.stride, (size_t)g_fb.w * 4);

    int calibrated = tapmap_reload();
    ai_keys_migrate();
    ai_keys_absorb();
    ai_settings_load(g_home, &g_ai);
    reading_prefs_load();
    options(0);
    font_load_saved();
    stats_load();
    {
        char p[320];
        snprintf(p, sizeof p, "%s/colorful", g_home);
        ui_set_colorful(access(p, F_OK) == 0);
    }

    char flp[320];
    snprintf(flp, sizeof flp, "%s/frontlight", g_home);
    int saved_fl = read_int_file(flp, -1);
    if (saved_fl >= 0) frontlight_set(saved_fl);
    else frontlight_persist();
    nl_load();
    nl_write(nl_current());

    {
        char p[320];
        snprintf(p, sizeof p, "%s/boot-trace", g_home);
        if (access(p, F_OK) == 0) run_bg("exec " BIN_TMP "/boot-trace.sh >/dev/null 2>&1");
    }
    /* Booted by rcS in Nickel's place: rcS's own last steps come after that line and
     * won't run while we hold the foreground, so do them here. */
    if (!strcmp(g_self, "/tmp/ink-run")) {
        fprintf(stderr, "boot: running rcS's post-Nickel steps\n");
        /* the boot LED keeps blinking until the UI says otherwise; Nickel's normal state
         * is off with no trigger */
        {
            char was[160];
            read_str_file("/sys/class/leds/LED/trigger", was, sizeof was);
            fprintf(stderr, "boot: led trigger was: %.100s\n", was);
            write_str_file("/sys/class/leds/LED/trigger", "none");
            write_str_file("/sys/class/leds/LED/brightness", "0");
        }
        run_bg("rm -rf /dev/mmcblk1*; udevadm trigger; [ -e /drivers/mt8113t-ntx/misc/lowmem.ko ] && insmod /drivers/mt8113t-ntx/misc/lowmem.ko");
    }
    pub_folder_setup();
    tr_prefs_load();
    library_scan();
    wifi_off_load();
    wifi_up_bg();
    if (g_wifi_off) system(BIN_TMP "/wifi-down.sh >>/tmp/ink-wifi.log 2>&1");  /* Nickel may have left it on */
    opds_conf_load();
    covers_start();

    int fd_power = open("/dev/input/event2", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    g_fd_power = fd_power;
    int fd_cover = open("/dev/input/event0", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    g_fd_cover = fd_cover;
    int fd_hw = open("/tmp/nickel-hardware-status", O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd_hw >= 0) {               /* whatever queued before we existed is stale */
        char junk[4096];
        while (read(fd_hw, junk, sizeof junk) > 0) { }
    }
    int extra[3], nextra = 0, ix_power = -1, ix_cover = -1, ix_hw = -1;
    if (fd_power >= 0) { ix_power = nextra; extra[nextra++] = fd_power; }
    if (fd_cover >= 0) { ix_cover = nextra; extra[nextra++] = fd_cover; }
    if (fd_hw >= 0) { ix_hw = nextra; extra[nextra++] = fd_hw; }

    fprintf(stderr, "ink %s run: calibrated=%d books=%d font=%dpx power=%d cover=%d hw=%d\n",
            INK_VERSION, calibrated, g_nbooks, ink_font_px(), fd_power, fd_cover, fd_hw);

    long long power_pressed = 0;
    g_last_input = now_ms();
    (void)g_light_prev;

    /* Tells rcS we got this far: if this never appears, it treats ink as crashed. */
    /* Test hook: hang here, this many more times. The count is in the file. */
    { FILE *th = fopen("/ink-test-hang", "r");
      if (th) {
          int left = 0;
          if (fscanf(th, "%d", &left) != 1) left = 0;
          fclose(th);
          if (left <= 1) remove("/ink-test-hang");
          else { th = fopen("/ink-test-hang", "w"); if (th) { fprintf(th, "%d\n", left - 1); fclose(th); } }
          sync();
          if (left > 0) for (;;) sleep(1000);
      } }
    { FILE *up = fopen("/tmp/ink-up", "w"); if (up) fclose(up); }
    /* A slow book must not trip the startup watchdog. Disable repeat attempts if opening it fails. */
    if (g_resume && g_screen==SC_HOME) {
        int last=-1;
        for (int i=0;i<g_nbooks;i++) if (g_books[i].last && (last<0 || g_books[i].last>g_books[last].last)) last=i;
        if (last>=0) {
            g_resume=0; options(1);
            open_book(last);
            if (g_layout_valid) { g_resume=1; options(1); }
        }
    }
    long long hold_ms = 0;
    int hold_x = 0, hold_y = 0, hold_blocked = 0, sel_dragging = 0, hold_book = -1, hold_swallow = 0;

    for (;;) {
        if (g_want_sleep) { g_want_sleep = 0; if (g_screen != SC_USB) do_sleep(); }
        if (g_want_restart) { g_want_restart = 0; if (g_screen != SC_USB) do_reboot_or_off(0); }
        battery_tick();
        opds_tick();
        status_tick();
        tr_tick();
        ex_tick();
        if (hold_ms && now_ms() - hold_ms >= 500 && g_screen == SC_HOME) {
            int i = hold_book;
            hold_ms = 0;
            if (i >= 0 && i < g_nview) {
                hold_swallow = 1;
                g_detail=i;
                char path[900], work[320];
                snprintf(path,sizeof path,"/mnt/onboard/%s",g_books[i].base);
                snprintf(work,sizeof work,"%s/tmp-details",g_home);
                struct stat sb;
                const char *formats[]={"","EPUB","KEPUB","TXT","Markdown","PDF","CBZ"};
                snprintf(g_size,sizeof g_size,"%s  %.1f MB",formats[doc_format(path)],stat(path,&sb)?0.0:sb.st_size/1e6);
                memset(&g_info,0,sizeof g_info);
                if (doc_format(path)<=DOC_KEPUB) epub_info(path,work,&g_info);
                info_for_display(&g_info);
                g_detail_marks=notes_count(g_books[i].base);
                g_screen=SC_DETAILS;
                invalidate(MODE_SCREEN);
                fprintf(stderr, "state: screen=%d overlay=%d dialog=%d page=%d/%d grid=%d kb_len=0 caps=0 shift=0\n", g_screen, g_overlay, g_dialog, g_page, g_pages, g_grid_page);
            }
        }
        if (hold_ms && now_ms() - hold_ms >= 500 && g_screen==SC_READER && g_layout_valid && g_dialog==DLG_NONE) {
            hold_ms = 0;
            int blocked=tr_active();
            int image=blocked ? -1 : image_at(hold_x,hold_y);
            if (blocked) hold_blocked = 1;
            else if (image>=0) {
                if (doc_fixed(g_cur)) g_zoom=(g_zoom+1)%3;
                else { g_zoom_image=image; g_zoom=g_zoom ? 0 : 2; }
                g_pan_x=g_pan_y=0;
                hold_swallow=1;
                invalidate(MODE_SCREEN);
            }
            else {
                int off = layout_hit(&g_L, g_page, UI_READ_MX, UI_READ_T, hold_x, hold_y), s0, e0;
                layout_word_at(&g_L, off, &s0, &e0);
                if (s0 >= 0) {
                    g_sel = 1;
                    sel_dragging = 1;
                    g_sel_a = g_sel_anchor_a = s0; g_sel_b = g_sel_anchor_b = e0;
                    invalidate(MODE_FAST);       /* the mark on the word says it registered */
                }
            }
        }
        nl_write(nl_current());
        if (!g_dirty && !g_drag && !sel_dragging && !input_pending(g_touch_fd)) pre_render();
        if (g_dirty) {
            /* during a drag, only draw once the queue has caught up */
            if (!((g_drag || sel_dragging) && input_pending(g_touch_fd))) {
                long long t0 = now_ms();
                render();
                if (g_trace) fprintf(stderr, "frame: render=%lld since-touch=%lld\n", now_ms() - t0, g_t_touch ? now_ms() - g_t_touch : -1);
                int mode = g_mode;
                g_dirty = 0; g_mode = MODE_UI;
                present(mode);
                if (g_trace && g_t_touch) { fprintf(stderr, "frame: touch-to-sent=%lld\n", now_ms() - g_t_touch); g_t_touch = 0; }
                /* A tap made during a long redraw was aimed at the old screen. The release of a hold goes with
                 * it, so don't wait for that: it would swallow the next tap instead. */
                if (now_ms() - t0 > 900 && !g_drag && !sel_dragging) {
                    input_discard(g_touch_fd);
                    hold_ms = 0; hold_swallow = hold_blocked = 0;
                }
            }
        }

        Tap t;
        int ready = -1;
        int ev = input_wait_multi(g_touch_fd, extra, nextra, &t, g_dirty ? 1 : hold_ms ? 40 : 2000, &ready);

        if (ev == INPUT_EXTRA) {
            if (ready == ix_power) on_power_key(fd_power, &power_pressed);
            else if (ready == ix_cover) on_cover_key(fd_cover);
            else if (ready == ix_hw) on_hw_status(fd_hw);
            continue;
        }
        if (ev <= 0) {
            /* don't cut a book download off for being idle; it has its own time limit */
            if (g_screen != SC_USB && !g_opds_pid && now_ms() - g_last_input > SLEEP_MIN[g_sleep_i] * 60000LL) do_sleep();
            continue;
        }
        g_last_input = now_ms();

        int sx, sy, x0, y0;
        tapmap_apply(&g_tapmap, t.x, t.y, &sx, &sy);
        tapmap_apply(&g_tapmap, t.start_x, t.start_y, &x0, &y0);

        if (ev == TOUCH_PRESS && g_screen == SC_READER && g_overlay == OV_NONE && g_dialog == DLG_NONE &&
            g_layout_valid && ui_reader_hold_hit(y0)) {
            hold_ms = now_ms(); hold_x = x0; hold_y = y0;
        }
        if (ev == TOUCH_PRESS && g_screen == SC_HOME && g_overlay == OV_NONE && g_dialog == DLG_NONE) {
            int h = ui_library_hit(x0, y0,list_mode());
            if (h >= 0) { hold_book = g_grid_page * UI_GRID_COLS * UI_GRID_ROWS + h; hold_ms = now_ms(); hold_x = x0; hold_y = y0; }
        }
        if (ev == TOUCH_RELEASE && hold_swallow) { hold_swallow = 0; hold_ms = 0; continue; }     /* the hold was the action */
        if (ev == TOUCH_MOVE && hold_ms && touch_classify(hold_x, hold_y, sx, sy) != GESTURE_TAP) hold_ms = 0;
        if (ev == TOUCH_RELEASE) hold_ms = 0;
        if (ev == TOUCH_MOVE && sel_dragging) {
            int off = layout_hit(&g_L, g_page, UI_READ_MX, UI_READ_T, sx, sy), s0, e0;
            layout_word_at(&g_L, off, &s0, &e0);
            if (s0 >= 0) {
                int a = s0 < g_sel_anchor_a ? s0 : g_sel_anchor_a, b = e0 > g_sel_anchor_b ? e0 : g_sel_anchor_b;
                if (a != g_sel_a || b != g_sel_b) { g_sel_a = a; g_sel_b = b; invalidate(MODE_FAST); }
            }
            continue;
        }
        /* The selection outlives the finger, while the card is up. Only the finger that made
         * it finishes it: a later tap belongs to the card. */
        if (ev == TOUCH_RELEASE && sel_dragging) {
            sel_dragging = 0;
            card_open();
            invalidate(MODE_UI);
            fprintf(stderr, "state: screen=%d overlay=%d dialog=%d page=%d/%d grid=%d kb_len=0 caps=0 shift=0\n",
                    g_screen, g_overlay, g_dialog, g_page, g_pages, g_grid_page);
            continue;
        }
        if (ev==TOUCH_RELEASE && g_screen==SC_READER && g_overlay==OV_NONE && g_dialog==DLG_NONE &&
            (g_zoom || g_zoom_image>=0) && !ui_in_menu_zone(y0) && (abs(sx-x0)>32 || abs(sy-y0)>32)) {
            g_pan_x+=sx-x0; g_pan_y+=sy-y0;
            invalidate(MODE_PAGE); continue;
        }
        if (ev == TOUCH_RELEASE && hold_blocked) {
            hold_blocked = 0;
            dlg_info(L("Showing the translation"), L("Tap the language in the footer for the original, then hold a word to define, highlight, note or explain it."));
            fprintf(stderr, "state: screen=%d overlay=%d dialog=%d page=%d/%d grid=%d kb_len=0 caps=0 shift=0\n",
                    g_screen, g_overlay, g_dialog, g_page, g_pages, g_grid_page);
            continue;
        }

        if (ev == TOUCH_PRESS) {
            if (g_dialog == DLG_NONE && g_overlay == OV_BRIGHT &&
                (ui_light_hit(x0, y0) == LIGHT_BRIGHT || ui_light_hit(x0, y0) == LIGHT_WARM)) {
                g_drag = ui_light_hit(x0, y0) == LIGHT_WARM ? 2 : 1;
                slider_apply(x0, 0);
            } else if (g_dialog == DLG_NONE && g_overlay == OV_FONT &&
                ui_text_sheet_hit(x0, y0) == TEXT_TRACK) {
                g_drag = 1;
                slider_apply(x0, 0);
            } else if (g_dialog == DLG_NONE && g_overlay == OV_GOTO && g_layout_valid &&
                       ui_goto_hit(x0, y0, g_back_page >= 0) == GOTO_TRACK) {
                g_drag = 1;
                slider_apply(x0, 0);
            }
            continue;
        }
        if (ev == TOUCH_MOVE) {
            if (g_drag) slider_apply(sx, 0);
            continue;
        }
        /* TOUCH_RELEASE: every action other than a slider happens on release, so
         * a swipe can't also be a tap and the classification sees the whole
         * gesture. */
        if (g_drag) {
            slider_apply(sx, 1);
            g_drag = 0;
            continue;
        }
        if (g_trace) g_t_touch = now_ms();
        int g = touch_classify(x0, y0, sx, sy);
        /* never log where keys are tapped: that is the password, and this log can end
         * up on the partition a computer sees */
        if (g_screen == SC_PASS) fprintf(stderr, "touch: %d on keyboard\n", g);
        else fprintf(stderr, "touch: %d (%d,%d)->(%d,%d) screen=%d overlay=%d dialog=%d\n",
                     g, x0, y0, sx, sy, g_screen, g_overlay, g_dialog);
        if (g == GESTURE_TAP) on_tap(x0, y0);
        else if (g != GESTURE_NONE) on_swipe(g);
        fprintf(stderr, "state: screen=%d overlay=%d dialog=%d page=%d/%d grid=%d kb_len=%d caps=%d shift=%d\n",
                g_screen, g_overlay, g_dialog, g_page, g_pages, g_grid_page,
                g_screen == SC_PASS ? (int)strlen(g_pass_buf) : 0, g_pass_caps, g_pass_shift);
    }
    return 0;
}

/* ---------- calibration + diagnostics ---------- */

static int open_fb(Surface *s, uint32_t **map, size_t *len, int *fd) {
    if (open_fb_raw(s, map, len, fd) < 0) return -1;
    return 0;
}

static void draw_cross(Surface *s, int x, int y, uint32_t col);

/* ---------- least-squares calibration on inset targets ---------- */

/* Solve a 3x3 system by Gaussian elimination with partial pivoting. */
static int solve3(double A[3][3], double b[3], double x[3]) {
    for (int i = 0; i < 3; i++) {
        int piv = i;
        for (int r = i + 1; r < 3; r++)
            if (fabs(A[r][i]) > fabs(A[piv][i])) piv = r;
        if (fabs(A[piv][i]) < 1e-9) return 0;
        if (piv != i) {
            for (int c = 0; c < 3; c++) { double t = A[i][c]; A[i][c] = A[piv][c]; A[piv][c] = t; }
            double t = b[i]; b[i] = b[piv]; b[piv] = t;
        }
        for (int r = i + 1; r < 3; r++) {
            double f = A[r][i] / A[i][i];
            for (int c = i; c < 3; c++) A[r][c] -= f * A[i][c];
            b[r] -= f * b[i];
        }
    }
    for (int i = 2; i >= 0; i--) {
        double sum = b[i];
        for (int c = i + 1; c < 3; c++) sum -= A[i][c] * x[c];
        x[i] = sum / A[i][i];
    }
    return 1;
}

/* Fit s = a*rx + b*ry + c over N points by least squares. */
static int fit_axis(const double *rx, const double *ry, const double *sv, int n,
                    double out[3]) {
    double A[3][3] = {{0}}, b[3] = {0};
    for (int i = 0; i < n; i++) {
        double v[3] = { rx[i], ry[i], 1.0 };
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 3; c++) A[r][c] += v[r] * v[c];
            b[r] += v[r] * sv[i];
        }
    }
    return solve3(A, b, out);
}

static void draw_target(Surface *s, int x, int y, int n) {
    surf_fill(s, x - 44, y - 2, 88, 5, INK_BLACK);
    surf_fill(s, x - 2, y - 44, 5, 88, INK_BLACK);
    for (int t = 0; t < 4; t++)
        surf_rect(s, x - 26 - t, y - 26 - t, 52 + 2*t, 52 + 2*t, INK_BLACK);
    char lab[16];
    snprintf(lab, sizeof lab, "%d", n);
    int above = y > s->h / 2;
    draw_text(s, x - 10, above ? y - 100 : y + 52, lab, INK_BLACK);
}

/* In the middle, as far as it can be from every target. */
#define CAL_CANCEL_W 260
#define CAL_CANCEL_H 110
#define CAL_MAX_ERR  25     /* px: a fit worse than this means a bad tap, so it isn't saved */
#define CAL_STRAY    160    /* px: this far from the target, under the plain rotation, isn't an aim */

/* 0 saved, 1 failed or timed out, 2 cancelled, 3 taps too inaccurate to save. */
static int do_calib2(void) {
    int fdin = input_open(touch_dev());
    if (fdin < 0) { fprintf(stderr, "no touch\n"); return 1; }
    Surface s; uint32_t *map; size_t len; int fd;
    if (open_fb(&s, &map, &len, &fd) < 0) { input_close(fdin); return 1; }

    /* Not the saved calibration: this judges stray taps, and a bad one mustn't judge its own fix. */
    TapMap plain; tapmap_rotation(&plain, s.w);

    /* INSET targets: avoid the physical edges where a few mm of finger error
     * becomes a large scale error. */
    const double fx[4] = { 0.15, 0.85, 0.15, 0.85 };
    const double fy[4] = { 0.15, 0.15, 0.85, 0.85 };
    double rawx[4], rawy[4], tgtx[4], tgty[4];
    int cx0 = (s.w - CAL_CANCEL_W) / 2, cy0 = (s.h - CAL_CANCEL_H) / 2;

    for (int k = 0; k < 4; k++) {
        tgtx[k] = fx[k] * (s.w - 1);
        tgty[k] = fy[k] * (s.h - 1);
        surf_clear(&s, INK_WHITE);
        ink_font_select(FACE_UI);
        char head[200];
        snprintf(head, sizeof head, L("Calibrate touch: point %d of 4"), k + 1);
        draw_text(&s, 60, s.h / 2 - 170, head, INK_BLACK);
        draw_text(&s, 60, s.h / 2 - 118, L("Tap the centre of the cross."), INK_BLACK);
        for (int t = 0; t < 3; t++)
            surf_rect(&s, cx0 + t, cy0 + t, CAL_CANCEL_W - 2*t, CAL_CANCEL_H - 2*t, INK_BLACK);
        draw_text(&s, cx0 + 72, cy0 + 34, L("Cancel"), INK_BLACK);
        draw_target(&s, (int)tgtx[k], (int)tgty[k], k + 1);
        msync(map, len, MS_SYNC);
        /* One clean full update per target, and wait for it: a quick DU on top of a GC16 made
         * the panel lose the next target. */
        if (eink_refresh(fd, 0, 0, s.w, s.h, EINK_GC16, 1, 1) < 0) perror("eink");
        input_discard(fdin);

        printf("WAITING %d target=(%d,%d)\n", k + 1, (int)tgtx[k], (int)tgty[k]);
        fflush(stdout);

        int got = 0;
        for (int waited = 0; !got && waited < 180; waited += 2) {
            Tap t;
            if (g_want_restart) { input_close(fdin); return 2; }
            if (input_wait_tap(fdin, &t, 2000) != 1) continue;
            int sx, sy;
            tapmap_apply(&plain, t.x, t.y, &sx, &sy);
            if (sx >= cx0 && sx < cx0 + CAL_CANCEL_W && sy >= cy0 && sy < cy0 + CAL_CANCEL_H) {
                printf("CANCELLED\n"); fflush(stdout);
                input_close(fdin);
                return 2;
            }
            if (fabs(sx - tgtx[k]) > CAL_STRAY || fabs(sy - tgty[k]) > CAL_STRAY) {
                printf("IGNORED %d raw=(%d,%d)\n", k + 1, t.x, t.y); fflush(stdout);
                continue;
            }
            rawx[k] = t.x; rawy[k] = t.y;
            printf("GOT %d raw=(%d,%d)\n", k + 1, t.x, t.y);
            fflush(stdout);
            got = 1;
        }
        if (!got) { input_close(fdin); fprintf(stderr, "calib: timed out\n"); return 1; }
    }
    input_close(fdin);

    double cx[3], cy[3];
    if (!fit_axis(rawx, rawy, tgtx, 4, cx) || !fit_axis(rawx, rawy, tgty, 4, cy)) {
        fprintf(stderr, "fit failed\n");
        return 1;
    }

    /* residual report */
    double maxerr = 0;
    for (int k = 0; k < 4; k++) {
        double px = cx[0]*rawx[k] + cx[1]*rawy[k] + cx[2];
        double py = cy[0]*rawx[k] + cy[1]*rawy[k] + cy[2];
        double ex = fabs(px - tgtx[k]), ey = fabs(py - tgty[k]);
        if (ex > maxerr) maxerr = ex;
        if (ey > maxerr) maxerr = ey;
        printf("  point %d residual (%.1f, %.1f)\n", k + 1, ex, ey);
    }
    printf("CALIB2 a=%f b=%f c=%f d=%f e=%f f=%f maxres=%.1f\n",
           cx[0], cx[1], cx[2], cy[0], cy[1], cy[2], maxerr);

    char msg[300];
    int rc = 3;
    if (maxerr < CAL_MAX_ERR) {
        char path[512], tmp[520];
        snprintf(path, sizeof path, "%s/calib", g_home);
        snprintf(tmp, sizeof tmp, "%s.new", path);
        FILE *f = fopen(tmp, "w");
        if (f) {
            fprintf(f, "%f %f %f\n%f %f %f\n", cx[0], cx[1], cx[2], cy[0], cy[1], cy[2]);
            fclose(f);
            if (rename(tmp, path) == 0) { rc = 0; printf("saved %s\n", path); }
            sync();
        }
    }
    if (rc == 0) snprintf(msg, sizeof msg, L("Accurate to within %.0f pixels."), maxerr);
    else snprintf(msg, sizeof msg, L("Those taps didn't line up, so touch is unchanged. Try again from Settings."));
    ui_message(&s, ICO_TARGET, rc == 0 ? L("Calibration saved") : L("Calibration not saved"), msg);
    msync(map, len, MS_SYNC);
    if (eink_refresh(fd, 0, 0, s.w, s.h, EINK_GC16, 1, 1) < 0) perror("eink");
    return rc;
}

/* ---------- visual tap calibration aid ---------- */
static void draw_cross(Surface *s, int x, int y, uint32_t col) {
    for (int d = -18; d <= 18; d++) {
        int px = x + d, py = y + d;
        if (px >= 0 && px < s->w && y >= 0 && y < s->h) s->px[y * s->stride + px] = col;
        if (py >= 0 && py < s->h && x >= 0 && x < s->w) s->px[py * s->stride + x] = col;
    }
}

static int do_tapdraw(int secs) {
    int fdin = input_open(touch_dev());
    if (fdin < 0) { fprintf(stderr, "no touch\n"); return 1; }
    Surface s; uint32_t *map; size_t len; int fd;
    if (open_fb(&s, &map, &len, &fd) < 0) return 1;
    TapMap m; tapmap_identity(&m);
    char cpath[512];
    snprintf(cpath, sizeof cpath, "%s/calib", g_home);
    int have = tapmap_load(&m, cpath);
    if (!have) tapmap_rotation(&m, s.w);

    surf_clear(&s, INK_WHITE);
    draw_text(&s, 60, 60, "TAP THE FOUR CORNERS", INK_BLACK);
    draw_text(&s, 60, 120, "a cross marks where ink thinks you tapped", 0x777777u);
    /* corner guides */
    surf_frame(&s, 8, 8, 96, 96, 3, 0xA0A0A0u);
    surf_frame(&s, s.w - 104, 8, 96, 96, 3, 0xA0A0A0u);
    surf_frame(&s, 8, s.h - 104, 96, 96, 3, 0xA0A0A0u);
    surf_frame(&s, s.w - 104, s.h - 104, 96, 96, 3, 0xA0A0A0u);
    /* centre marker */
    surf_disc(&s, s.w / 2, s.h / 2, 10, 0xC0C0C0u);
    msync(map, len, MS_SYNC);
    calib_refresh();

    time_t end = time(0) + secs;
    int n = 0;
    while (time(0) < end) {
        Tap t;
        if (input_wait_tap(fdin, &t, 500) != 1) continue;
        int sx, sy;
        tapmap_apply(&m, t.x, t.y, &sx, &sy);
        printf("tap%d raw=(%d,%d) -> screen=(%d,%d)\n", ++n, t.x, t.y, sx, sy);
        fflush(stdout);
        {
            int dx = sx < 0 ? 0 : (sx >= s.w ? s.w - 1 : sx);
            int dy = sy < 0 ? 0 : (sy >= s.h ? s.h - 1 : sy);
            draw_cross(&s, dx, dy, INK_BLACK);
            char lab[64];
            snprintf(lab, sizeof lab, "%d raw=(%d,%d) -> (%d,%d)", n, t.x, t.y, sx, sy);
            draw_text(&s, 60, 170 + ((n - 1) % 20) * 34, lab, 0x444444u);
            msync(map, len, MS_SYNC);
            calib_refresh();
        }
    }
    input_close(fdin);
    printf("tapdraw done taps=%d\n", n);
    return 0;
}


static int do_tapwatch(int secs) {
    int fd = input_open(touch_dev());
    if (fd < 0) { fprintf(stderr, "cannot open input\n"); return 1; }
    TapMap m; tapmap_identity(&m);
    char path[512];
    snprintf(path, sizeof path, "%s/calib", g_home);
    if (!tapmap_load(&m, path)) tapmap_rotation(&m, UI_W);
    time_t end = time(0) + secs;
    int n = 0;
    while (time(0) < end) {
        Tap t;
        int ev = input_wait_event(fd, &t, 500);
        if (ev != TOUCH_RELEASE) continue;
        int sx, sy, x0, y0;
        tapmap_apply(&m, t.x, t.y, &sx, &sy);
        tapmap_apply(&m, t.start_x, t.start_y, &x0, &y0);
        printf("touch%d (%d,%d)->(%d,%d) gesture=%d\n", ++n, x0, y0, sx, sy, touch_classify(x0, y0, sx, sy));
        fflush(stdout);
    }
    input_close(fd);
    printf("tapwatch done touches=%d\n", n);
    return 0;
}

static int do_calib2_entry(void) {
    int rc = do_calib2();
    if (rc == 0) tapmap_reload();
    if (rc == 0 || rc == 3) sleep(2);       /* time to read the result */
    input_discard(g_touch_fd);
    return rc;
}

int main(int argc, char **argv) {
    const char *h = getenv("INK_HOME");
    snprintf(g_home, sizeof g_home, "%s", h ? h : HOME_DEFAULT);
    const char *mode = argc > 1 ? argv[1] : "run";
    {
        ssize_t n = readlink("/proc/self/exe", g_self, sizeof g_self - 1);
        g_self[n > 0 ? n : 0] = 0;
    }

    if (!strcmp(mode, "run"))     return do_run();
    /* test hook: a slow translator that spends nothing. INK_TR_FAKE=<seconds> */
    if (!strcmp(mode, "translate") && argc == 6 && getenv("INK_TR_FAKE")) {
        sleep((unsigned)atoi(getenv("INK_TR_FAKE")));
        size_t n = 0;
        char *in = slurp(argv[2], &n);
        char *a = in ? strchr(in, 0x1e) : 0, *b = a ? strchr(a + 1, 0x1e) : 0;
        if (!b) return AI_ERR_OTHER;
        *b = 0;
        FILE *f = fopen(argv[3], "w");
        if (f) { fprintf(f, "%s", a + 1); fclose(f); }
        return AI_OK;
    }
    if (!strcmp(mode, "ai") && argc == 7) {          /* ink ai <task> <in> <out> <lang> <ca> */
        int task = ai_task_from_name(argv[2]);
        if (task < 0) return AI_ERR_ARGS;
        char keyfile[320]; int provider = AI_CLAUDE; const char *model = 0, *effort = 0;
        ai_worker_key(keyfile, sizeof keyfile, &provider, &model, &effort);
        ai_set_task(task, argv[5]);
        return ai_translate_main(provider, model, effort, keyfile, argv[6], argv[3], argv[4], 0);
    }
    if (!strcmp(mode, "translate") || !strcmp(mode, "explain")) {
        char keyfile[320]; int provider = AI_CLAUDE; const char *model = 0, *effort = 0;
        ai_worker_key(keyfile, sizeof keyfile, &provider, &model, &effort);
        if (!strcmp(mode, "translate") && argc == 6) return ai_translate_main(provider, model, effort, keyfile, argv[5], argv[2], argv[3], argv[4]);
        if (!strcmp(mode, "explain") && argc == 5) return ai_translate_main(provider, model, effort, keyfile, argv[4], argv[2], argv[3], 0);
    }
    if (!strcmp(mode, "covers")) return do_covers();
    if (!strcmp(mode, "cover") && argc == 5) {
        int r = epub_cover(argv[2], argv[3], argv[4]);
        /* decode it here too: if the image is built to crash a decoder, it should crash this process, not the interface */
        if (r != COVER_NONE) { int cw = 0, ch = 0; free(img_load_fit(argv[3], UI_COVER_W, UI_COVER_H, &cw, &ch)); }
        return r;
    }
    if (!strcmp(mode, "extract") && argc == 6) return epub_extract(argv[2], argv[3], argv[4], argv[5]);
    /* ink fetch <url> <file> <ca file>: for checking connections by hand */
    if (!strcmp(mode, "fetch") && argc == 5) {
        int r = net_get_file(argv[2], argv[3], argv[4], 30, "ink", 0, 0, 0, 0);
        printf("%d %s\n", r, r < 0 ? net_strerror(r) : r ? "http status" : "ok");
        return r ? 1 : 0;
    }
    if (!strcmp(mode, "opds-sync")) { chdir("/"); return opds_sync_main(g_home); }
    if (!strcmp(mode, "calib2"))  return do_calib2();
    if (!strcmp(mode, "tapdraw")) return do_tapdraw(argc > 2 ? atoi(argv[2]) : 300);
    if (!strcmp(mode, "tapwatch")) return do_tapwatch(argc > 2 ? atoi(argv[2]) : 60);
    if (!strcmp(mode, "fl")) {
        if (argc < 3) { printf("frontlight=%d\n", frontlight_get()); return 0; }
        return frontlight_set(atoi(argv[2])) ? 0 : 1;
    }
    if (!strcmp(mode, "books")) {
        load_books();
        for (int i = 0; i < g_nbooks; i++) printf("%d\t%s\t%s\n", i, g_books[i].title, g_books[i].base);
        return 0;
    }
    fprintf(stderr, "unknown mode %s\n", mode);
    return 2;
}
