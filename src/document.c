/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "document.h"
#include "opds.h"
#include "mbedtls/sha256.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

int doc_format(const char *file) {
    const char *ext = strrchr(file, '.');
    if (!ext) return DOC_UNKNOWN;
    if (!strcasecmp(ext, ".epub")) return ext - file >= 6 && !strncasecmp(ext - 6, ".kepub", 6) ? DOC_KEPUB : DOC_EPUB;
    if (!strcasecmp(ext, ".kepub")) return DOC_KEPUB;
    if (!strcasecmp(ext, ".txt")) return DOC_TEXT;
    if (!strcasecmp(ext, ".md") || !strcasecmp(ext, ".markdown")) return DOC_MARKDOWN;
    if (!strcasecmp(ext, ".pdf")) return DOC_PDF;
    if (!strcasecmp(ext, ".cbz")) return DOC_CBZ;
    return DOC_UNKNOWN;
}

int doc_valid(const char *s) {
    if (!*s || strlen(s) >= 768 || !doc_format(s)) return 0;
    for (const char *p = s; *p; p++) {
        if ((unsigned char)*p < 32 || *p == '|' || *p == '\\') return 0;
        if ((p == s || p[-1] == '/') && (*p == '.' || *p == '/')) return 0;
    }
    return strncasecmp(s, "ink/", 4) != 0;
}

int doc_fixed(const char *file) { return doc_format(file) >= DOC_PDF; }

/* Older releases stripped the extension before shortening the leaf name. */
int doc_legacy_name(const char *relative, char *out, size_t cap) {
    const char *leaf = strrchr(relative, '/');
    leaf = leaf ? leaf+1 : relative;
    size_t n = strlen(leaf);
    char stem[768];
    if (n <= 5 || n >= sizeof stem || strcmp(leaf+n-5, ".epub")) return 0;
    memcpy(stem, leaf, n-5);
    stem[n-5] = 0;
    opds_safe_name(stem, out, cap);
    return 1;
}

static void hex(char *out, const unsigned char *b, int n) {
    for (int i = 0; i < n; i++) snprintf(out + 2*i, 3, "%02x", b[i]);
}

void doc_id(const char *relative, char out[33]) {
    unsigned char hash[32];
    mbedtls_sha256((const unsigned char *)relative, strlen(relative), hash, 0);
    hex(out, hash, 16);
}

/* FAT timestamps alone cannot tell two same-size edits apart. */
int doc_digest(const char *file, char out[65]) {
    FILE *f = fopen(file, "rb");
    if (!f) return 0;
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    int ok = !mbedtls_sha256_starts(&ctx, 0);
    unsigned char hash[32], buf[32768];
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof buf, f))) ok = !mbedtls_sha256_update(&ctx, buf, n);
    ok = ok && !ferror(f) && !mbedtls_sha256_finish(&ctx, hash);
    fclose(f);
    mbedtls_sha256_free(&ctx);
    if (ok) hex(out, hash, 32);
    return ok;
}

/* Compact inline controls are removed before shaping and indexing (ink.c). */
char *doc_markdown(const char *text) {
    size_t n = strlen(text);
    if (n > 16 * 1024 * 1024) return NULL;
    char *result = malloc(4*n + 8);
    if (!result) return NULL;
    char *q = result;
    int code = 0;
    for (const char *p = text; *p; ) {
        const char *end = strchr(p, '\n');
        if (!end) end = p + strlen(p);
        if (!strncmp(p, "```", 3)) { code = !code; p = *end ? end+1 : end; continue; }
        if (!code) {
            int level = 0;
            while (p[level] == '#' && level < 6) level++;
            if (level && p[level] == ' ') { *q++ = level <= 2 ? 2 : 4; p += level+1; }
            else if ((*p == '-' || *p == '*' || *p == '+') && p[1] == ' ') {
                memcpy(q, "\xe2\x80\xa2 ", 4); q += 4; p += 2;
            } else if (*p == '>' && p[1] == ' ') p += 2;
        }
        while (p < end) {
            if (!code && *p == '`') {
                const char *e = memchr(p+1, '`', (size_t)(end-p-1));
                if (e) { p++; memcpy(q,p,(size_t)(e-p)); q += e-p; p=e+1; continue; }
            }
            if (!code && (*p == '*' || *p == '_') && p+1 < end && !isspace((unsigned char)p[1])) {
                int k = p[1] == *p ? 2 : 1;
                const char *e = p+k;
                while (end-e >= k && memcmp(e,p,(size_t)k)) e++;
                if (e > p+k && end-e >= k) {
                    *q++ = k == 2 ? 5 : 6;
                    p += k; memcpy(q,p,(size_t)(e-p)); q += e-p;
                    *q++ = k == 2 ? 7 : 8;
                    p = e+k; continue;
                }
            }
            *q++ = *p++;
        }
        *q++ = '\n';
        if (*p) p++;
    }
    *q = 0;
    return result;
}

