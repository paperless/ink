/* SPDX-License-Identifier: GPL-3.0-or-later */
/* net.c -- see net.h. */
#define _GNU_SOURCE
#include "net.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <time.h>
#include <unistd.h>
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

#define NET_MAX_REDIRECTS 8
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0      /* macOS, for the host tests: there, net_open ignores SIGPIPE */
#endif
#define NET_MAX_HEADER 65536

struct NetConn {
    int fd, tls, timeout_ms;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt ca;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
};

const char *net_strerror(int e) {
    switch (e) {
    case NET_ERR_DNS: return "can't find the server";
    case NET_ERR_CONNECT: return "can't connect";
    case NET_ERR_TLS: return "secure connection failed";
    case NET_ERR_VERIFY: return "server's certificate isn't valid for it";
    case NET_ERR_IO: return "connection lost";
    case NET_ERR_URL: return "bad address";
    case NET_ERR_PROTOCOL: return "bad reply";
    case NET_ERR_FILE: return "can't write the file";
    case NET_ERR_TOO_MANY: return "too many redirects";
    case NET_ERR_TOO_BIG: return "reply too large";
    case NET_ERR_DOWNGRADE: return "redirected away from https";
    case NET_ERR_BLOCKED: return "address on a local network";
    default: return "error";
    }
}

static int wait_fd(int fd, short ev, int timeout_ms) {
    struct pollfd p = { fd, ev, 0 };
    for (;;) {
        int r = poll(&p, 1, timeout_ms);
        if (r < 0 && errno == EINTR) continue;
        return r;
    }
}

static int g_block_private;
void net_block_private(int on) { g_block_private = on; }

static int addr_is_private(const struct sockaddr *a) {
    const unsigned char *b = 0;
    if (a->sa_family == AF_INET) b = (const unsigned char *)&((const struct sockaddr_in *)a)->sin_addr;
    else if (a->sa_family == AF_INET6) {
        const unsigned char *v6 = (const unsigned char *)&((const struct sockaddr_in6 *)a)->sin6_addr;
        static const unsigned char MAPPED[12] = { 0,0,0,0,0,0,0,0,0,0,0xff,0xff }, ZERO[15] = { 0 };
        if (!memcmp(v6, MAPPED, 12)) b = v6 + 12;
        else return (!memcmp(v6, ZERO, 15) && v6[15] <= 1) || v6[0] == 0xfc || v6[0] == 0xfd || (v6[0] == 0xfe && (v6[1] & 0xc0) == 0x80);
    }
    if (!b) return 1;
    return b[0] == 0 || b[0] == 10 || b[0] == 127 || (b[0] == 169 && b[1] == 254) || (b[0] == 172 && (b[1] & 0xf0) == 16) ||
           (b[0] == 192 && b[1] == 168) || (b[0] == 100 && (b[1] & 0xc0) == 64);
}

int net_host_is_private(const char *host) {
    struct addrinfo hints, *res = 0;
    memset(&hints, 0, sizeof hints);
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, 0, &hints, &res) != 0 || !res) return 0;
    int any = 0;
    for (struct addrinfo *a = res; a; a = a->ai_next) any |= addr_is_private(a->ai_addr);
    freeaddrinfo(res);
    return any;
}

int net_keeps_tls(const char *from, const char *to) { return strncasecmp(from, "https://", 8) || !strncasecmp(to, "https://", 8); }

static int connect_tcp(const char *host, int port, int timeout_ms, int *err) {
    char ps[16];
    snprintf(ps, sizeof ps, "%d", port);
    struct addrinfo hints, *res = 0;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, ps, &hints, &res) != 0 || !res) { *err = NET_ERR_DNS; return -1; }
    int fd = -1;
    *err = NET_ERR_CONNECT;
    for (struct addrinfo *a = res; a; a = a->ai_next) {
        if (g_block_private && addr_is_private(a->ai_addr)) { *err = NET_ERR_BLOCKED; continue; }
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        fcntl(fd, F_SETFD, FD_CLOEXEC);
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
        int r = connect(fd, a->ai_addr, a->ai_addrlen);
        if (r < 0 && errno == EINPROGRESS) {
            int soerr = ETIMEDOUT;
            socklen_t sl = sizeof soerr;
            if (wait_fd(fd, POLLOUT, timeout_ms) > 0) getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl);
            r = soerr ? -1 : 0;
        }
        if (r == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd >= 0) *err = NET_OK;
    return fd;
}

