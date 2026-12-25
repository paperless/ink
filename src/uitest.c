/* SPDX-License-Identifier: GPL-3.0-or-later */
/* uitest.c -- render every screen to PPM on the host for design review.
 *   uitest <outdir> <book.txt> [cover.ppm ...]
 * INK_UI_LANG=<tag from i18n/languages.tsv> renders them in that language. */
#include "ui.h"
#include "image.h"
#include "licenses_data.h"
#include "kb.h"
#include "ico_ids.h"
#include "epub.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t *buf;
static Surface S;

static void save(const char *dir, const char *name) {
    char p[512]; snprintf(p, sizeof p, "%s/%s.ppm", dir, name);
    FILE *f = fopen(p, "wb"); if (!f) { perror(p); return; }
    fprintf(f, "P6\n%d %d\n255\n", S.w, S.h);
    for (int i = 0; i < S.w * S.h; i++) {
        uint32_t v = buf[i];   /* framebuffer order: low byte is red */
        unsigned char rgb[3] = { v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}
static void clear(void) { surf_clear(&S, COL_PAPER); }

static unsigned char *ppm(const char *path, int *w, int *h) {
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    int mx; if (fscanf(f, "P6 %d %d %d", w, h, &mx) != 3) { fclose(f); return 0; }
    fgetc(f);
    unsigned char *b = malloc((size_t)*w * *h * 3);
    fread(b, 1, (size_t)*w * *h * 3, f); fclose(f);
    return b;
}

/* uitest book <epub> <workdir> <outdir> [page...]: extract a real book and render pages */
static char g_imgdir[512];
static void img_fn(void *ctx, Surface *s, int n, int x, int y, int w, int h) {
    char p[600]; int dw=0,dh=0;
    snprintf(p,sizeof p,"%s/%d.img",g_imgdir,n);
    unsigned char *rgb=img_load_fit(p,w,h,&dw,&dh);
    if(rgb){blit_rgb(s,x+(w-dw)/2,y+(h-dh)/2,rgb,dw,dh);free(rgb);} else surf_fill(s,x,y,w,h,0xFF00FF);
}
static int book_mode(int argc,char **argv){
    char txt[512];
    snprintf(g_imgdir,sizeof g_imgdir,"%s/img",argv[3]);
    snprintf(txt,sizeof txt,"%s/book.txt",argv[3]);
    char wk[512]; snprintf(wk,sizeof wk,"%s/work",argv[3]);
    if(epub_extract(argv[2],txt,g_imgdir,wk)) { printf("extract failed\n"); return 1; }
    FILE *f=fopen(txt,"rb"); fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET);
    char *b=malloc(n+1); fread(b,1,n,f); b[n]=0; fclose(f);
    buf=malloc(sizeof(uint32_t)*UI_W*UI_H); surf_init(&S,UI_W,UI_H,buf,UI_W);
    ink_font_select(2);
    Layout L; int lh=ink_font_px()*3/2;
    layout_build(&L,b,UI_W-2*UI_READ_MX,UI_H-UI_READ_T-UI_READ_B,lh);
    printf("pages=%d chapters=%d lines=%d rtl=%d region=%d bytes=%ld\n",L.npages,L.nchapters,L.nlines,L.rtl,L.cjk_region,n);
    int imgpages=0,firsts[6],nf=0;
    for(int p=0;p<L.npages;p++) if(layout_page_has_image(&L,p)){ if(nf<6&&(!nf||p>firsts[nf-1]+8)) firsts[nf++]=p; imgpages++; }
    printf("pages with images=%d\n",imgpages);
    for(int i=0;i<L.nchapters&&i<16;i++) printf("  p%-4d %s\n",layout_page_of_line(&L,L.chapters[i].line)+1,L.chapters[i].title);
    for(int a=4;a<argc;a++){ int p=atoi(argv[a]); surf_clear(&S,COL_PAPER); ui_reader(&S,&L,p,"Alice's Adventures in Wonderland",img_fn,0,p,L.npages,0); char nm[32]; snprintf(nm,32,"p%d",p); save(argv[3],nm); printf("rendered %d\n",p);}
    for(int i=0;i<nf;i++){ surf_clear(&S,COL_PAPER); ui_reader(&S,&L,firsts[i],"Alice's Adventures in Wonderland",img_fn,0,firsts[i],L.npages,0); char nm[32]; snprintf(nm,32,"art%d",i); save(argv[3],nm); printf("art%d = page %d\n",i,firsts[i]);}
    return 0;
}

/* uitest scripts <dir>: the reader's own screens with book text in other scripts. */
static void shot(Surface *s, const char *dir, const char *name) {
    char p[400]; snprintf(p, sizeof p, "%s/%s.ppm", dir, name);
    FILE *o = fopen(p, "wb"); fprintf(o, "P6\n%d %d\n255\n", UI_W, UI_H);
    for (int i = 0; i < UI_W * UI_H; i++) { unsigned c0 = s->px[i]; unsigned char c[3] = { c0 >> 16, c0 >> 8, c0 }; fwrite(c, 1, 3, o); }
    fclose(o);
}

static int render_scripts(const char *dir) {
    uint32_t *px = malloc(sizeof(uint32_t) * UI_W * UI_H);
    Surface s; surf_init(&s, UI_W, UI_H, px, UI_W);
    UiStatus st; memset(&st, 0, sizeof st); st.battery = 80; snprintf(st.clock, sizeof st.clock, "12:00");
    const char *ar = "\xD9\x8A\xD9\x88\xD9\x84\xD8\xAF \xD8\xAC\xD9\x85\xD9\x8A\xD8\xB9 \xD8\xA7\xD9\x84\xD9\x86\xD8\xA7\xD8\xB3 \xD8\xA3\xD8\xAD\xD8\xB1\xD8\xA7\xD8\xB1\xD9\x8B\xD8\xA7 \xD9\x85\xD8\xAA\xD8\xB3\xD8\xA7\xD9\x88\xD9\x8A\xD9\x86 \xD9\x81\xD9\x8A \xD8\xA7\xD9\x84\xD9\x83\xD8\xB1\xD8\xA7\xD9\x85\xD8\xA9 \xD9\x88\xD8\xA7\xD9\x84\xD8\xAD\xD9\x82\xD9\x88\xD9\x82.";
    const char *hi = "\xE0\xA4\xB8\xE0\xA4\xAD\xE0\xA5\x80 \xE0\xA4\xAE\xE0\xA4\xA8\xE0\xA5\x81\xE0\xA4\xB7\xE0\xA5\x8D\xE0\xA4\xAF\xE0\xA5\x8B\xE0\xA4\x82 \xE0\xA4\x95\xE0\xA5\x8B \xE0\xA4\x97\xE0\xA5\x8C\xE0\xA4\xB0\xE0\xA4\xB5 \xE0\xA4\x94\xE0\xA4\xB0 \xE0\xA4\x85\xE0\xA4\xA7\xE0\xA4\xBF\xE0\xA4\x95\xE0\xA4\xBE\xE0\xA4\xB0\xE0\xA5\x8B\xE0\xA4\x82 \xE0\xA4\x95\xE0\xA5\x87 \xE0\xA4\xAE\xE0\xA4\xBE\xE0\xA4\xAE\xE0\xA4\xB2\xE0\xA5\x87 \xE0\xA4\xAE\xE0\xA5\x87\xE0\xA4\x82 \xE0\xA4\x9C\xE0\xA4\xA8\xE0\xA5\x8D\xE0\xA4\xAE\xE0\xA4\x9C\xE0\xA4\xBE\xE0\xA4\xA4 \xE0\xA4\xB8\xE0\xA5\x8D\xE0\xA4\xB5\xE0\xA4\xA4\xE0\xA4\x82\xE0\xA4\xA4\xE0\xA5\x8D\xE0\xA4\xB0\xE0\xA4\xA4\xE0\xA4\xBE \xE0\xA4\xAA\xE0\xA5\x8D\xE0\xA4\xB0\xE0\xA4\xBE\xE0\xA4\xAA\xE0\xA5\x8D\xE0\xA4\xA4 \xE0\xA4\xB9\xE0\xA5\x88\xE0\xA5\xA4";
    const char *zh = "\xE5\xBE\x88\xE4\xB9\x85\xE4\xBB\xA5\xE5\x89\x8D\xEF\xBC\x8C\xE6\x9C\x89\xE4\xB8\x80\xE4\xB8\xAA\xE5\x9B\xBD\xE7\x8E\x8B\xE3\x80\x82";
    const char *ru = "\xD0\x90\xD0\xBD\xD0\xBD\xD0\xB0 \xD0\x9A\xD0\xB0\xD1\x80\xD0\xB5\xD0\xBD\xD0\xB8\xD0\xBD\xD0\xB0";
    char body[2048];
    snprintf(body, sizeof body, "%s\n%s\n%s %s", ar, hi, zh, ru);
    surf_clear(&s, 0xFFFFFF);
    ui_explain(&s, L("Language help"), ru, body, &st); shot(&s, dir, "explain");
    surf_clear(&s, 0xFFFFFF);
    UiTocRow r[4]; memset(r, 0, sizeof r);
    r[0].title = ar; r[0].page = 3; r[1].title = hi; r[1].page = 40; r[2].title = zh; r[2].page = 90; r[3].title = ru; r[3].page = 120;
    ui_results(&s, L("Search"), "4 matches", r, 4, 0, "Back", L("None"), &st); shot(&s, dir, "results");
    Layout L; ink_font_select(2);
    layout_build(&L, "\x02\xD8\xA7\xD9\x84\xD9\x81\xD8\xB5\xD9\x84\n\xD9\x8A\xD9\x88\xD9\x84\xD8\xAF \xD8\xAC\xD9\x85\xD9\x8A\xD8\xB9 \xD8\xA7\xD9\x84\xD9\x86\xD8\xA7\xD8\xB3 \xD8\xA3\xD8\xAD\xD8\xB1\xD8\xA7\xD8\xB1\xD9\x8B\xD8\xA7 1948.\n", UI_W - 2 * UI_READ_MX, UI_H - UI_READ_T - UI_READ_B, 63);
    LayoutMark m = { 12, 20, 0xFFE08A };
    layout_set_marks(&m, 1);
    surf_clear(&s, 0xFFFFFF);
    ui_reader(&s, &L, 0, ru, 0, 0, 0, 1, 0); shot(&s, dir, "reader");
    const char *ur = "\xDB\x81\xD8\xB1 \xD8\xA7\xD9\x86\xD8\xB3\xD8\xA7\xD9\x86 \xDA\xA9\xD9\x88 \xD8\xA2\xD8\xB2\xD8\xA7\xD8\xAF\xDB\x8C \xD8\xAD\xD8\xA7\xD8\xB5\xD9\x84 \xDB\x81\xDB\x92\xDB\x94";
    surf_clear(&s, 0xFFFFFF); ui_card(&s, ar, "", L("Highlight"), L("Add note"), L("*Learn"), L("Select paragraph")); shot(&s, dir, "card-empty");
    surf_clear(&s, 0xFFFFFF); ui_card(&s, L("Selection"), ur, L("Highlight"), L("Add note"), L("*Learn"), L("Select paragraph")); shot(&s, dir, "card-body");
    surf_clear(&s, 0xFFFFFF); ui_toc(&s, ar, r, 4, 0, 1, 0, 2, &st); shot(&s, dir, "toc");
    char ex[600]; snprintf(ex, sizeof ex, "Meaning\n%s\nGrammar\n%s", ur, ur);
    surf_clear(&s, 0xFFFFFF); ui_explain(&s, L("Language help"), ur, ex, &st); shot(&s, dir, "explain-ur");
    { int mk[] = { 100, 500, 900 }; ui_set_reader_rtl(1); surf_clear(&s, 0xFFFFFF); ui_reader(&s, &L, 0, ru, 0, 0, 30, 100, 0); ui_goto(&s, ar, 30, 100, mk, 3, 5,0,NULL,1,1,1); shot(&s, dir, "goto-rtl"); ui_set_reader_rtl(0); }
    layout_set_marks(0, 0);
    layout_free(&L);
    return 0;
}

/* uitest text <file> <out.ppm> [face] [page]: a UTF-8 file through the real layout. */
static int render_text(const char *file, const char *out, int face, int page) {
    FILE *f = fopen(file, "rb"); if (!f) return 1;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1); fread(b, 1, (size_t)n, f); b[n] = 0; fclose(f);
    uint32_t *px = malloc(sizeof(uint32_t) * UI_W * UI_H);
    Surface s; surf_init(&s, UI_W, UI_H, px, UI_W); surf_clear(&s, 0xFFFFFF);
    ink_font_select(face);
    Layout L; int lh = ink_font_px() * 3 / 2;
    layout_build(&L, b, UI_W - 2 * UI_READ_MX, UI_H - UI_READ_T - UI_READ_B, lh);
    layout_render_page(&s, &L, page, UI_READ_MX, UI_READ_T, 0, 0, 0);
    printf("pages=%d lines=%d rtl=%d region=%d\n", L.npages, L.nlines, L.rtl, L.cjk_region);
    FILE *o = fopen(out, "wb"); fprintf(o, "P6\n%d %d\n255\n", UI_W, UI_H);
    for (int i = 0; i < UI_W * UI_H; i++) { unsigned char c[3] = { px[i] >> 16, px[i] >> 8, px[i] }; fwrite(c, 1, 3, o); }
    fclose(o);
    return 0;
}

