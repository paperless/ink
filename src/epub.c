/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "epub.h"
#include "opds.h"
#include "image.h"
#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/stat.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/resource.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif


/* unzip gets no more than this for one file, whatever an archive claims */
#define FILE_MAX   (512LL * 1024 * 1024)
#define MEMBER_MAX (64LL * 1024 * 1024)
#define TOTAL_MAX  (1024LL * 1024 * 1024)

/* A book controls what unzip does, so bound it: a file size, CPU time, and it dies with its parent, because
 * the alarm that stops a slow extraction only reaches ink. With out, stdout goes to that file. */
static int run_to(const char *const argv[], const char *out, long long maxfile) {
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
#ifdef __linux__
        prctl(PR_SET_PDEATHSIG, SIGKILL);
#endif
        struct rlimit fs = { (rlim_t)maxfile, (rlim_t)maxfile }, cpu = { 280, 290 };
        setrlimit(RLIMIT_FSIZE, &fs);
        setrlimit(RLIMIT_CPU, &cpu);
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) { dup2(dn, 0); dup2(dn, 1); dup2(dn, 2); }
        if (out) {
            int fd = open(out, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
            if (fd < 0) _exit(127);
            dup2(fd, 1);
        }
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    int st = 0;
    waitpid(p, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}
static int run(const char *const argv[]) { return run_to(argv, 0, FILE_MAX); }

static unsigned rd16(const unsigned char *b) { return b[0] | (unsigned)b[1] << 8; }
static unsigned rd32(const unsigned char *b) { return rd16(b) | (unsigned)rd16(b + 2) << 16; }

/* Reads the archive's directory, without unpacking it. A book has no business holding a symbolic link: extracted on a
 * filesystem that keeps them, one can send a later file anywhere. Nor one that unpacks to more than a book could. */
int epub_zip_check(const char *path) {
    int bad = -1;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    unsigned char *tail = 0, *cd = 0;
    if (fseek(f, 0, SEEK_END)) goto out;
    long sz = ftell(f);
    if (sz < 22) goto out;
    long tl = sz < 65557 ? sz : 65557;
    tail = malloc((size_t)tl);
    if (!tail || fseek(f, sz - tl, SEEK_SET) || fread(tail, 1, (size_t)tl, f) != (size_t)tl) goto out;
    long e = -1;
    for (long i = tl - 22; i >= 0; i--)
        if (rd32(tail + i) == 0x06054b50 && i + 22 + (long)rd16(tail + i + 20) <= tl) { e = i; break; }
    if (e < 0) goto out;
    unsigned count = rd16(tail + e + 10);
    unsigned long cdsize = rd32(tail + e + 12);
    if (count == 0xFFFF || cdsize > 16UL * 1024 * 1024) goto out;     /* ZIP64: far bigger than any book */
    long cdpos = sz - tl + e - (long)cdsize;
    if (cdpos < 0) goto out;
    cd = malloc(cdsize + 1);
    if (!cd || fseek(f, cdpos, SEEK_SET) || fread(cd, 1, cdsize, f) != cdsize) goto out;
    unsigned long long total = 0;
    size_t o = 0;
    for (unsigned n = 0; n < count; n++) {
        if (o + 46 > cdsize || rd32(cd + o) != 0x02014b50) goto out;
        total += rd32(cd + o + 24);
        if (total > (unsigned long long)TOTAL_MAX) goto out;
        if (((rd32(cd + o + 38) >> 16) & 0170000) == 0120000) goto out;
        size_t len=rd16(cd+o+28), next=o+46+len+rd16(cd+o+30)+rd16(cd+o+32);
        if (!len || next>cdsize) goto out;
        const unsigned char *name=cd+o+46;
        if (*name=='/' || memchr(name,0,len) || memchr(name,'\\',len)) goto out;
        for (size_t j=0;j+1<len;j++) if ((!j || name[j-1]=='/') && name[j]=='.' &&
                name[j+1]=='.' && (j+2==len || name[j+2]=='/')) goto out;
        o=next;
    }
    bad = 0;
out:
    free(tail); free(cd);
    fclose(f);
    return bad;
}

static char *slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz < 0 || sz > 64 * 1024 * 1024) { fclose(f); return 0; }
    char *b = malloc((size_t)sz + 1);
    size_t g = b ? fread(b, 1, (size_t)sz, f) : 0;
    if (b) b[g] = 0;
    fclose(f);
    if (n) *n = g;
    return b;
}

/* %20 -> space, in place */
static void url_decode(char *s) {
    char *w = s;
    for (; *s; s++) {
        if (s[0] == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
            char hx[3] = { s[1], s[2], 0 };
            *w++ = (char)strtol(hx, 0, 16);
            s += 2;
        } else *w++ = *s;
    }
    *w = 0;
}