/* Between Mbed TLS and the socket: both wait, within the timeout. */
static long raw_send(int fd, const void *b, size_t n, int timeout_ms) {
    for (;;) {
        ssize_t w = send(fd, b, n, MSG_NOSIGNAL);
        if (w >= 0) return w;
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) return -1;
        if (wait_fd(fd, POLLOUT, timeout_ms) <= 0) return -1;
    }
}
static long raw_recv(int fd, void *b, size_t n, int timeout_ms) {
    for (;;) {
        ssize_t r = recv(fd, b, n, 0);
        if (r >= 0) return r;
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) return -1;
        if (wait_fd(fd, POLLIN, timeout_ms) <= 0) return -1;
    }
}
static int bio_send(void *ctx, const unsigned char *b, size_t n) {
    NetConn *c = ctx;
    long w = raw_send(c->fd, b, n, c->timeout_ms);
    return w < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : (int)w;
}
static int bio_recv(void *ctx, unsigned char *b, size_t n) {
    NetConn *c = ctx;
    long r = raw_recv(c->fd, b, n, c->timeout_ms);
    return r < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : (int)r;
}

NetConn *net_open(const char *host, int port, int tls, const char *cafile, int timeout_s, int *err) {
    signal(SIGPIPE, SIG_IGN);
    NetConn *c = calloc(1, sizeof *c);
    if (!c) { *err = NET_ERR_IO; return 0; }
    c->tls = tls;
    c->timeout_ms = timeout_s * 1000;
    c->fd = connect_tcp(host, port, c->timeout_ms, err);
    if (c->fd < 0) { free(c); return 0; }
    if (!tls) return c;

    mbedtls_ssl_init(&c->ssl);
    mbedtls_ssl_config_init(&c->conf);
    mbedtls_x509_crt_init(&c->ca);
    mbedtls_entropy_init(&c->entropy);
    mbedtls_ctr_drbg_init(&c->drbg);
    *err = NET_ERR_TLS;
    if (psa_crypto_init() != PSA_SUCCESS) goto fail;
    if (mbedtls_ctr_drbg_seed(&c->drbg, mbedtls_entropy_func, &c->entropy, (const unsigned char *)"ink", 3)) goto fail;
    /* A file of many certificates: a positive return says some were skipped, which is fine if any loaded. */
    if (mbedtls_x509_crt_parse_file(&c->ca, cafile) < 0 || !c->ca.version) { fprintf(stderr, "net: no certificates in %s\n", cafile); goto fail; }
    if (mbedtls_ssl_config_defaults(&c->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT)) goto fail;
    mbedtls_ssl_conf_authmode(&c->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&c->conf, &c->ca, 0);
    mbedtls_ssl_conf_rng(&c->conf, mbedtls_ctr_drbg_random, &c->drbg);
    mbedtls_ssl_conf_dhm_min_bitlen(&c->conf, 2048);
    if (mbedtls_ssl_setup(&c->ssl, &c->conf)) goto fail;
    if (mbedtls_ssl_set_hostname(&c->ssl, host)) goto fail;        /* this name is what the certificate is checked against */
    mbedtls_ssl_set_bio(&c->ssl, c, bio_send, bio_recv, 0);
    int r;
    while ((r = mbedtls_ssl_handshake(&c->ssl)) != 0) {
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        uint32_t flags = mbedtls_ssl_get_verify_result(&c->ssl);
        if (r == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED || (flags && flags != (uint32_t)-1)) *err = NET_ERR_VERIFY;
        fprintf(stderr, "net: %s: handshake failed: -0x%04x, verify 0x%x\n", host, (unsigned)-r, (unsigned)flags);
        goto fail;
    }
    if (mbedtls_ssl_get_verify_result(&c->ssl) != 0) { *err = NET_ERR_VERIFY; goto fail; }
    *err = NET_OK;
    return c;
fail:
    net_close(c);
    return 0;
}