char *doc_text(const char *file) {
    FILE *f = fopen(file, "rb");
    if (!f) return NULL;
    struct stat st;
    char *b = NULL;
    if (!fstat(fileno(f), &st) && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= 16*1024*1024) {
        size_t n = (size_t)st.st_size;
        b = malloc(n+1);
        if (b && fread(b,1,n,f) == n && !memchr(b,0,n)) {
            b[n] = 0;
            for (size_t i = 0; i < n; i++) {
                if (b[i] == '\r') b[i] = b[i+1] == '\n' ? ' ' : '\n';
                else if ((unsigned char)b[i] < 32 && b[i] != '\n') b[i] = ' ';
            }
            if (!strncmp(b,"\xef\xbb\xbf",3)) memmove(b,b+3,n-2);
            if (doc_format(file) == DOC_MARKDOWN) { char *md = doc_markdown(b); free(b); b = md; }
        } else { free(b); b = NULL; }
    }
    fclose(f);
    return b;
}

static unsigned char *request(const char *worker, const char *path, int page, int width, int height, int *w, int *h) {
    *w = *h = 0;
    if (!doc_fixed(path) || width < 4 || width > 4096 || height < 4 || height > 4096) return NULL;
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK), p[2];
    if (fd < 0) return NULL;
    struct stat input;
    if (fstat(fd,&input) || !S_ISREG(input.st_mode)) { close(fd); return NULL; }
    if (pipe(p)) { close(fd); return NULL; }
    pid_t pid = fork();
    if (!pid) {
        struct rlimit mem = { 192UL << 20, 192UL << 20 };
        char a[16], b[16], c[16];
        snprintf(a,sizeof a,"%d",page); snprintf(b,sizeof b,"%d",width); snprintf(c,sizeof c,"%d",height);
        if (dup2(fd,0)<0 || dup2(p[1],1)<0) _exit(1);
        int dn = open("/dev/null", O_WRONLY);
        if (dn < 0 || dup2(dn,2)<0) _exit(1);
        for (int i=3;i<1024;i++) close(i);
        alarm(30);
#ifdef __linux__
        if (setrlimit(RLIMIT_AS,&mem)) _exit(1);
#else
        (void)mem;
#endif
        if (!geteuid() && (setgroups(0,NULL) || setgid(65534) || setuid(65534))) _exit(1);
#ifdef __linux__
        /* Changing uid clears the parent-death signal. Install it after the drop. */
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) _exit(1);
#endif
        execl(worker,"ink-pages",doc_format(path)==DOC_CBZ ? "cbz" : "pdf",a,b,c,(char *)0);
        _exit(1);
    }
    close(fd); close(p[1]);
    if (pid < 0) { close(p[0]); return NULL; }
    FILE *f = fdopen(p[0],"rb");
    char line[48];
    int x=0,y=0;
    unsigned char *rgb=NULL;
    if (f && fgets(line,sizeof line,f) && strchr(line,'\n')) {
        int count = sscanf(line,"%6d %6d",&x,&y);
        if (page < 0 && count == 1 && x > 0 && x <= 30000) *w=x;
        if (page >= 0 && count == 2 && x>0 && x<=width && y>0 && y<=height) {
            size_t n=(size_t)x*y*3;
            rgb=malloc(n);
            if (rgb && fread(rgb,1,n,f)==n) { *w=x; *h=y; }
            else { free(rgb); rgb=NULL; }
        }
    }
    if (f) fclose(f); else close(p[0]);
    int st;
    pid_t done;
    do done=waitpid(pid,&st,0); while(done<0 && errno==EINTR);
    if (done!=pid || !WIFEXITED(st) || WEXITSTATUS(st)) { free(rgb); *w=*h=0; return NULL; }
    return rgb;
}
int doc_pages(const char *worker,const char *path) {
    int w,h;
    free(request(worker,path,-1,4,4,&w,&h));
    return w;
}
unsigned char *doc_render(const char *worker,const char *path,int page,int width,int height,int *w,int *h) {
    return request(worker,path,page,width,height,w,h);
}

int doc_define(FILE *f, int sorted, const char *word, char *out, size_t cap) {
    char line[4096];
    if (!f || !*word || !cap) return 0;
    if (sorted) {
        if (fseek(f,0,SEEK_END)) return 0;
        long lo=0, hi=ftell(f);
        if (hi<0 || hi>64*1024*1024) return 0;
        while (hi-lo>4096) {
            long mid=lo+(hi-lo)/2;
            if (fseek(f,mid-1,SEEK_SET)) return 0;
            int c; while ((c=getc(f))!=EOF && c!='\n') {}
            if (!fgets(line,sizeof line,f)) { hi=mid; continue; }
            line[strcspn(line,"\t")]=0;
            if (strcasecmp(line,word)<0) { lo=ftell(f); if (lo<0) return 0; }
            else hi=mid;
        }
        if (fseek(f,lo,SEEK_SET)) return 0;
    }
    while (fgets(line,sizeof line,f)) {
        if (!strchr(line,'\n') && !feof(f)) {
            int c; while ((c=getc(f)) != EOF && c!='\n') {}
            continue;
        }
        char *tab = strchr(line,'\t');
        if (!tab) continue;
        *tab++ = 0;
        tab[strcspn(tab,"\r\n")]=0;
        if (sorted && strcasecmp(line,word)>0) return 0;
        if (*tab && !strcasecmp(line,word)) { snprintf(out,cap,"%s",tab); return 1; }
    }
    return 0;
}