/* dir + href -> a path relative to the archive root. 0 if it would leave the root. */
static int join_path(const char *dir, const char *href, char *out, size_t n) {
    char tmp[1200];
    if (!href || !*href) return 0;
    if (href[0] == '/' || strstr(href, "://")) return 0;
    int size = snprintf(tmp, sizeof tmp, "%s%s", dir, href);
    if (size < 0 || (size_t)size >= sizeof tmp) return 0;
    tmp[strcspn(tmp, "#?")] = 0;
    url_decode(tmp);
    if (*tmp == '/' || strchr(tmp, '\\')) return 0;
    size_t w = 0;
    out[0] = 0;
    char *save = 0;
    for (char *seg = strtok_r(tmp, "/", &save); seg; seg = strtok_r(0, "/", &save)) {
        if (!strcmp(seg, ".")) continue;
        if (!strcmp(seg, "..")) {
            if (!w) return 0;
            w--;
            while (w > 0 && out[w - 1] != '/') w--;
            out[w] = 0;
            continue;
        }
        size_t l = strlen(seg);
        if (w + l + 2 >= n) return 0;
        memcpy(out + w, seg, l);
        w += l;
        out[w++] = '/';
        out[w] = 0;
    }
    if (!w) return 0;
    out[w - 1] = 0;
    return 1;
}

static void dir_of(const char *path, char *dir, size_t n) {
    const char *sl = strrchr(path, '/');
    if (sl) snprintf(dir, n, "%.*s", (int)(sl - path + 1), path);
    else dir[0] = 0;
}

/* ---- tags ---- */

typedef struct { const char *name; size_t nl; const char *body; size_t bl; int closing; } Tag;

/* Step to the next tag at or after p. *text_end marks where the text before it ends. */
static const char *next_tag(const char *p, Tag *t, const char **text_end) {
    for (;;) {
        const char *lt = ink_scan(p, '<');
        if (!lt) { *text_end = p + strlen(p); return 0; }
        *text_end = lt;
        if (!strncmp(lt, "<!--", 4)) {
            const char *q = ink_scan_str(lt, "-->");
            if (!q) { return 0; }
            /* a comment splits text; treat it as an empty tag */
            t->name = ""; t->nl = 0; t->body = q; t->bl = 0; t->closing = 0;
            return q + 3;
        }
        if (!strncmp(lt, "<![CDATA[", 9)) {
            /* keep as text: xml_text understands it */
            const char *q = ink_scan_str(lt, "]]>");
            if (!q) return 0;
            p = q + 3;
            continue;
        }
        const char *gt = ink_scan(lt, '>');
        if (!gt) return 0;
        if (lt[1] == '?' || lt[1] == '!') {
            t->name = ""; t->nl = 0; t->body = gt; t->bl = 0; t->closing = 0;
            return gt + 1;
        }
        t->closing = lt[1] == '/';
        const char *nm = lt + 1 + t->closing, *ne = nm;
        while (ne < gt && !isspace((unsigned char)*ne) && *ne != '/') ne++;
        const char *colon = memchr(nm, ':', (size_t)(ne - nm));
        if (colon) nm = colon + 1;
        t->name = nm; t->nl = (size_t)(ne - nm);
        t->body = ne; t->bl = (size_t)(gt - ne);
        return gt + 1;
    }
}

static int is(const Tag *t, const char *n) {
    size_t l = strlen(n);
    return t->nl == l && !strncasecmp(t->name, n, l);
}

static int is_block(const Tag *t) {
    static const char *const B[] = { "p","div","li","ul","ol","blockquote","tr","table","section",
        "article","aside","figure","figcaption","header","footer","dt","dd","dl","pre","center","body","td","th","main","nav","address",0 };
    for (int i = 0; B[i]; i++) if (is(t, B[i])) return 1;
    return 0;
}

/* ---- manifest + contents ---- */

typedef struct { char *id, *href, *props, *media; } Item;
typedef struct { char *path, *anchor, *title; int done; } TocE;

typedef struct {
    FILE *out;
    const char *work, *imgdir;
    TocE *toc; int ntoc;
    char **imgs; int *img_w, *img_h; int nimg;
    char *para; size_t plen, pcap;
    int heading;   /* 0, 2 or 4 */
} Ctx;

static void para_add(Ctx *c, const char *s, size_t n) {
    if (c->plen + n + 2 > c->pcap) {
        size_t nc = (c->plen + n + 2) * 2;
        char *np = realloc(c->para, nc);
        if (!np) return;
        c->para = np; c->pcap = nc;
    }
    memcpy(c->para + c->plen, s, n);
    c->plen += n;
    c->para[c->plen] = 0;
}

/* Collapse whitespace and write out the pending block. */
static void flush_para(Ctx *c) {
    if (!c->plen) return;
    char *r = c->para, *w = c->para;
    int sp = 1;
    for (; *r; r++) {
        unsigned char ch = (unsigned char)*r;
        if (isspace(ch)) { if (!sp) *w++ = ' '; sp = 1; }
        else { *w++ = *r; sp = 0; }
    }
    while (w > c->para && w[-1] == ' ') w--;
    *w = 0;
    if (w > c->para) {
        if (c->heading) fputc(c->heading, c->out);
        fputs(c->para, c->out);
        fputc('\n', c->out);
    }
    c->plen = 0;
    c->para[0] = 0;
}