int net_write(NetConn *c, const void *b, size_t n) {
    const unsigned char *p = b;
    while (n) {
        long w;
        if (c->tls) {
            int r = mbedtls_ssl_write(&c->ssl, p, n);
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            w = r;
        } else w = raw_send(c->fd, p, n, c->timeout_ms);
        if (w <= 0) return NET_ERR_IO;
        p += w; n -= (size_t)w;
    }
    return 0;
}

long net_read(NetConn *c, void *b, size_t n) {
    if (!c->tls) { long r = raw_recv(c->fd, b, n, c->timeout_ms); return r < 0 ? NET_ERR_IO : r; }
    for (;;) {
        int r = mbedtls_ssl_read(&c->ssl, b, n);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE || r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
        if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
        return r < 0 ? NET_ERR_IO : r;
    }
}

void net_close(NetConn *c) {
    if (!c) return;
    if (c->tls) {
        mbedtls_ssl_close_notify(&c->ssl);
        mbedtls_ssl_free(&c->ssl);
        mbedtls_ssl_config_free(&c->conf);
        mbedtls_x509_crt_free(&c->ca);
        mbedtls_ctr_drbg_free(&c->drbg);
        mbedtls_entropy_free(&c->entropy);
    }
    if (c->fd >= 0) close(c->fd);
    free(c);
}

/* ---------- URLs ---------- */

int net_parse_url(const char *url, NetUrl *u) {
    memset(u, 0, sizeof *u);
    const char *p;
    if (!strncasecmp(url, "http://", 7)) { u->https = 0; u->port = 80; p = url + 7; }
    else if (!strncasecmp(url, "https://", 8)) { u->https = 1; u->port = 443; p = url + 8; }
    else return NET_ERR_URL;
    size_t hl = strcspn(p, "/?#");
    const char *end = p + hl;
    const char *at = 0;
    for (const char *q = p; q < end; q++) if (*q == '@') at = q;
    if (at) p = at + 1;                       /* user:pass@ isn't ours to send: credentials come from settings */
    hl = (size_t)(end - p);
    const char *h = p;
    size_t hn = hl;
    if (*p == '[') {                          /* an IPv6 literal */
        const char *rb = memchr(p, ']', hl);
        if (!rb) return NET_ERR_URL;
        h = p + 1; hn = (size_t)(rb - h);
        if (rb + 1 < end && rb[1] == ':') u->port = atoi(rb + 2);
    } else {
        const char *col = memchr(p, ':', hl);
        if (col) { hn = (size_t)(col - p); u->port = atoi(col + 1); }
    }
    if (hn == 0 || hn >= sizeof u->host || u->port <= 0 || u->port > 65535) return NET_ERR_URL;
    memcpy(u->host, h, hn);
    for (size_t i = 0; i < hn; i++) if ((unsigned char)u->host[i] <= ' ') return NET_ERR_URL;
    const char *path = *end == '/' ? end : "/";
    size_t pl = strcspn(*end == '/' ? end : end, "#");
    if (*end == '/') {
        if (pl >= sizeof u->path) return NET_ERR_URL;
        memcpy(u->path, path, pl);
    } else if (*end == '?') {
        if (pl + 1 >= sizeof u->path) return NET_ERR_URL;
        u->path[0] = '/'; memcpy(u->path + 1, end, pl);
    } else u->path[0] = '/';
    for (const char *q = u->path; *q; q++) if ((unsigned char)*q <= ' ' || *q == 0x7f) return NET_ERR_URL;   /* no header injection */
    return 0;
}