/* uitest keyboards <dir>: every keyboard, and each kind of composing. */
static void kb_shot(Surface *s, const char *dir, int kb, int shift, int sym, const char *typed, const char *name, int choosing) {
    surf_clear(s, 0xFFFFFF);
    char lab[160]; snprintf(lab, sizeof lab, "%s", kb_en(kb));
    ui_password_kb(s, lab, L("Note"), typed, kb_preedit(), kb, shift, 0, sym, "", -1, 1);
    if (choosing) ui_kb_chooser(s, kb);
    shot(s, dir, name);
}
static void kb_typed(Surface *s, const char *dir, int kb, const char *keys, const char *name) {
    static char b[400], c[400];
    b[0] = 0; kb_reset(); snprintf(c, sizeof c, "%s", keys);
    for (char *t = strtok(c, " "); t; t = strtok(0, " ")) kb_type(kb, t, b, sizeof b);
    kb_shot(s, dir, kb, 0, 0, b, name, 0);
}
static int render_keyboards(const char *dir) {
    uint32_t *px = malloc(sizeof(uint32_t) * UI_W * UI_H);
    Surface s; surf_init(&s, UI_W, UI_H, px, UI_W);
    ink_font_select(2);
    char nm[64];
    for (int k = 0; k < kb_count(); k++) {
        kb_reset();
        snprintf(nm, sizeof nm, "k%d", k); kb_shot(&s, dir, k, 0, 0, "", nm, 0);
        snprintf(nm, sizeof nm, "s%d", k); kb_shot(&s, dir, k, 1, 0, "", nm, 0);
        snprintf(nm, sizeof nm, "n%d", k); kb_shot(&s, dir, k, 0, 1, "", nm, 0);
    }
    kb_reset();
    kb_shot(&s, dir, 7, 0, 0, "", "chooser", 1);
    for (int k = 0; k < kb_count(); k++) {
        if (!strcmp(kb_en(k), L("Urdu"))) kb_typed(&s, dir, k, "ا ر د و ا ی ک ز ب ا ن ہ ے", "t-ur");
        if (!strcmp(kb_en(k), "Hindi, Marathi")) kb_typed(&s, dir, k, "न म स ् त े", "t-hi");
        if (!strcmp(kb_en(k), L("Arabic"))) kb_typed(&s, dir, k, "ك ت ا ب", "t-ar");
        if (!strcmp(kb_en(k), L("Korean"))) kb_typed(&s, dir, k, "ㅎ ㅏ ㄴ ㄱ ㅡ ㄹ", "t-ko");
        if (!strcmp(kb_en(k), "Japanese, romaji")) kb_typed(&s, dir, k, "k y o u h a", "t-ja");
    }
    kb_typed(&s, dir, 8, "n i h a o", "t-zh");
    kb_reset();
    return 0;
}