static int copy_file(const char *from, const char *to) {
    FILE *a = fopen(from, "rb");
    if (!a) return 0;
    FILE *b = fopen(to, "wb");
    if (!b) { fclose(a); return 0; }
    char buf[65536];
    size_t n;
    int ok = 1;
    while ((n = fread(buf, 1, sizeof buf, a)) > 0) if (fwrite(buf, 1, n, b) != n) { ok = 0; break; }
    fclose(a);
    if (fclose(b)) ok = 0;
    return ok;
}

static void emit_image(Ctx *c, const char *rel) {
    int n = -1;
    for (int i = 0; i < c->nimg; i++) if (!strcmp(c->imgs[i], rel)) { n = i; break; }
    if (n < 0) {
        char src[1600], dst[1000];
        snprintf(src, sizeof src, "%s/%s", c->work, rel);
        int w = 0, h = 0;
        if (!img_info(src, &w, &h) || w < 24 || h < 24) return;   /* svg, spacer pixels */
        snprintf(dst, sizeof dst, "%s/%d.img", c->imgdir, c->nimg);
        if (!copy_file(src, dst)) return;
        char **ni = realloc(c->imgs, sizeof(char *) * (c->nimg + 1));
        int *nw = realloc(c->img_w, sizeof(int) * (c->nimg + 1));
        int *nh = realloc(c->img_h, sizeof(int) * (c->nimg + 1));
        if (ni) c->imgs = ni;
        if (nw) c->img_w = nw;
        if (nh) c->img_h = nh;
        if (!ni || !nw || !nh) return;
        n = c->nimg++;
        c->imgs[n] = strdup(rel); c->img_w[n] = w; c->img_h[n] = h;
    }
    flush_para(c);
    fprintf(c->out, "\x01%d %d %d\n", n, c->img_w[n], c->img_h[n]);
}

static void emit_toc(Ctx *c, TocE *e) {
    if (e->done) return;
    e->done = 1;
    int h = c->heading;
    c->heading = 0;
    flush_para(c);
    c->heading = h;
    if (e->title && *e->title) fprintf(c->out, "\x03%s\n", e->title);
}

static void html_entities_add(Ctx *c, const char *s, size_t n) {
    /* HTML names an XML decoder doesn't know */
    static const struct { const char *e, *u; } M[] = {
        {"&nbsp;","\xC2\xA0"},{"&mdash;","\xE2\x80\x94"},{"&ndash;","\xE2\x80\x93"},
        {"&hellip;","\xE2\x80\xA6"},{"&rsquo;","\xE2\x80\x99"},{"&lsquo;","\xE2\x80\x98"},
        {"&ldquo;","\xE2\x80\x9C"},{"&rdquo;","\xE2\x80\x9D"},{"&copy;","\xC2\xA9"},
        {"&eacute;","\xC3\xA9"},{"&egrave;","\xC3\xA8"},{"&aacute;","\xC3\xA1"},{"&iacute;","\xC3\xAD"},
        {"&oacute;","\xC3\xB3"},{"&uacute;","\xC3\xBA"},{"&ccedil;","\xC3\xA7"},{"&ntilde;","\xC3\xB1"},
        {"&atilde;","\xC3\xA3"},{"&otilde;","\xC3\xB5"},{"&auml;","\xC3\xA4"},{"&ouml;","\xC3\xB6"},{"&uuml;","\xC3\xBC"},
        {"&times;","\xC3\x97"},{"&middot;","\xC2\xB7"},{"&bull;","\xE2\x80\xA2"},{0,0}};
    char *tmp = malloc(n + 1);
    if (!tmp) return;
    size_t w = 0;
    for (size_t i = 0; i < n; ) {
        int hit = 0;
        if (s[i] == '&')
            for (int k = 0; M[k].e; k++) {
                size_t l = strlen(M[k].e);
                if (n - i >= l && !strncmp(s + i, M[k].e, l)) {
                    size_t ul = strlen(M[k].u);
                    if (ul <= l) { memcpy(tmp + w, M[k].u, ul); w += ul; i += l; hit = 1; }
                    break;
                }
            }
        if (!hit) tmp[w++] = s[i++];
    }
    tmp[w] = 0;
    /* keep edge spaces: "a <b>b</b> c" must not fuse */
    int lead = w && isspace((unsigned char)tmp[0]);
    int trail = w && isspace((unsigned char)tmp[w - 1]);
    char *dec = opds_xml_text(tmp, w);
    free(tmp);
    if (!dec) return;
    /* Only the extractor can introduce inline and block controls. */
    for (char *p = dec; *p; p++) if ((unsigned char)*p < 32) *p = ' ';
    if (lead) para_add(c, " ", 1);
    para_add(c, dec, strlen(dec));
    if (trail && *dec) para_add(c, " ", 1);
    free(dec);
}

/* Names live only during extraction. The renderer follows local targets by ID. */
static void reference(Ctx *c, int kind, const char *path, const char *id) {
    unsigned long long h=14695981039346656037ULL;
    for (const char *p=path; *p; p++) h=(h^(unsigned char)*p)*1099511628211ULL;
    h=(h^35)*1099511628211ULL;
    if (id) for (const char *p=id; *p; p++) h=(h^(unsigned char)*p)*1099511628211ULL;
    char tag[18];
    snprintf(tag,sizeof tag,"%c%016llx",kind,h);
    para_add(c,tag,17);
}

