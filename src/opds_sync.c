/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * opds_sync.c -- the background worker behind `ink opds-sync`. Walks the catalog,
 * downloads each EPUB it hasn't seen into /mnt/onboard/OPDS, where the ordinary
 * library scan finds it. ink runs this at low priority in its own process group
 * and kills the group before sleep and before exporting the partition over USB.
 *
 * URLs come from a server and never meet a shell. HTTPS certificates are checked, in net.c.
 * Status for the UI: OPDS_STATUS holds "<R|D|E>|<new books>|<utf-8 text>".
 */
#include "net.h"
#include "opds.h"
#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>

#define MAX_FEEDS 400
#define MAX_BOOKS 8000
#define MIN_FREE_BYTES (200LL * 1000 * 1000)
#define BOOK_MAX_BYTES (1000LL * 1000 * 1000)
#define FEED_MAX_BYTES (32LL * 1024 * 1024)
#define TMP_FEED "/tmp/ink-opds.xml"

static char g_url[1024], g_user[128], g_pass[128], g_auth[400];
static int g_new = 0;

static unsigned fnv(const char *s) {
    unsigned h = 2166136261u;
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
    return h;
}

static void status(char state, const char *msg) {
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.new", OPDS_STATUS);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "%c|%d|%s\n", state, g_new, msg);
    fclose(f);
    rename(tmp, OPDS_STATUS);
}

static int load_conf(void) {
    FILE *f = fopen(OPDS_CONF, "r");
    if (!f) return 0;
    char line[1200];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "url=", 4)) snprintf(g_url, sizeof g_url, "%s", line + 4);
        else if (!strncmp(line, "user=", 5)) snprintf(g_user, sizeof g_user, "%s", line + 5);
        else if (!strncmp(line, "pass=", 5)) snprintf(g_pass, sizeof g_pass, "%s", line + 5);
    }
    fclose(f);
    if (g_user[0]) {
        char pair[260], b[360];
        snprintf(pair, sizeof pair, "%s:%s", g_user, g_pass);
        opds_b64(pair, b, sizeof b);
        snprintf(g_auth, sizeof g_auth, "Authorization: Basic %s", b);
    }
    return g_url[0] != 0;
}

/* The credentials go only to the origin the user configured, never to a host a feed or a redirect happens to name. */
static int g_last_status;
static char g_ca[400];
static const char *auth_for(void *ctx, const char *url) {
    (void)ctx;
    return g_auth[0] && opds_same_origin(url, g_url) ? g_auth : 0;
}

/* 0 on success. */
static int fetch(const char *url, const char *path, int timeout_s, long long max_bytes, int max_seconds) {
    int r = net_get_file(url, path, g_ca, timeout_s, "ink", auth_for, 0, max_bytes, max_seconds);
    g_last_status = r;
    if (r) fprintf(stderr, "opds: %s\n", r > 0 ? "server refused" : net_strerror(r));
    return r;
}

static int last_error_is_auth(void) { return g_last_status == 401 || g_last_status == 403; }

static char *slurp(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 32 * 1024 * 1024) { fclose(f); return 0; }
    char *b = malloc((size_t)n + 1);
    if (b) { size_t g = fread(b, 1, (size_t)n, f); b[g] = 0; }
    fclose(f);
    return b;
}

/* ---- the set of books already taken, so a book deleted by hand stays deleted ---- */
static unsigned *g_seen; static int g_nseen;
static char g_seen_path[320];

static int seen_has(unsigned h) {
    for (int i = 0; i < g_nseen; i++) if (g_seen[i] == h) return 1;
    return 0;
}
static void seen_mem(unsigned h) {
    unsigned *n = realloc(g_seen, sizeof(unsigned) * (g_nseen + 1));
    if (n) { g_seen = n; g_seen[g_nseen++] = h; }
}
static void seen_add(unsigned h) {
    seen_mem(h);
    FILE *f = fopen(g_seen_path, "a");
    if (f) { fprintf(f, "%08x\n", h); fclose(f); }
}

/* ---- books we already have, however they got here ---- */
static char **g_have; static int g_nhave;