#ifndef INK_VERSION
#define INK_VERSION "dev"
#endif
int main(int argc, char **argv) {
    if (argc >= 3 && !strcmp(argv[1], "keyboards")) return render_keyboards(argv[2]);
    if (argc >= 3 && !strcmp(argv[1], "scripts")) return render_scripts(argv[2]);
    if (argc >= 4 && !strcmp(argv[1], "text")) return render_text(argv[2], argv[3], argc > 4 ? atoi(argv[4]) : 2, argc > 5 ? atoi(argv[5]) : 0);
    if (argc>3 && !strcmp(argv[1],"book")) return book_mode(argc,argv);
    if (argc>2 && !strcmp(argv[1],"width")) {        /* uitest width <text>...: in the small and the UI face, in pixels */
        for (int i = 2; i < argc; i++) {
            ink_font_select(FACE_SMALL); int ws = text_width(argv[i]);
            ink_font_select(FACE_UI); printf("%4d %4d  %s\n", ws, text_width(argv[i]), argv[i]);
        }
        return 0;
    }
    if (argc==5 && !strcmp(argv[1],"cover")) return epub_cover(argv[2],argv[3],argv[4]);
    const char *dir = argv[1];
    if (argc<3) { fprintf(stderr,"usage: uitest <directory> <book.txt>\n"); return 1; }
    if (getenv("COLORFUL")) ui_set_colorful(1);
    /* INK_UI_LANG=de: every screen in that language, to see what doesn't fit */
    int lang = ui_lang_find(getenv("INK_UI_LANG"));
    if (lang > 0) ui_set_lang(lang);
    buf = malloc(sizeof(uint32_t) * UI_W * UI_H);
    surf_init(&S, UI_W, UI_H, buf, UI_W);
    UiStatus st = { 87, 0, 1, 0, "21:42" };
    ink_font_select(2);

    {
        UiRow view[] = {
            {ICO_LIST,L("View"),L("List"),0}, {ICO_BOOK,L("All books"),"",1},
            {ICO_BOOK,L("Unread"),"",1}, {ICO_BOOK,L("Reading"),"",1}, {ICO_CHECK,L("Finished"),"",1},
            {ICO_CHECK,L("Favourites"),"",1}, {ICO_CLOCK,L("History"),"",1}, {ICO_LIST,L("Collections"),"",1},
            {ICO_REFRESH,L("Clear filters"),"",0}
        };
        clear(); ui_settings(&S,L("Library options"),L("Hold a book to organise it"),view,9,L("Back to library"),&st);
        save(dir,"library_options");
        UiTocRow groups[]={{"Classics",4},{L("History"),2},{"Travel",0}};
        clear(); ui_results(&S,L("Collections"),L("Books in each collection"),groups,3,0,L("Library options"),"",&st);
        save(dir,"collections");
        ui_set_lang(ui_lang_find("pt-PT"));
        view[0].value=ui_label("List");
        clear(); ui_settings(&S,ui_label("Library options"),ui_label("Hold a book to organise it"),view,9,L("Back to library"),&st);
        save(dir,"library_pt");
        ui_set_lang(lang > 0 ? lang : 0);
        UiRow details[] = {
            {ICO_BOOK,L("Open"),"EPUB  1.2 MB",1}, {ICO_LIST,L("Notes & bookmarks"),"3",1}, {ICO_CHECK,L("Favourite"),L("Yes"),0},
            {ICO_BOOK,L("Status"),L("Reading"),0}, {ICO_LIST,L("Collection"),"Classics",1},
            {ICO_LIST,L("Show collection"),"",1}, {ICO_INFO,L("Publisher"),"Project Gutenberg",0},
            {ICO_INFO,L("Series"),"",0}, {ICO_INFO,L("Language"),"en",0},
            {ICO_BOOK,L("Synopsis"),"",1}, {ICO_TRASH,L("Delete book"),"",1}
        };
        clear(); ui_settings(&S,"Pride and Prejudice","Jane Austen",details,11,L("Back to library"),&st);
        save(dir,"details");
        clear(); ui_explain(&S,L("Synopsis"),"Pride and Prejudice","Elizabeth Bennet meets the proud Mr Darcy at a country ball.",&st);
        save(dir,"synopsis");
        clear(); ui_home(&S,3,0,1,&st);
        ui_book_row(&S,0,"Pride and Prejudice","Jane Austen","Reading  27%",1);
        ui_book_row(&S,1,"The Time Machine","H. G. Wells","Unread  0%",0);
        ui_book_row(&S,2,"Moby-Dick","Herman Melville","Finished  100%",0);
        save(dir,"library_list");
        clear(); ui_goto(&S,L("Go to page"),5,26,0,0,-1,0,"10 min left in book",1,0,0);
        save(dir,"fixed_controls");
    }
    clear(); ui_home(&S, 0, 0, 1, &st); save(dir,"home_empty");
    /* home */
    clear();
    st.syncing = getenv("SYNCING") != 0;
    ui_home(&S, 33, 1, 6, &st);
    st.syncing = 0;
    const char *ttl[] = {"Alice's Adventures in Wonderland","Pride and Prejudice","Moby-Dick","Dracula","Frankenstein","The Strange Case of Dr. Jekyll and Mr. Hyde"};
    for (int i = 0; i < 6; i++) {
        int w=0,h=0; unsigned char *rgb = (i+3 < argc && i != 5) ? ppm(argv[i+3],&w,&h) : 0;
        ui_cover(&S, i, rgb, w, h, i==0?420:(i==1?90:(i==4?1000:-1)), ttl[i], "Robert Louis Stevenson");
        free(rgb);
    }
    save(dir,"home");
    Surface base = S;
    uint32_t *copy = malloc(sizeof(uint32_t)*UI_W*UI_H);
    memcpy(copy, buf, sizeof(uint32_t)*UI_W*UI_H);
    ui_menu(&S, L("Menu"), MENU_HOME, 0); save(dir,"home_menu");
    memcpy(buf, copy, sizeof(uint32_t)*UI_W*UI_H);
    ui_dialog(&S,L("Connect to computer?"),L("Your books can't be read here while the Kobo is connected."),L("Not now"),L("Connect")); save(dir,"dialog");
    memcpy(buf, copy, sizeof(uint32_t)*UI_W*UI_H); ui_dialog(&S,L("Low battery"),L("Please connect your Kobo to power."),"",L("OK")); save(dir,"battery_low");
    memcpy(buf, copy, sizeof(uint32_t)*UI_W*UI_H); ui_dialog(&S,L("Low battery"),L("Connect power now. ink will shut down in 30 seconds."),"",L("OK")); save(dir,"battery_critical");
    { UiRow r[11]; for (int i = 0; i < 11; i++) r[i] = (UiRow){ UI_ICON_NONE, LICENSES[i].name, LICENSES[i].kind, 1 };
      clear(); ui_settings(&S,L("Licences"),"The open-source work ink is built on",r,11,"Back to About  \xB7  page 1 of 2",&st); save(dir,"lic_list");
      for (int k = 0; k < 2; k++) { int which = k ? 3 : 0, face = ink_font_current(); ink_font_select(0); Layout LL; layout_set_justify(0);
        layout_build(&LL, LICENSES[which].text, UI_W - 2 * UI_MX, UI_FOOT_Y - UI_LIST_Y - 24, ink_font_px() * 135 / 100);
        clear(); ui_license(&S,&LL,0,LICENSES[which].name,"Page 1 of 3",&st); layout_free(&LL); layout_set_justify(1); ink_font_select(face); save(dir,k?"lic_page2":"lic_page"); } }
    clear(); ui_book_ai(&S,"Alice's Adventures in Wonderland",0,0,L("Bulgarian"),&st); save(dir,"book_ai");
    clear(); ui_book_ai(&S,"Alice's Adventures in Wonderland",L("Needs an API key"),0,L("Serbian (Cyrillic)"),&st); save(dir,"book_ai_key");
    clear(); ui_book_ai(&S,"Alice's Adventures in Wonderland",0,1,L("Portuguese"),&st); save(dir,"book_ai_on");
    memcpy(buf, copy, sizeof(uint32_t)*UI_W*UI_H); ui_dialog(&S,L("Translate pages"),L("This sends passages from your book to the provider you chose, using your key. Only use it on public-domain books or documents you have the right to use this way."),L("Not now"),L("*Send")); save(dir,"dialog_send");
    memcpy(buf, copy, sizeof(uint32_t)*UI_W*UI_H); ui_dialog(&S,L("Catch me up"),"This sends passages from your book to the provider you chose, using your key. Only use it on public-domain books or documents you have the right to use this way. It covers all 312 pages you've read, about 96,000 tokens, and nothing past this page.",L("Not now"),L("*Send")); save(dir,"dialog_send2");
    (void)base;

    /* reader */
    clear();
    size_t n=0; char *txt=0;
    { FILE *f=fopen(argv[2],"rb"); if(f){fseek(f,0,SEEK_END);n=ftell(f);fseek(f,0,SEEK_SET);txt=malloc(n+1);fread(txt,1,n,f);txt[n]=0;fclose(f);} }
    Layout L; memset(&L,0,sizeof L);
    int lh = ink_font_px()*3/2;
    layout_build(&L, txt?txt:"No text", UI_W-2*UI_READ_MX, UI_H-UI_READ_T-UI_READ_B, lh);
    ui_reader(&S,&L,3,"Alice's Adventures in Wonderland",0,0,3,layout_page_count(&L),0); save(dir,"reader");
    memcpy(copy, buf, sizeof(uint32_t)*UI_W*UI_H);
    ui_menu(&S,"Alice's Adventures in Wonderland",0,1); save(dir,"reader_menu");
    memcpy(buf, copy, sizeof(uint32_t)*UI_W*UI_H);
    { int marks[]={0,40,120,210,330,420,560,700,810,930}; ui_goto(&S,"Chapter 7. A Mad Tea-Party",48,321,marks,10,4,1,"12 min left in chapter",0,0,0); save(dir,"goto"); }
    clear();
    { UiTocRow r[30]; char tt[30][48]; for(int i=0;i<30;i++){snprintf(tt[i],48,"Chapter %d: A Rather Fine Title",i+1); r[i].title=tt[i]; r[i].page=i*11;}
      ui_toc(&S,"Alice's Adventures in Wonderland",r,30,10,14,0,3,&st); save(dir,"toc"); }
    memcpy(buf, copy, sizeof(uint32_t)*UI_W*UI_H);
{ memcpy(buf, copy, sizeof(uint32_t)*UI_W*UI_H); ui_text_sheet(&S,"Size 3 of 6",400,6,"Literata",L("Normal"),L("Normal"),L("Regular"),L("On"),L("On")); save(dir,"text_tr");
      memcpy(buf, copy, sizeof(uint32_t)*UI_W*UI_H); ui_card(&S,"curious","(adj.) eager to know or learn something",L("Highlight"),L("Add note"),"Explain",L("Select paragraph")); save(dir,"card");
      memcpy(buf, copy, sizeof(uint32_t)*UI_W*UI_H);
      clear(); ui_reader(&S,&L,3,"Alice's Adventures in Wonderland",0,0,3,layout_page_count(&L),L("Portuguese")); save(dir,"reader_chip");
      if (L.nlines>66) { LayoutMark lm[2]={{L.line_off[60],60,UI_RGB(0xFF,0xEC,0x8C)},{L.line_off[66],90,UI_RGB(0xBF,0xE6,0xD2)}}; layout_set_marks(lm,2); clear(); ui_reader(&S,&L,3,"Alice's Adventures in Wonderland",0,0,3,layout_page_count(&L),0); layout_set_marks(0,0); save(dir,"reader_marks"); }
      UiStatus e=st; clear(); ui_explain(&S,L("Language help"),"Curiouser and curiouser!","Alice is so surprised that she forgets her grammar. The correct form is \x93more and more curious\x94.\n\nCarroll uses the slip to show how strange Wonderland already feels to her, and the phrase has since become a common English saying.",&e); save(dir,"explain");
      memcpy(buf, copy, sizeof(uint32_t)*UI_W*UI_H); }
    ui_light(&S,38,4,0); save(dir,"light_manual");
    memcpy(buf, copy, sizeof(uint32_t)*UI_W*UI_H);
    ui_light(&S,38,8,1); save(dir,"light_auto");
    memcpy(buf, copy, sizeof(uint32_t)*UI_W*UI_H);
    ui_slider(&S,L("Text size"),"Size 3 of 6",400,6,ICO_FONT,ICO_FONT); save(dir,"slider_font");

    /* settings */
    clear();
    if (getenv("OFFLINE")) st.wifi = 0;
    UiRow r[] = {{ICO_WIFI,L("Wi-Fi"),"Home network",1},{ICO_BOOK,L("Book sync"),"Up to date",1},{ICO_BRIGHT,L("Light"),"38%",1},{ICO_FONT,L("Text size"),"3 of 6",1},{ICO_BRIGHT,L("Colourful mode"),ui_colorful()?L("On"):L("Off"),0},{ICO_INFO,"AI translation","Key set",1},
      {ICO_USB,L("USB storage"),"",1},{ICO_TARGET,L("Calibrate touch"),"",1},{ICO_MOON,L("Sleep"),"",0},{ICO_POWER,L("Restart or power off"),"",0}};
    ui_settings(&S,L("Settings"),0,r,10,"11.5 GB free   \xB7   33 books   \xB7   ink " INK_VERSION "",&st); save(dir,"settings");
    clear();
    {   /* the interface language list, at the page with the current language, as SC_UILANG draws it */
        enum { PER = 9 };
        int first = ui_lang() / PER * PER, nl = 0;
        UiRow lr[PER];
        for (int i = first; i < ui_lang_count() && nl < PER; i++, nl++)
            lr[nl] = (UiRow){ i == ui_lang() ? ICO_CHECK : UI_ICON_NONE, ui_lang_name(i), "", 0 };
        char foot[160];
        snprintf(foot, sizeof foot, L("Back to General  \xB7  page %d of %d"), first / PER + 1, (ui_lang_count() + PER - 1) / PER);
        ui_settings(&S, L("Language"), L("Swipe for more."), lr, nl, foot, &st); save(dir, "uilang");
    }
    clear();
    UiRow rs[]={{ICO_LIST,L("Server"),"calibre.home.lan",1},{ICO_INFO,L("Username"),"reader",1},{ICO_LOCK,L("Password"),L("Set"),1},{ICO_REFRESH,L("Sync now"),"",0}};
    ui_settings(&S,L("Book sync"),"Downloading 3 of 12: Dracula",rs,4,"Checks every hour on Wi-Fi",&st); save(dir,"opds");

    clear();
    UiRow rd[]={{ICO_BOLT,L("Battery"),"87%, using 42 mA",0},{ICO_BATTERY,L("Voltage"),"4.19 V",0},{ICO_BATTERY,L("Battery health"),"100%, 1429 of 1430 mAh",0},{ICO_INFO,L("Temperature"),"Battery 39\xB0  \xB7  CPU 37\xB0",0},{ICO_REFRESH,L("Full refresh"),"Every 8 pages",0},{ICO_MOON,L("Wake history"),"",1},{ICO_TARGET,L("Calibrate touch"),"",1}};
    ui_settings(&S,L("Device"),L("Live readings from the hardware"),rd,7,L("Back to Settings"),&st); save(dir,"device");
    { clear(); UiRow rq[]={{ICO_CLOCK,L("Today"),"1 h 12 min  \xB7  142 pages",0},{ICO_CLOCK,L("Last 7 days"),"4 h 3 min  \xB7  480 pages",0},{ICO_CLOCK,L("All time"),"31 h 20 min  \xB7  3120 pages",0},
        {ICO_LIST,L("Days reading"),"28",0},{ICO_CHECK,L("Books finished"),"3",0},{ICO_BOOK,L("Books in progress"),"5",0},{ICO_TRASH,L("Clear reading stats"),"",0}};
      ui_settings(&S,L("Reading stats"),L("Counted as you turn pages"),rq,7,L("Back to Settings"),&st); save(dir,"stats");
      ui_dialog(&S,L("Clear reading stats?"),L("This deletes your reading time and pages for every day. Your books and places are kept."),L("Cancel"),L("Clear")); save(dir,"stats_clear"); }
    clear(); { Layout LT; ink_font_select(2); int line_h=ink_font_px()*3/2; layout_build(&LT,"The river ran slowly past the old mill, and nobody spoke of it.\n",UI_W-2*UI_READ_MX,UI_H-UI_READ_T-UI_READ_B,line_h); ui_reader(&S,&LT,0,"A Translated Book",0,0,41,-810,L("German")); save(dir,"reader_tr"); layout_free(&LT); }
    clear();
    UiRow ra[]={{UI_LOGO_CLAUDE,L("Claude model"),"Claude Haiku 5.5",1},{UI_LOGO_OPENAI,L("OpenAI model"),"GPT-6 Luna",1},{ICO_CHECK,L("Use"),"Claude",0},{ICO_LOCK,L("Claude key"),L("Set"),0},{ICO_LOCK,L("OpenAI key"),L("Set"),0}};
    ui_settings(&S,L("AI"),"Reading with Claude Haiku 5.5",ra,5,L("Back to Settings"),&st); save(dir,"ai");
    clear();
    UiRow rp[]={{UI_LOGO_CLAUDE,"Claude Haiku 5.5",L("Recommended, selected"),0},{UI_LOGO_CLAUDE,"Claude Sonnet 5.5",L("Lovely, likely overkill"),0},{UI_LOGO_CLAUDE,"Claude Opus 5.5",L("Superb, likely overkill"),0},{UI_LOGO_CLAUDE,"Claude Fable 5.1",L("A luxury for most books"),0},{ICO_BOLT,L("Effort"),"Auto: High",0}};
    ui_settings(&S,"Claude",L("The first is the cheapest, and all most books need."),rp,5,L("Back to AI"),&st); save(dir,"ai_pick");
    clear();
    UiTocRow rr[]={{"\x85" "the river ran slowly past the old mill, and nobody spoke of it again that winter",41},{"The river was already high when they came down from the hills",102},{"\x85" "a river of names, every one of them known to her",377}};
    ui_results(&S,L("Search"),"3 matches for \x93" "river\x94",rr,3,0,L("Back to reading"),"Nothing found.",&st); save(dir,"results");
    clear(); ui_home_filter("3 of 47 match"); ui_home(&S,3,0,1,&st); ui_home_filter(0); save(dir,"home_filter");
    { static const char *const so[4]={"Recent","Title","Author","Progress"}; clear(); ui_home(&S,6,0,2,&st); ui_lib_search(&S,"immu",so,4,1,0,0,0); save(dir,"lib_search"); clear(); ui_home(&S,6,0,2,&st); ui_lib_search(&S,"",so,4,0,0,0,0); save(dir,"lib_search0"); }
    clear(); ui_text_sheet(&S,"Size 3 of 6",400,6,"Inter Regular",L("Normal"),L("Wide"),L("Medium"),L("Off"),L("On")); save(dir,"text_sheet");
    /* wifi */
    clear();
    UiNet nets[]={{"Home network",-48,1,1,0},{"Cassini",-60,1,0,1},{"Hallway",-71,1,0,0},{"Caf\xE9 Central Free",-80,0,0,0},{"A Very Long Network Name That Definitely Will Not Fit On One Row",-85,1,0,0}};
    ui_wifi(&S,nets,5,1,"Connected to Home network  \xB7  192.168.1.50",0,&st); save(dir,"wifi");
    clear(); { UiStatus off=st; off.wifi=0; ui_wifi(&S,nets,5,0,L("Off"),L("Wi-Fi is off."),&off); save(dir,"wifi_off"); }

    /* password */
    clear(); ui_password(&S,L("Password for"),"Cassini","correcthorse",0,0,0,"",0); save(dir,"password");
    clear(); ui_password(&S,L("Password for"),"Cassini","correct",1,0,0,"A Wi-Fi password has at least 8 characters.",1); save(dir,"password_shift");
    clear(); ui_password(&S,L("Password for"),"Cassini","p@ss",0,0,1,"",-1); save(dir,"password_sym"); clear(); ui_password(&S,L("Catalogue address"),L("Book sync"),"http://calibre.home.lan:8083/opds",0,0,2,"",-1); save(dir,"password_sym2");
    clear(); ui_password(&S,L("Password for"),"Caf\xC3\xA9","caf\xC3\xA9 \xE2\x82\xAC",0,0,3,"",1); save(dir,"acc1");
    clear(); ui_password(&S,L("Password for"),"Caf\xC3\xA9","caf\xC3\xA9",1,0,4,"",0); save(dir,"acc2");

    /* messages */
    ui_message(&S,ICO_BOOK,L("Opening"),"Alice's Adventures in Wonderland"); save(dir,"message");
    ui_usb(&S,L("You can copy books across now. Eject the Kobo on your computer, then tap Done or unplug the cable.")); save(dir,"usb");
    { int w=0,h=0; unsigned char *rgb = argc>3?ppm(argv[3],&w,&h):0; ui_sleep(&S,rgb,w,h); free(rgb); save(dir,"sleep"); }
    return 0;
}