static void process_html(Ctx *c, const char *rel) {
    char path[1600], dir[1200];
    snprintf(path, sizeof path, "%s/%s", c->work, rel);
    dir_of(rel, dir, sizeof dir);
    char *h = slurp(path, 0);
    if (!h) return;

    for (int i = 0; i < c->ntoc; i++)
        if (!c->toc[i].anchor && !strcmp(c->toc[i].path, rel)) emit_toc(c, &c->toc[i]);

    reference(c,14,rel,NULL);
    const char *p = h;
    int skip = 0;   /* inside head/style/script */
    for (;;) {
        Tag t; const char *te = 0;
        const char *nx = next_tag(p, &t, &te);
        if (!skip && te > p) html_entities_add(c, p, (size_t)(te - p));
        if (!nx) break;
        p = nx;
        if (!t.nl) continue;
        int self = t.bl && t.body[t.bl - 1] == '/';

        if (is(&t, "head") || is(&t, "style") || is(&t, "script") || is(&t, "title")) {
            if (self) continue;
            skip += t.closing ? -1 : 1;
            if (skip < 0) skip = 0;
            continue;
        }
        if (skip) continue;

        if (!t.closing && t.bl) {
            char *id = opds_xml_attr(t.body, t.bl, "id");
            if (id) {
                for (int i = 0; i < c->ntoc; i++)
                    if (c->toc[i].anchor && !strcmp(c->toc[i].anchor, id) && !strcmp(c->toc[i].path, rel))
                        emit_toc(c, &c->toc[i]);
                /* Kobo marks every sentence, and nothing links to those */
                if (strncmp(id,"kobo.",5)) reference(c,14,rel,id);
                free(id);
            }
        }
        if (is(&t,"b") || is(&t,"strong") || is(&t,"i") || is(&t,"em")) {
            int bold = is(&t,"b") || is(&t,"strong");
            char tag=(char)((bold ? 5 : 6) + (t.closing ? 2 : 0));
            if (!self) para_add(c,&tag,1);
        } else if (is(&t,"a") && !self) {
            if (t.closing) para_add(c,"\020",1);
            else {
                char *href=opds_xml_attr(t.body,t.bl,"href"), rp[1200];
                if (href && *href && !strchr(href,':') && *href!='/' &&
                    (*href=='#' || join_path(dir,href,rp,sizeof rp))) {
                    char *id=strchr(href,'#');
                    if (id) { id++; url_decode(id); }
                    reference(c,15,*href=='#' ? rel : rp,id);
                }
                free(href);
            }
        }
        if (t.nl == 2 && (t.name[0] == 'h' || t.name[0] == 'H') && t.name[1] >= '1' && t.name[1] <= '6') {
            flush_para(c);
            c->heading = 0;
            if (!t.closing && t.name[1] <= '4') c->heading = t.name[1] <= '2' ? 2 : 4;
            continue;
        }
        if (is(&t, "br") || is(&t, "hr")) { flush_para(c); continue; }
        if (is(&t, "img") || is(&t, "image")) {
            if (t.closing) continue;
            char *src = opds_xml_attr(t.body, t.bl, is(&t, "img") ? "src" : "href");
            if (!src && is(&t, "image")) src = opds_xml_attr(t.body, t.bl, "xlink:href");
            char rp[1200];
            if (src && join_path(dir, src, rp, sizeof rp)) emit_image(c, rp);
            free(src);
            continue;
        }
        if (is_block(&t)) {
            flush_para(c);
            if (is(&t, "li") && !t.closing) para_add(c, "\xE2\x80\xA2 ", 4);
        }
    }
    flush_para(c);
    c->heading = 0;
    /* an anchor we never met still marks a chapter */
    for (int i = 0; i < c->ntoc; i++) if (!strcmp(c->toc[i].path, rel)) emit_toc(c, &c->toc[i]);
    free(h);
}

static void toc_add(Ctx *c, const char *dir, const char *href, const char *title) {
    char rp[1200];
    if (!href || !title || !*title || !join_path(dir, href, rp, sizeof rp)) return;
    TocE *n = realloc(c->toc, sizeof(TocE) * (c->ntoc + 1));
    if (!n) return;
    c->toc = n;
    TocE *e = &c->toc[c->ntoc++];
    const char *hash = strchr(href, '#');
    e->path = strdup(rp);
    e->anchor = hash && hash[1] ? strdup(hash + 1) : 0;
    e->title = strdup(title);
    e->done = 0;
}

static void text_until(const char *p, const char *stop, char **out) {
    /* gather text up to the closing tag, dropping inner tags */
    const char *e = ink_scan_str(p, stop);
    if (!e) return;
    size_t n = (size_t)(e - p);
    char *b = malloc(n + 1);
    if (!b) return;
    size_t w = 0; int in = 0;
    for (size_t i = 0; i < n; i++) {
        if (p[i] == '<') in = 1;
        else if (p[i] == '>') in = 0;
        else if (!in) b[w++] = p[i];
    }
    b[w] = 0;
    free(*out);
    *out = opds_xml_text(b, w);
    free(b);
}

