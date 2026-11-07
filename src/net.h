/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * net.h -- HTTP and HTTPS, in-process. TLS is Mbed TLS with the certificates in a CA file: the chain and the
 * host name are both checked, and nothing is sent until they have been. There's no way to turn that off.
 * URLs and everything else from a server are untrusted: lengths are bounded, and nothing reaches a shell.
 */
#ifndef NET_H
#define NET_H
#include <stddef.h>

enum { NET_OK = 0, NET_ERR_DNS = -1, NET_ERR_CONNECT = -2, NET_ERR_TLS = -3, NET_ERR_VERIFY = -4, NET_ERR_IO = -5,
       NET_ERR_URL = -6, NET_ERR_PROTOCOL = -7, NET_ERR_FILE = -8, NET_ERR_TOO_MANY = -9, NET_ERR_TOO_BIG = -10, NET_ERR_DOWNGRADE = -11, NET_ERR_BLOCKED = -12 };

typedef struct NetConn NetConn;
/* Connect, and verify if tls. Sets *err. The timeout applies to each step, not the whole conversation. */
NetConn *net_open(const char *host, int port, int tls, const char *cafile, int timeout_s, int *err);
int  net_write(NetConn *c, const void *b, size_t n);       /* all of it, or a negative error */
long net_read(NetConn *c, void *b, size_t n);              /* 0 at the end, or a negative error */
void net_close(NetConn *c);
const char *net_strerror(int err);

typedef struct { int https; char host[256]; int port; char path[2048]; } NetUrl;
int net_parse_url(const char *url, NetUrl *u);             /* 0, or NET_ERR_URL */
/* An http or https redirect target against the URL it came from, into out. 0, or NET_ERR_URL. */
int net_resolve(const char *base, const char *location, char *out, size_t n);

/* Decodes a body written with chunked encoding, in place. Returns its length, or -1 if it's malformed. */
long net_unchunk(char *b, size_t n);

/* Extra header lines for a URL, or 0. Asked for each URL, redirects too, so credentials can go only where they belong. */
typedef const char *(*NetHeaderFn)(void *ctx, const char *url);

/* GET a URL into a file, following redirects, but never from https to http. Returns 0 only for a 2xx, written whole. A
 * positive number is the HTTP status, a negative one a NET_ERR. max_bytes and max_seconds bound the whole body, as a
 * server sets its own pace otherwise. 0 means no bound. */
int net_get_file(const char *url, const char *path, const char *cafile, int timeout_s, const char *agent, NetHeaderFn hdr, void *ctx,
                 long long max_bytes, int max_seconds);
/* 0 if going from one URL to the next would drop TLS. */
int net_keeps_tls(const char *from, const char *to);
/* Does this host name a local address? Refuse those from now on, in this process: a feed from the internet has no
 * business making the device fetch from the owner's own network. */
int  net_host_is_private(const char *host);
void net_block_private(int on);
#endif