int net_resolve(const char *base, const char *loc, char *out, size_t n) {
    NetUrl b;
    if (!strncasecmp(loc, "http://", 7) || !strncasecmp(loc, "https://", 8)) {
        if ((size_t)snprintf(out, n, "%s", loc) >= n) return NET_ERR_URL;
        return net_parse_url(out, &b);
    }
    if (net_parse_url(base, &b)) return NET_ERR_URL;
    char origin[320];
    if ((b.https && b.port == 443) || (!b.https && b.port == 80)) snprintf(origin, sizeof origin, "%s://%s", b.https ? "https" : "http", b.host);
    else snprintf(origin, sizeof origin, "%s://%s:%d", b.https ? "https" : "http", b.host, b.port);
    int w;
    if (loc[0] == '/' && loc[1] == '/') w = snprintf(out, n, "%s:%s", b.https ? "https" : "http", loc);
    else if (loc[0] == '/') w = snprintf(out, n, "%s%s", origin, loc);
    else {
        size_t dir = strcspn(b.path, "?");
        while (dir > 0 && b.path[dir - 1] != '/') dir--;
        w = snprintf(out, n, "%s%.*s%s", origin, (int)dir, b.path, loc);
    }
    if (w < 0 || (size_t)w >= n) return NET_ERR_URL;
    NetUrl chk;
    return net_parse_url(out, &chk);
}

long net_unchunk(char *b, size_t n) {
    size_t r = 0, w = 0;
    while (r < n) {
        size_t size = 0;
        int digits = 0;
        while (r < n && isxdigit((unsigned char)b[r])) {
            if (size > ((size_t)-1) / 32) return -1;
            size = size * 16 + (size_t)(isdigit((unsigned char)b[r]) ? b[r] - '0' : (tolower((unsigned char)b[r]) - 'a' + 10));
            r++; digits++;
        }
        if (!digits) return -1;
        while (r < n && b[r] != '\n') r++;            /* extensions */
        if (r >= n) return -1;
        r++;
        if (size == 0) return (long)w;
        if (size > n - r) return -1;
        memmove(b + w, b + r, size);
        w += size; r += size;
        if (r < n && b[r] == '\r') r++;
        if (r < n && b[r] == '\n') r++;
    }
    return -1;                                        /* cut off before the last chunk */
}

/* ---------- GET to a file ---------- */

/* Copies chunked data across as it arrives: chunk sizes are read from the stream. */
typedef struct { NetConn *c; char buf[16384]; size_t have, off; unsigned long long room; int capped; time_t deadline; } Rd;
static long rd_fill(Rd *r) {
    if (r->off < r->have) return (long)(r->have - r->off);
    long g = net_read(r->c, r->buf, sizeof r->buf);
    if (g <= 0) return g;
    r->off = 0; r->have = (size_t)g;
    return g;
}
static int rd_line(Rd *r, char *line, size_t n) {
    size_t w = 0;
    for (;;) {
        long g = rd_fill(r);
        if (g < 0) return NET_ERR_IO;
        if (g == 0) return NET_ERR_PROTOCOL;
        char c = r->buf[r->off++];
        if (c == '\n') break;
        if (w + 1 < n) line[w++] = c;
    }
    while (w && line[w - 1] == '\r') w--;
    line[w] = 0;
    return 0;
}
static int copy_n(Rd *r, FILE *f, unsigned long long left, int until_close) {
    while (until_close || left) {
        long g = rd_fill(r);
        if (g < 0) return NET_ERR_IO;
        if (g == 0) return until_close ? 0 : NET_ERR_IO;
        size_t use = (size_t)g;
        if (!until_close && use > left) use = (size_t)left;
        if (r->capped) {
            if (use > r->room) return NET_ERR_TOO_BIG;
            r->room -= use;
        }
        if (r->deadline && time(0) > r->deadline) return NET_ERR_IO;
        if (fwrite(r->buf + r->off, 1, use, f) != use) return NET_ERR_FILE;
        r->off += use;
        if (!until_close) left -= use;
    }
    return 0;
}
static int copy_chunked(Rd *r, FILE *f) {
    char line[128];
    for (;;) {
        int e = rd_line(r, line, sizeof line);
        if (e) return e;
        char *end;
        unsigned long long size = strtoull(line, &end, 16);
        if (end == line) return NET_ERR_PROTOCOL;
        if (size == 0) return 0;
        if ((e = copy_n(r, f, size, 0))) return e;
        if ((e = rd_line(r, line, sizeof line))) return e;
    }
}