static void parse_ncx(Ctx *c, const char *rel) {
    char path[1600], dir[1200];
    snprintf(path, sizeof path, "%s/%s", c->work, rel);
    dir_of(rel, dir, sizeof dir);
    char *x = slurp(path, 0);
    if (!x) return;
    const char *p = x;
    char *title = 0;
    for (;;) {
        Tag t; const char *te;
        const char *nx = next_tag(p, &t, &te);
        if (!nx) break;
        p = nx;
        if (is(&t, "pageList") || is(&t, "navList")) break;   /* print page numbers, not chapters */
        if (t.closing) continue;
        if (is(&t, "text")) text_until(p, "</", &title);
        else if (is(&t, "content")) {
            char *src = opds_xml_attr(t.body, t.bl, "src");
            if (src) toc_add(c, dir, src, title);
            free(src);
        }
    }
    free(title); free(x);
}

static void parse_nav(Ctx *c, const char *rel) {
    char path[1600], dir[1200];
    snprintf(path, sizeof path, "%s/%s", c->work, rel);
    dir_of(rel, dir, sizeof dir);
    char *x = slurp(path, 0);
    if (!x) return;
    const char *p = x;
    int in_toc = 0;
    for (;;) {
        Tag t; const char *te;
        const char *nx = next_tag(p, &t, &te);
        if (!nx) break;
        p = nx;
        if (is(&t, "nav")) {
            if (t.closing) { if (in_toc) break; continue; }
            char *ty = opds_xml_attr(t.body, t.bl, "epub:type");
            if (!ty) ty = opds_xml_attr(t.body, t.bl, "type");
            in_toc = !ty || !strcmp(ty, "toc");
            free(ty);
        } else if (in_toc && is(&t, "a") && !t.closing) {
            char *href = opds_xml_attr(t.body, t.bl, "href"), *title = 0;
            text_until(p, "</a", &title);
            if (href) toc_add(c, dir, href, title);
            free(href); free(title);
        }
    }
    free(x);
}

int epub_extract(const char *epub, const char *out_txt, const char *imgdir, const char *workdir) {
    if (epub_zip_check(epub)) { fprintf(stderr, "epub: refused: not a safe archive\n"); return 1; }
    const char *rm[] = { "rm", "-rf", workdir, imgdir, 0 };
    run(rm);
    mkdir(workdir, 0755);
    mkdir(imgdir, 0755);
    /* -d confines it; BusyBox and Info-ZIP both strip leading ../ from members. The check above rules out links. */
    const char *uz[] = { "unzip", "-o", "-q", epub, "-d", workdir, 0 };
    if (run(uz) != 0) { fprintf(stderr, "epub: unzip failed\n"); }

    Ctx c; memset(&c, 0, sizeof c);
    c.work = workdir; c.imgdir = imgdir;
    c.pcap = 4096; c.para = malloc(c.pcap);
    if (!c.para) return 1;
    c.para[0] = 0;

    char path[1600], opf[1200] = "", opfdir[1200];
    snprintf(path, sizeof path, "%s/META-INF/container.xml", workdir);
    char *cx = slurp(path, 0);
    if (cx) {
        const char *p = cx;
        for (;;) {
            Tag t; const char *te;
            const char *nx = next_tag(p, &t, &te);
            if (!nx) break;
            p = nx;
            if (is(&t, "rootfile") && !t.closing) {
                char *fp = opds_xml_attr(t.body, t.bl, "full-path");
                if (fp) { if (!join_path("", fp, opf, sizeof opf)) opf[0]=0; free(fp); }
                break;
            }
        }
        free(cx);
    }
    if (!opf[0]) { fprintf(stderr, "epub: no OPF\n"); goto bad; }
    dir_of(opf, opfdir, sizeof opfdir);
    snprintf(path, sizeof path, "%s/%s", workdir, opf);
    char *ox = slurp(path, 0);
    if (!ox) { fprintf(stderr, "epub: can't read OPF\n"); goto bad; }

    Item *items = 0; int ni = 0;
    char **spine = 0; int ns = 0;
    char *toc_id = 0;
    {
        const char *p = ox;
        for (;;) {
            Tag t; const char *te;
            const char *nx = next_tag(p, &t, &te);
            if (!nx) break;
            p = nx;
            if (t.closing) continue;
            if (is(&t, "item")) {
                Item *n = realloc(items, sizeof(Item) * (ni + 1));
                if (!n) break;
                items = n;
                Item *i = &items[ni++];
                i->id = opds_xml_attr(t.body, t.bl, "id");
                i->href = opds_xml_attr(t.body, t.bl, "href");
                i->props = opds_xml_attr(t.body, t.bl, "properties");
                i->media = opds_xml_attr(t.body, t.bl, "media-type");
            } else if (is(&t, "spine")) {
                toc_id = opds_xml_attr(t.body, t.bl, "toc");
            } else if (is(&t, "itemref")) {
                char *r = opds_xml_attr(t.body, t.bl, "idref");
                if (!r) continue;
                char **n = realloc(spine, sizeof(char *) * (ns + 1));
                if (!n) { free(r); break; }
                spine = n; spine[ns++] = r;
            }
        }
    }
    free(ox);

    /* contents: NCX if declared, else the EPUB3 nav document */
    for (int i = 0; i < ni && toc_id; i++)
        if (items[i].id && !strcmp(items[i].id, toc_id) && items[i].href) {
            char rp[1200];
            if (join_path(opfdir, items[i].href, rp, sizeof rp)) parse_ncx(&c, rp);
        }
    if (!c.ntoc)
        for (int i = 0; i < ni; i++)
            if (items[i].props && strstr(items[i].props, "nav") && items[i].href) {
                char rp[1200];
                if (join_path(opfdir, items[i].href, rp, sizeof rp)) parse_nav(&c, rp);
            }

    char tmp[1000];
    snprintf(tmp, sizeof tmp, "%s.new", out_txt);
    c.out = fopen(tmp, "w");
    if (!c.out) goto bad;
    for (int s = 0; s < ns; s++)
        for (int i = 0; i < ni; i++)
            if (items[i].id && !strcmp(items[i].id, spine[s]) && items[i].href) {
                if (items[i].media && !strstr(items[i].media, "html") && !strstr(items[i].media, "xml")) break;
                char rp[1200];
                if (join_path(opfdir, items[i].href, rp, sizeof rp)) process_html(&c, rp);
                break;
            }
    long size = ftell(c.out);
    if (fclose(c.out)) size = 0;
    if (size <= 0) { remove(tmp); fprintf(stderr, "epub: no text\n"); goto bad; }
    if (rename(tmp, out_txt)) { remove(tmp); goto bad; }
    fprintf(stderr, "epub: spine=%d toc=%d images=%d bytes=%ld\n", ns, c.ntoc, c.nimg, size);
    const char *rm2[] = { "rm", "-rf", workdir, 0 };
    run(rm2);
    return 0;
bad:
    { const char *rm3[] = { "rm", "-rf", workdir, 0 }; run(rm3); }
    return 1;
}