static void have_add(const char *title) {
    char key[256];
    opds_title_key(title, key, sizeof key);
    if (strlen(key) < 3) return;            /* too short to mean anything */
    char **n = realloc(g_have, sizeof(char *) * (g_nhave + 1));
    if (n) { g_have = n; g_have[g_nhave++] = strdup(key); }
}
static int have_title(const char *title) {
    char key[256];
    opds_title_key(title, key, sizeof key);
    if (strlen(key) < 3) return 0;
    for (int i = 0; i < g_nhave; i++) if (!strcmp(g_have[i], key)) return 1;
    return 0;
}
static void have_load(const char *home) {
    char path[320], line[2048];
    snprintf(path, sizeof path, "%s/titles.txt", home);
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "|\r\n")] = 0;
        have_add(line);
    }
    fclose(f);
}

/* The real title, from inside the file. The path is ours and contains only a hash. */
static int opf_title(const char *path, char *out, size_t n) {
    char cmd[256], buf[8192];
    snprintf(cmd, sizeof cmd, "unzip -p '%s' '*.opf' 2>/dev/null", path);
    FILE *p = popen(cmd, "r");
    if (!p) return 0;
    size_t g = fread(buf, 1, sizeof buf - 1, p);
    pclose(p);
    buf[g] = 0;
    char *t = strstr(buf, "<dc:title");
    t = t ? strchr(t, '>') : 0;
    char *e = t ? strchr(t, '<') : 0;
    if (!e) return 0;
    char *txt = opds_xml_text(t + 1, (size_t)(e - t - 1));
    if (!txt) return 0;
    snprintf(out, n, "%s", txt);
    free(txt);
    return out[0] != 0;
}

static long long free_bytes(void) {
    struct statvfs v;
    if (statvfs("/mnt/onboard", &v)) return 0;
    return (long long)v.f_bavail * v.f_frsize;
}

static int looks_like_zip(const char *path, off_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char m[4] = {0};
    size_t g = fread(m, 1, 4, f);
    fseek(f, 0, SEEK_END);
    *size = ftell(f);
    fclose(f);
    return g == 4 && m[0] == 'P' && m[1] == 'K' && *size > 256;
}

/* Is this exact file already in the folder? The server's ids and titles can both change, and then
 * nothing else tells a book we have from a new one. */
static int same_bytes(const char *a, const char *b) {
    FILE *f = fopen(a, "rb"), *g = fopen(b, "rb");
    int same = f && g;
    static char x[65536], y[65536];
    while (same) {
        size_t n = fread(x, 1, sizeof x, f), m = fread(y, 1, sizeof y, g);
        if (n != m || memcmp(x, y, n)) same = 0;
        else if (!n) break;
    }
    if (f) fclose(f);
    if (g) fclose(g);
    return same;
}

static int already_have_file(const char *part, off_t size) {
    DIR *d = opendir(OPDS_DIR);
    if (!d) return 0;
    struct dirent *e;
    int found = 0;
    while (!found && (e = readdir(d))) {
        char p[600];
        struct stat st;
        size_t l = strlen(e->d_name);
        if (l < 6 || strcmp(e->d_name + l - 5, ".epub")) continue;
        snprintf(p, sizeof p, OPDS_DIR "/%s", e->d_name);
        if (stat(p, &st) == 0 && st.st_size == size) found = same_bytes(part, p);
    }
    closedir(d);
    return found;
}

static int download(const OpdsBook *b, unsigned h) {
    char part[128], name[160], dest[300];
    snprintf(part, sizeof part, OPDS_DIR "/.part-%08x", h);
    opds_safe_name(b->title, name, sizeof name);
    snprintf(dest, sizeof dest, OPDS_DIR "/%s.epub", name);
    struct stat st;
    if (stat(dest, &st) == 0)   /* same title, different book */
        snprintf(dest, sizeof dest, OPDS_DIR "/%s-%08x.epub", name, h);

    /* a server says how big a book is, so stop it at what storage can spare */
    long long room = free_bytes() - MIN_FREE_BYTES;
    if (room > BOOK_MAX_BYTES) room = BOOK_MAX_BYTES;
    if (room <= 0) return 0;
    int rc = fetch(b->url, part, 120, room, 3600);
    off_t sz = 0;
    if (rc != 0 || !looks_like_zip(part, &sz)) {
        fprintf(stderr, "opds: download failed rc=%d\n", rc);
        remove(part);
        return 0;
    }
    /* A second copy of something already in the library is noise: drop it, and
     * count it as handled so it isn't fetched again next time. */
    char real[512] = "";
    if (already_have_file(part, sz) || (opf_title(part, real, sizeof real) && have_title(real))) {
        fprintf(stderr, "opds: already in library, skipped\n");
        remove(part);
        return 2;
    }
    if (rename(part, dest)) { remove(part); return 0; }
    sync();
    have_add(real[0] ? real : b->title);
    return 1;
}