int net_get_file(const char *url0, const char *path, const char *cafile, int timeout_s, const char *agent, NetHeaderFn hdr, void *ctx,
                 long long max_bytes, int max_seconds) {
    char url[2400];
    if ((size_t)snprintf(url, sizeof url, "%s", url0) >= sizeof url) return NET_ERR_URL;
    for (int hop = 0; hop <= NET_MAX_REDIRECTS; hop++) {
        NetUrl u;
        if (net_parse_url(url, &u)) return NET_ERR_URL;
        int err = 0;
        NetConn *c = net_open(u.host, u.port, u.https, cafile, timeout_s, &err);
        if (!c) return err;
        const char *extra = hdr ? hdr(ctx, url) : 0;
        char req[3200];
        int rl = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: %s\r\nAccept: */*\r\nConnection: close\r\n%s%s\r\n",
                          u.path, u.host, agent ? agent : "ink", extra ? extra : "", extra ? "\r\n" : "");
        if (rl < 0 || (size_t)rl >= sizeof req) { net_close(c); return NET_ERR_URL; }
        if (net_write(c, req, (size_t)rl)) { net_close(c); return NET_ERR_IO; }

        Rd *r = calloc(1, sizeof *r);
        if (!r) { net_close(c); return NET_ERR_IO; }
        r->c = c;
        r->capped = max_bytes > 0; r->room = max_bytes > 0 ? (unsigned long long)max_bytes : 0;
        r->deadline = max_seconds > 0 ? time(0) + max_seconds : 0;
        char line[2600], loc[2400] = "";
        int status = 0, chunked = 0, have_len = 0, e;
        unsigned long long len = 0;
        size_t total = 0;
        if ((e = rd_line(r, line, sizeof line))) goto bad;
        if (strncasecmp(line, "HTTP/1.", 7) || !strchr(line, ' ')) { e = NET_ERR_PROTOCOL; goto bad; }
        status = atoi(strchr(line, ' ') + 1);
        for (;;) {
            if ((e = rd_line(r, line, sizeof line))) goto bad;
            if (!line[0]) break;
            total += strlen(line);
            if (total > NET_MAX_HEADER) { e = NET_ERR_PROTOCOL; goto bad; }
            if (!strncasecmp(line, "content-length:", 15)) { len = strtoull(line + 15, 0, 10); have_len = 1; }
            else if (!strncasecmp(line, "transfer-encoding:", 18) && strcasestr(line, "chunked")) chunked = 1;
            else if (!strncasecmp(line, "location:", 9)) {
                const char *v = line + 9;
                while (*v == ' ' || *v == '\t') v++;
                snprintf(loc, sizeof loc, "%s", v);
            }
        }
        if ((status == 301 || status == 302 || status == 303 || status == 307 || status == 308) && loc[0]) {
            char next[2400];
            free(r); net_close(c);
            if (net_resolve(url, loc, next, sizeof next)) return NET_ERR_URL;
            if (!net_keeps_tls(url, next)) return NET_ERR_DOWNGRADE;
            snprintf(url, sizeof url, "%s", next);
            continue;
        }
        if (status < 200 || status >= 300) { free(r); net_close(c); return status ? status : NET_ERR_PROTOCOL; }
        if (r->capped && have_len && !chunked && len > r->room) { e = NET_ERR_TOO_BIG; goto bad; }
        FILE *f = fopen(path, "wb");
        if (!f) { e = NET_ERR_FILE; goto bad; }
        e = chunked ? copy_chunked(r, f) : have_len ? copy_n(r, f, len, 0) : copy_n(r, f, 0, 1);
        if (fclose(f) != 0 && !e) e = NET_ERR_FILE;
        if (e) remove(path);
bad:
        free(r);
        net_close(c);
        return e;
    }
    return NET_ERR_TOO_MANY;
}