/* ---------- cover ---------- */

/* One member, into a single file of ink's choosing: nothing from the book names a path here, so no link can be made
 * or followed, and only the latest member takes up room. path is 0 length if there's no such member. */
static int unzip_member(const char *epub, const char *member, const char *workdir, char *path, size_t n) {
    snprintf(path, n, "%s/member", workdir);
    remove(path);
    if (!member[0] || member[0] == '-') return -1;
    const char *uz[] = { "unzip", "-p", epub, member, 0 };
    int r = run_to(uz, path, MEMBER_MAX);
    struct stat st;
    if (r != 0 && (stat(path, &st) != 0 || st.st_size == 0)) remove(path);
    return r;
}

/* "cover" as a word of its own: not discover, recover */
static int names_cover(const char *s) {
    if (!s) return 0;
    for (const char *p = s; (p = strcasestr(p, "cover")); p += 5)
        if (p == s || !isalpha((unsigned char)p[-1])) return 1;
    return 0;
}

static int is_image_name(const char *h) {
    const char *d = h ? strrchr(h, '.') : 0;
    return d && (!strcasecmp(d, ".jpg") || !strcasecmp(d, ".jpeg") || !strcasecmp(d, ".png") || !strcasecmp(d, ".gif"));
}

static int is_image_item(const Item *i) {
    if (i->media) return !strncasecmp(i->media, "image/", 6) && !strstr(i->media, "svg");
    return is_image_name(i->href);
}

static int is_html_item(const Item *i) {
    if (i->media) return strstr(i->media, "html") != 0;
    const char *d = i->href ? strrchr(i->href, '.') : 0;
    return d && !strncasecmp(d, ".htm", 4);
}

/* Copy one archive member out, if it really is a decodable image of some size. */
static int take_image(const char *epub, const char *rel, const char *out, const char *work) {
    char path[1600];
    unzip_member(epub, rel, work, path, sizeof path);
    int w = 0, h = 0;
    if (!img_info(path, &w, &h) || w < 40 || h < 40) return 0;
    return copy_file(path, out);
}

/* First image a document refers to. */
static int image_of_html(const char *epub, const char *rel, const char *out, const char *work) {
    char path[1600], dir[1200];
    unzip_member(epub, rel, work, path, sizeof path);
    dir_of(rel, dir, sizeof dir);
    char *h = slurp(path, 0);
    if (!h) return 0;
    int ok = 0;
    const char *p = h;
    for (;;) {
        Tag t; const char *te;
        const char *nx = next_tag(p, &t, &te);
        if (!nx) break;
        p = nx;
        if (t.closing || !(is(&t, "img") || is(&t, "image"))) continue;
        char *src = opds_xml_attr(t.body, t.bl, "src");
        if (!src) src = opds_xml_attr(t.body, t.bl, "href");
        if (!src) src = opds_xml_attr(t.body, t.bl, "xlink:href");
        char rp[1200];
        if (src && join_path(dir, src, rp, sizeof rp)) ok = take_image(epub, rp, out, work);
        free(src);
        if (ok) break;
    }
    free(h);
    return ok;
}