int opds_sync_main(const char *home) {
    snprintf(g_ca, sizeof g_ca, "%s/bin/ca-bundle.pem", home);
    nice(10);
    if (!load_conf()) { status('E', "No server set"); return 2; }
    /* A server on the owner's own network may list what it likes. One on the internet doesn't get to reach that network. */
    {
        NetUrl cu;
        if (net_parse_url(g_url, &cu) || !net_host_is_private(cu.host)) net_block_private(1);
    }
    snprintf(g_seen_path, sizeof g_seen_path, "%s/opds.seen", home);
    {
        FILE *f = fopen(g_seen_path, "r");
        if (f) { unsigned h; while (fscanf(f, "%x", &h) == 1) seen_mem(h); fclose(f); }
    }
    mkdir(OPDS_DIR, 0755);
    have_load(home);
    status('R', "Checking server");

    char **queue = calloc(MAX_FEEDS, sizeof(char *));
    OpdsBook *todo = calloc(MAX_BOOKS, sizeof(OpdsBook));
    unsigned *found = calloc(MAX_BOOKS, sizeof(unsigned));
    if (!queue || !todo || !found) return 1;
    int nq = 0, head = 0, ntodo = 0, nfound = 0, ok_feeds = 0;
    queue[nq++] = strdup(g_url);

    while (head < nq) {
        const char *u = queue[head++];
        int rc = fetch(u, TMP_FEED, 40, FEED_MAX_BYTES, 300);
        if (rc != 0) {
            fprintf(stderr, "opds: feed failed rc=%d\n", rc);
            if (head == 1) {
                status('E', last_error_is_auth() ? "Wrong username or password" : "Couldn't reach the server");
                remove(TMP_FEED);
                return 3;
            }
            continue;
        }
        char *xml = slurp(TMP_FEED);
        if (!xml) continue;
        if (head == 1 && !strstr(xml, "<feed") && !strstr(xml, ":feed")) {
            free(xml);
            status('E', "That address isn't an OPDS catalog");
            remove(TMP_FEED);
            return 3;
        }
        ok_feeds++;
        OpdsFeed feed;
        opds_parse(xml, u, &feed);
        free(xml);
        for (int i = 0; i < feed.nlinks && nq < MAX_FEEDS; i++) {
            int dup = 0;
            for (int k = 0; k < nq; k++) if (!strcmp(queue[k], feed.links[i])) { dup = 1; break; }
            if (!dup && net_keeps_tls(g_url, feed.links[i])) queue[nq++] = strdup(feed.links[i]);
        }
        for (int i = 0; i < feed.nbooks; i++) {
            unsigned h = fnv(feed.books[i].id);
            int dup = 0;
            for (int k = 0; k < nfound; k++) if (found[k] == h) { dup = 1; break; }
            if (dup || nfound >= MAX_BOOKS || !net_keeps_tls(g_url, feed.books[i].url)) continue;
            found[nfound++] = h;
            if (seen_has(h)) continue;
            if (have_title(feed.books[i].title)) { seen_add(h); continue; }  /* already here by USB */
            todo[ntodo].id = strdup(feed.books[i].id);
            todo[ntodo].title = strdup(feed.books[i].title);
            todo[ntodo].url = strdup(feed.books[i].url);
            ntodo++;
        }
        opds_free(&feed);
    }
    remove(TMP_FEED);
    fprintf(stderr, "opds: %d feeds, %d books, %d new\n", ok_feeds, nfound, ntodo);

    int failed = 0;
    for (int i = 0; i < ntodo; i++) {
        if (free_bytes() < MIN_FREE_BYTES) {
            status('E', "Storage is nearly full, sync stopped");
            return 4;
        }
        char msg[300];
        snprintf(msg, sizeof msg, "Downloading %d of %d: %.200s", i + 1, ntodo, todo[i].title);
        status('R', msg);
        unsigned h = fnv(todo[i].id);
        int d = download(&todo[i], h);
        if (d == 1) { seen_add(h); g_new++; }
        else if (d == 2) seen_add(h);
        else failed++;
    }

    if (failed) {
        char msg[80];
        snprintf(msg, sizeof msg, "%d of %d downloads failed, will retry", failed, ntodo);
        status('E', msg);
        return 5;
    }
    char msg[80];
    snprintf(msg, sizeof msg, nfound == 1 ? "Up to date, %d book on server" : "Up to date, %d books on server", nfound);
    status('D', msg);
    return 0;
}