/* A manifest href may name a picture or a page holding one. */
static int take_any(const char *epub, const char *opfdir, const Item *i, const char *out, const char *work) {
    char rp[1200];
    if (!i->href || !join_path(opfdir, i->href, rp, sizeof rp)) return 0;
    if (is_image_item(i)) return take_image(epub, rp, out, work);
    if (is_html_item(i)) return image_of_html(epub, rp, out, work);
    return 0;
}

static const char *base_of(const char *p) {
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

static int cover_search(const char *epub, const char *out, const char *work) {
    char opf[1200] = "", opfdir[1200], path[1600];
    if (epub_zip_check(epub)) return COVER_NONE;
    unzip_member(epub, "META-INF/container.xml", work, path, sizeof path);
    char *cx = slurp(path, 0);
    if (cx) {
        const char *p = cx;
        for (;;) {
            Tag t; const char *te;
            const char *nx = next_tag(p, &t, &te);
            if (!nx) break;
            p = nx;
            if (is(&t, "rootfile") && !t.closing) {
                char *fp = opds_xml_attr(t.body, t.bl, "full-path");
                if (fp) { if (!join_path("", fp, opf, sizeof opf)) opf[0]=0; free(fp); }
                break;
            }
        }
        free(cx);
    }
    if (!opf[0]) return COVER_NONE;
    unzip_member(epub, opf, work, path, sizeof path);
    dir_of(opf, opfdir, sizeof opfdir);
    char *ox = slurp(path, 0);
    if (!ox) return COVER_NONE;

    Item *items = 0; int ni = 0;
    char *spine[4] = {0}; int ns = 0;
    char *meta_cover = 0, *guide = 0;
    const char *p = ox;
    for (;;) {
        Tag t; const char *te;
        const char *nx = next_tag(p, &t, &te);
        if (!nx) break;
        p = nx;
        if (t.closing) continue;
        if (is(&t, "item")) {
            Item *n = realloc(items, sizeof(Item) * (ni + 1));
            if (!n) break;
            items = n;
            Item *i = &items[ni++];
            i->id = opds_xml_attr(t.body, t.bl, "id");
            i->href = opds_xml_attr(t.body, t.bl, "href");
            i->props = opds_xml_attr(t.body, t.bl, "properties");
            i->media = opds_xml_attr(t.body, t.bl, "media-type");
        } else if (is(&t, "meta") && !meta_cover) {
            char *nm = opds_xml_attr(t.body, t.bl, "name");
            if (nm && !strcasecmp(nm, "cover")) meta_cover = opds_xml_attr(t.body, t.bl, "content");
            free(nm);
        } else if (is(&t, "reference") && !guide) {
            char *ty = opds_xml_attr(t.body, t.bl, "type");
            if (ty && (!strcasecmp(ty, "cover") || !strncasecmp(ty, "other.ms-coverimage", 19)))
                guide = opds_xml_attr(t.body, t.bl, "href");
            free(ty);
        } else if (is(&t, "itemref") && ns < 4) {
            char *r = opds_xml_attr(t.body, t.bl, "idref");
            if (r) spine[ns++] = r;
        }
    }
    free(ox);

    int found = 0;
    /* 1. EPUB3: properties="cover-image" */
    for (int i = 0; i < ni && !found; i++)
        if (items[i].props && strstr(items[i].props, "cover-image"))
            found = take_any(epub, opfdir, &items[i], out, work);
    /* 2. EPUB2: <meta name="cover">, an item id; some books put the file name there */
    if (!found && meta_cover) {
        for (int i = 0; i < ni && !found; i++)
            if (items[i].id && !strcmp(items[i].id, meta_cover))
                found = take_any(epub, opfdir, &items[i], out, work);
        for (int i = 0; i < ni && !found; i++)
            if (items[i].href && !strcmp(base_of(items[i].href), base_of(meta_cover)))
                found = take_any(epub, opfdir, &items[i], out, work);
    }
    /* 3. the guide: a picture, or a page holding it */
    if (!found && guide) {
        char rp[1200];
        if (join_path(opfdir, guide, rp, sizeof rp))
            found = is_image_name(rp) ? take_image(epub, rp, out, work) : image_of_html(epub, rp, out, work);
    }
    /* 4. named cover: a picture first, then a page */
    for (int pass = 0; pass < 2 && !found; pass++)
        for (int i = 0; i < ni && !found; i++) {
            if (!(names_cover(items[i].id) || names_cover(items[i].href ? base_of(items[i].href) : 0))) continue;
            if (pass == 0 ? is_image_item(&items[i]) : is_html_item(&items[i]))
                found = take_any(epub, opfdir, &items[i], out, work);
        }
    int result = found ? COVER_DECLARED : COVER_NONE;
    /* 5. the opening pages of the book: only a guess, the caller checks the shape */
    for (int s = 0; s < ns && s < 2 && !found; s++)
        for (int i = 0; i < ni && !found; i++)
            if (items[i].id && !strcmp(items[i].id, spine[s]) && is_html_item(&items[i])) {
                found = take_any(epub, opfdir, &items[i], out, work);
                if (found) result = COVER_GUESS;
                break;
            }

    for (int i = 0; i < ni; i++) { free(items[i].id); free(items[i].href); free(items[i].props); free(items[i].media); }
    free(items); free(meta_cover); free(guide);
    for (int s = 0; s < ns; s++) free(spine[s]);
    return result;
}

/* Calibre stores the description as escaped HTML. Paragraphs become lines, and the
 * remaining entities were escaped twice. */
static char *synopsis_text(const char *html) {
    size_t n=strlen(html), w=0;
    char *b=malloc(n+1);
    if (!b) return NULL;
    for (size_t i=0;i<n;i++) {
        if (html[i]!='<') {
            if (html[i]!=' ' || (w && b[w-1]!='\n')) b[w++]=html[i];
            continue;
        }
        const char *e=strchr(html+i,'>');
        if (!e) break;
        const char *t=html+i+1;
        if (*t=='/') t++;
        char name[4]={0};
        for (int k=0;k<3 && isalpha((unsigned char)t[k]);k++) name[k]=(char)tolower((unsigned char)t[k]);
        if (isalpha((unsigned char)t[strlen(name)])) name[0]=0;
        int block=!strcmp(name,"p") || !strcmp(name,"br") || !strcmp(name,"div") || !strcmp(name,"li");
        if (block) {
            while (w && b[w-1]==' ') w--;
            if (w && b[w-1]!='\n') b[w++]='\n';
        }
        i=(size_t)(e-html);
    }
    while (w && (b[w-1]=='\n' || b[w-1]==' ')) w--;
    char *out=opds_xml_text(b,w);
    free(b);
    return out;
}

/* The language a book declares, or "". Reads only its package file. */
void epub_info(const char *epub, const char *work, EpubInfo *info) {
    memset(info,0,sizeof *info);
    char *out=info->language;
    size_t cap=sizeof info->language;
    const char *rm[] = { "rm", "-rf", work, 0 };
    char opf[1200] = "", path[1600];
    out[0] = 0;
    run(rm);
    mkdir(work, 0755);
    unzip_member(epub, "META-INF/container.xml", work, path, sizeof path);
    char *cx = slurp(path, 0);
    if (cx) {
        const char *p = cx;
        for (;;) {
            Tag t; const char *te;
            const char *nx = next_tag(p, &t, &te);
            if (!nx) break;
            p = nx;
            if (is(&t, "rootfile") && !t.closing) {
                char *fp = opds_xml_attr(t.body, t.bl, "full-path");
                if (fp) { if (!join_path("", fp, opf, sizeof opf)) opf[0]=0; free(fp); }
                break;
            }
        }
        free(cx);
    }
    if (opf[0]) {
        unzip_member(epub, opf, work, path, sizeof path);
        char *ox = slurp(path, 0);
        if (ox) {
            const char *s=ox;
            for (;;) {
                Tag t; const char *end;
                s=next_tag(s,&t,&end);
                if (!s) break;
                if (t.closing) continue;
                char *value=NULL;
                if (is(&t,"description")) text_until(s,"</dc:description",&value);
                else if (is(&t,"publisher")) text_until(s,"</dc:publisher",&value);
                else if (is(&t,"meta")) {
                    char *name=opds_xml_attr(t.body,t.bl,"name"), *prop=opds_xml_attr(t.body,t.bl,"property");
                    if (name && !strcmp(name,"calibre:series")) value=opds_xml_attr(t.body,t.bl,"content");
                    if (prop && !strcmp(prop,"belongs-to-collection")) text_until(s,"</meta",&value);
                    free(name); free(prop);
                }
                if (value && is(&t,"description") && strchr(value,'<')) {
                    char *plain=synopsis_text(value);
                    free(value);
                    value=plain;
                }
                if (value) {
                    if (is(&t,"description")) snprintf(info->synopsis,sizeof info->synopsis,"%s",value);
                    else if (is(&t,"publisher")) snprintf(info->publisher,sizeof info->publisher,"%s",value);
                    else snprintf(info->series,sizeof info->series,"%s",value);
                    free(value);
                }
            }
            const char *f = strcasestr(ox, "<dc:language");
            if (!f) f = strcasestr(ox, "<language");
            const char *b = f ? strchr(f, '>') : 0;
            if (b) {
                size_t w = 0;
                for (b++; *b && *b != '<' && w + 1 < cap; b++)
                    if (!isspace((unsigned char)*b)) out[w++] = *b;
                out[w] = 0;
            }
            free(ox);
        }
    }
    run(rm);
}

void epub_language(const char *file, const char *work, char *out, size_t cap) {
    EpubInfo info;
    epub_info(file,work,&info);
    snprintf(out,cap,"%s",info.language);
}

int epub_cover(const char *epub, const char *out, const char *work) {
    const char *rm[] = { "rm", "-rf", work, 0 };
    run(rm);
    mkdir(work, 0755);
    int r = cover_search(epub, out, work);
    run(rm);
    return r;
}
