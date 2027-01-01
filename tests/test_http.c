/* test_http.c - HTTP stack tests: buffers, URL, inflate,
 * callbacks, async step/source, redirects, body cap, abort and
 * keep-alive connection reuse against a canned loopback server. */

#include "flare_testkit.h"
#include <ditty/http.h>

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "http_url.h" /* internal URL helpers */
#include "http_inflate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef DITTY_TEST_SRCDIR
#define DITTY_TEST_SRCDIR ".."
#endif

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

static const unsigned char gzip_hello[] = {
    0x1F,
    0x8B,
    0x08,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0xFF,
    0xCB,
    0x48,
    0xCD,
    0xC9,
    0xC9,
    0x57,
    0x48,
    0xC9,
    0x2C,
    0x29,
    0xA9,
    0x54,
    0xC8,
    0x28,
    0x29,
    0x29,
    0xE0,
    0x02,
    0x00,
    0x72,
    0x93,
    0xA8,
    0x68,
    0x11,
    0x00,
    0x00,
    0x00,
};
static const unsigned char zlib_hello[] = {
    0x78,
    0x9C,
    0xCB,
    0x48,
    0xCD,
    0xC9,
    0xC9,
    0x57,
    0x48,
    0xC9,
    0x2C,
    0x29,
    0xA9,
    0x54,
    0xC8,
    0x28,
    0x29,
    0x29,
    0xE0,
    0x02,
    0x00,
    0x3A,
    0xEF,
    0x06,
    0x4D,
};
static const unsigned char raw_deflate_hello[] = {
    0xCB,
    0x48,
    0xCD,
    0xC9,
    0xC9,
    0x57,
    0x48,
    0xC9,
    0x2C,
    0x29,
    0xA9,
    0x54,
    0xC8,
    0x28,
    0x29,
    0x29,
    0xE0,
    0x02,
    0x00,
};
static const char HELLO_PLAIN[] = "hello ditty http\n";

/* ---------------------------------------------------------------- */
/* Unit: buffer + header builder                                     */
/* ---------------------------------------------------------------- */

static void test_buf_reuse(void)
{
    HttpBuf b = { 0 };
    http_buf_puts(&b, "hello");
    ASSERT_EQ(b.len, 5);
    ASSERT_STR_EQ(b.p, "hello");
    size_t cap = b.cap;
    ASSERT_TRUE(cap >= 6);
    http_buf_reset(&b);
    ASSERT_EQ(b.len, 0);
    ASSERT_EQ(b.cap, cap);
    ASSERT_STR_EQ(b.p, "");
    http_buf_add(&b, "a\0b", 3);
    ASSERT_EQ(b.len, 3);
    ASSERT_EQ(b.p[1], '\0');
    ASSERT_EQ(b.p[3], '\0');
    char *s = http_buf_detach(&b);
    ASSERT_NOT_NULL(s);
    ASSERT_EQ(b.p, NULL);
    ASSERT_EQ(b.len, 0);
    free(s);
    http_buf_free(&b);
}

/* ---------------------------------------------------------------- */
/* Unit: URL                                                         */
/* ---------------------------------------------------------------- */

static void test_url(void)
{
    char host[256];
    int port = 0;
    HttpTransportMode mode = HTTP_PLAIN;
    const char *path = NULL;

    ASSERT_EQ(http_url_split("http://[::1]:8080/v1", host, sizeof(host),
                             &port, &mode, &path),
              0);
    ASSERT_STR_EQ(host, "::1");
    ASSERT_EQ(port, 8080);
    ASSERT_EQ(mode, HTTP_PLAIN);
    ASSERT_STR_EQ(path, "/v1");

    ASSERT_EQ(http_url_split("https://example.org", host, sizeof(host),
                             &port, &mode, &path),
              0);
    ASSERT_STR_EQ(host, "example.org");
    ASSERT_EQ(port, 443);
    ASSERT_EQ(mode, HTTP_TLS);
    ASSERT_STR_EQ(path, "");

    HttpBuf o = { 0 };
    const char *base = "https://example.com/a/b/page.html?x=1#f";
    ASSERT_EQ(http_url_resolve(base, "/root/p?q=2", &o), 0);
    ASSERT_STR_EQ(o.p, "https://example.com/root/p?q=2");
    ASSERT_EQ(http_url_resolve(base, "../up.html", &o), 0);
    ASSERT_STR_EQ(o.p, "https://example.com/a/up.html");
    ASSERT_EQ(http_url_resolve(base, "//cdn.example.org/lib.js", &o), 0);
    ASSERT_STR_EQ(o.p, "https://cdn.example.org/lib.js");
    ASSERT_EQ(http_url_resolve(NULL, "https://example.com/café", &o), 0);
    ASSERT_STR_EQ(o.p, "https://example.com/caf%C3%A9");
    ASSERT_EQ(http_url_resolve(base, "javascript:alert(1)", &o), -1);
    ASSERT_EQ(http_url_resolve(base, "http://u:p@h/x", &o), -1);
    http_buf_free(&o);
}

/* ---------------------------------------------------------------- */
/* Unit: gzip/deflate inflater                                       */
/* ---------------------------------------------------------------- */

static long decode_inflate(const unsigned char *blob, size_t blen,
                           int deflate, char *out, size_t cap)
{
    HttpInflate *inf = deflate ? http_inflate_new_deflate(4096)
                               : http_inflate_new(4096);
    ASSERT_NOT_NULL(inf);
    const char *err = NULL;
    for (size_t i = 0; i < blen; i++) {
        if (http_inflate_feed(inf, blob + i, 1, &err) != 0)
            abort();
    }
    size_t got = 0;
    for (;;) {
        long d = http_inflate_drain(inf, (uint8_t *)out + got, cap - got, &err);
        ASSERT_TRUE(d >= 0);
        if (d == 0)
            break;
        got += (size_t)d;
    }
    ASSERT_EQ(http_inflate_finish(inf, &err), 0);
    http_inflate_free(inf);
    return (long)got;
}

static void test_inflate(void)
{
    char out[256];
    long n = decode_inflate(gzip_hello, sizeof(gzip_hello), 0, out, sizeof(out));
    ASSERT_EQ(n, (long)strlen(HELLO_PLAIN));
    ASSERT_MEM_EQ(out, HELLO_PLAIN, (size_t)n);

    n = decode_inflate(zlib_hello, sizeof(zlib_hello), 1, out, sizeof(out));
    ASSERT_EQ(n, (long)strlen(HELLO_PLAIN));
    ASSERT_MEM_EQ(out, HELLO_PLAIN, (size_t)n);

    n = decode_inflate(raw_deflate_hello, sizeof(raw_deflate_hello), 1, out,
                       sizeof(out));
    ASSERT_EQ(n, (long)strlen(HELLO_PLAIN));
    ASSERT_MEM_EQ(out, HELLO_PLAIN, (size_t)n);

    /* Bad magic must be a named error (a gzip header needs 10 bytes
     * before the magic is judged). */
    unsigned char bad[12] = { 0 };
    HttpInflate *inf = http_inflate_new(1024);
    const char *err = NULL;
    ASSERT_EQ(http_inflate_feed(inf, bad, sizeof(bad), &err), -1);
    ASSERT_NOT_NULL(err);
    http_inflate_free(inf);
}

/* The decoder must not retain its output: build ~1 MiB of 'a' as one raw
 * fixed-Huffman block, feed it in small slices, drain, check the bound. */
static void put_bits(unsigned char *buf, size_t *bit, unsigned v, int n,
                     int msb_first)
{
    for (int i = 0; i < n; i++, (*bit)++) {
        int b = (v >> (msb_first ? n - 1 - i : i)) & 1;
        buf[*bit / 8] |= (unsigned char)(b << (*bit % 8));
    }
}

static void test_inflate_bounded_history(void)
{
    enum
    {
        MATCHES = 4000
    };
    static unsigned char in[8192];
    size_t bit = 0;
    put_bits(in, &bit, 1, 1, 0);    /* BFINAL */
    put_bits(in, &bit, 1, 2, 0);    /* BTYPE = fixed */
    put_bits(in, &bit, 0x91, 8, 1); /* literal 'a' */
    for (int i = 0; i < MATCHES; i++) {
        put_bits(in, &bit, 0xC5, 8, 1); /* length 258 */
        put_bits(in, &bit, 0, 5, 1);    /* distance 1 */
    }
    put_bits(in, &bit, 0, 7, 1); /* end of block */
    size_t len = (bit + 7) / 8;

    HttpInflate *inf = http_inflate_new_deflate((size_t)-1);
    ASSERT_NOT_NULL(inf);
    const char *err = NULL;
    size_t total = 0;
    for (size_t off = 0; off < len; off += 64) {
        size_t n = len - off < 64 ? len - off : 64;
        ASSERT_EQ(http_inflate_feed(inf, in + off, n, &err), 0);
        uint8_t out[4096];
        long d;
        while ((d = http_inflate_drain(inf, out, sizeof(out), &err)) > 0) {
            for (long i = 0; i < d; i++)
                ASSERT_EQ(out[i], 'a');
            total += (size_t)d;
        }
        ASSERT_TRUE(d == 0);
    }
    ASSERT_EQ(http_inflate_finish(inf, &err), 0);
    ASSERT_TRUE(total == 1u + 258u * MATCHES);
    ASSERT_TRUE(http_inflate_history_cap(inf) <= 128u * 1024u);
    http_inflate_free(inf);
}

/* ---------------------------------------------------------------- */
/* Canned loopback server (POSIX tests only)                        */
/* ---------------------------------------------------------------- */

#ifndef _WIN32

typedef struct ServerReply
{
    const char *data;
    size_t len;
} ServerReply;

typedef struct Server
{
    pid_t pid;
    int port;
} Server;

static int write_all(int fd, const char *p, size_t n)
{
    while (n > 0) {
        ssize_t w = send(fd, p, n, 0);
        if (w <= 0)
            return -1;
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

/* Fork a child that accepts connections on a loopback listener and
 * answers each complete request head with the next canned reply. A
 * reply can be binary (gzip). `max_conns` caps accepted connections
 * (0 = unlimited) so a keep-alive test can prove reuse. */
static int listen_loopback(int *port_out)
{
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_TRUE(lfd >= 0);
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = 0;
    ASSERT_EQ(bind(lfd, (struct sockaddr *)&a, sizeof(a)), 0);
    ASSERT_EQ(listen(lfd, 8), 0);
    socklen_t alen = sizeof(a);
    ASSERT_EQ(getsockname(lfd, (struct sockaddr *)&a, &alen), 0);
    *port_out = ntohs(a.sin_port);
    return lfd;
}

static Server server_start(const ServerReply *replies, int n_replies,
                           int max_conns)
{
    int port = 0;
    int lfd = listen_loopback(&port);
    pid_t pid = fork();
    ASSERT_TRUE(pid >= 0);
    if (pid == 0) {
        signal(SIGPIPE, SIG_IGN);
        alarm(10);
        int served = 0;
        int conns = 0;
        while (served < n_replies) {
            if (max_conns > 0 && conns >= max_conns)
                break;
            int cfd = accept(lfd, NULL, NULL);
            if (cfd < 0)
                break;
            conns++;
            while (served < n_replies) {
                char req[4096];
                size_t len = 0;
                int complete = 0;
                while (len < sizeof(req)) {
                    ssize_t r = recv(cfd, req + len, sizeof(req) - len, 0);
                    if (r <= 0)
                        break;
                    len += (size_t)r;
                    if (len >= 4 &&
                        memcmp(req + len - 4, "\r\n\r\n", 4) == 0) {
                        complete = 1;
                        break;
                    }
                }
                if (!complete)
                    break; /* client closed (or head too large) */
                const ServerReply *rep = &replies[served++];
                if (write_all(cfd, rep->data, rep->len) != 0)
                    break;
            }
            close(cfd);
        }
        close(lfd);
        _exit(served == n_replies ? 0 : 1);
    }
    close(lfd);
    Server s = { pid, port };
    return s;
}

static void server_stop(Server s)
{
    kill(s.pid, SIGTERM);
    int st;
    waitpid(s.pid, &st, 0);
}

/* ---------------------------------------------------------------- */
/* Local TLS server + client test (mbedTLS builds)                     */
/* ---------------------------------------------------------------- */

#if defined(DITTY_TLS_MBEDTLS)
#include <errno.h>
#include <mbedtls/version.h>
#if MBEDTLS_VERSION_NUMBER < 0x04000000
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#endif
#include <psa/crypto.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

typedef struct TlsServer
{
    pid_t pid;
    int port;
} TlsServer;

static void tls_child_exit(int lfd, int code)
{
    close(lfd);
    _exit(code);
}

static int g_tls_notify = 1;

static TlsServer tls_server_start(const ServerReply *rep, const char *cert,
                                  const char *key)
{
    int port = 0;
    int lfd = listen_loopback(&port);
    pid_t pid = fork();
    ASSERT_TRUE(pid >= 0);
    if (pid == 0) {
        signal(SIGPIPE, SIG_IGN);
        alarm(10);
        int cfd = accept(lfd, NULL, NULL);
        if (cfd < 0)
            tls_child_exit(lfd, 2);
        int ok = 0;
        mbedtls_ssl_context ssl;
        mbedtls_ssl_config conf;
        mbedtls_x509_crt srvcert;
        mbedtls_pk_context pkey;
#if MBEDTLS_VERSION_NUMBER < 0x04000000
        mbedtls_entropy_context entropy;
        mbedtls_ctr_drbg_context drbg;
#endif
        mbedtls_ssl_init(&ssl);
        mbedtls_ssl_config_init(&conf);
        mbedtls_x509_crt_init(&srvcert);
        mbedtls_pk_init(&pkey);
        int ret = psa_crypto_init() == PSA_SUCCESS ? 0 : -1;
#if MBEDTLS_VERSION_NUMBER < 0x04000000
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&drbg);
        if (ret == 0)
            ret = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy,
                                        (const unsigned char *)"http-test", 9);
#endif
        if (ret == 0)
            ret = mbedtls_x509_crt_parse_file(&srvcert, cert);
        if (ret == 0) {
#if MBEDTLS_VERSION_NUMBER >= 0x03000000 && MBEDTLS_VERSION_NUMBER < 0x04000000
            ret = mbedtls_pk_parse_keyfile(&pkey, key, NULL,
                                           mbedtls_ctr_drbg_random, &drbg);
#else
            ret = mbedtls_pk_parse_keyfile(&pkey, key, NULL);
#endif
        }
        if (ret == 0)
            ret = mbedtls_ssl_config_defaults(
                &conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
                MBEDTLS_SSL_PRESET_DEFAULT);
        if (ret == 0) {
#if MBEDTLS_VERSION_NUMBER < 0x04000000
            mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
#endif
            ret = mbedtls_ssl_conf_own_cert(&conf, &srvcert, &pkey);
        }
        if (ret == 0)
            ret = mbedtls_ssl_setup(&ssl, &conf);
        mbedtls_net_context net;
        net.fd = cfd;
        if (ret == 0)
            mbedtls_ssl_set_bio(&ssl, &net, mbedtls_net_send,
                                mbedtls_net_recv, NULL);
        while (ret == 0) {
            ret = mbedtls_ssl_handshake(&ssl);
            if (ret != MBEDTLS_ERR_SSL_WANT_READ &&
                ret != MBEDTLS_ERR_SSL_WANT_WRITE)
                break;
        }
        if (ret == 0) {
            char req[4096];
            size_t len = 0;
            int complete = 0;
            while (len < sizeof(req)) {
                int n = mbedtls_ssl_read(&ssl, (unsigned char *)req + len,
                                         sizeof(req) - len);
                if (n <= 0)
                    break;
                len += (size_t)n;
                if (len >= 4 && memcmp(req + len - 4, "\r\n\r\n", 4) == 0) {
                    complete = 1;
                    break;
                }
            }
            if (complete) {
                size_t off = 0;
                while (off < rep->len) {
                    int n = mbedtls_ssl_write(&ssl,
                                              (const unsigned char *)rep->data + off,
                                              rep->len - off);
                    if (n <= 0)
                        break;
                    off += (size_t)n;
                }
                ok = off == rep->len;
            }
            if (g_tls_notify)
                mbedtls_ssl_close_notify(&ssl);
        }
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_config_free(&conf);
        mbedtls_x509_crt_free(&srvcert);
        mbedtls_pk_free(&pkey);
#if MBEDTLS_VERSION_NUMBER < 0x04000000
        mbedtls_ctr_drbg_free(&drbg);
        mbedtls_entropy_free(&entropy);
#endif
        close(cfd);
        tls_child_exit(lfd, ok ? 0 : 1);
    }
    close(lfd);
    TlsServer s = { pid, port };
    return s;
}

static void tls_server_stop(TlsServer s)
{
    kill(s.pid, SIGTERM);
    int st;
    waitpid(s.pid, &st, 0);
}

#endif /* DITTY_TLS_MBEDTLS */

/* ---------------------------------------------------------------- */
/* Callback-driven HTTP request tests                                */
/* ---------------------------------------------------------------- */

typedef struct CallbackLog
{
    int headers;
    int done;
    int body_calls;
    int abort_after;
    int free_in_done; /* free the request from on_done */
    int status;
    HttpStatus done_status;
    HttpBuf body;
    HttpBuf seen_body; /* on_body chunks */
    char content_type[128];
    char detail[HTTP_ERR_DETAIL_MAX];
} CallbackLog;

static void cb_headers(void *ud, HttpRequest *req, const HttpHead *head)
{
    (void)req;
    CallbackLog *l = ud;
    l->headers++;
    l->status = head->status;
    if (head->content_type)
        snprintf(l->content_type, sizeof(l->content_type), "%s",
                 head->content_type);
}

static int cb_body(void *ud, HttpRequest *req, const char *data, size_t len)
{
    (void)req;
    CallbackLog *l = ud;
    l->body_calls++;
    http_buf_add(&l->seen_body, data, len);
    if (l->abort_after > 0 && l->body_calls >= l->abort_after)
        return 1;
    return 0;
}

static void cb_done(void *ud, HttpRequest *req, HttpStatus status,
                    const char *detail)
{
    CallbackLog *l = ud;
    l->done++;
    l->done_status = status;
    snprintf(l->detail, sizeof(l->detail), "%s", detail ? detail : "");
    if (l->free_in_done)
        http_request_free(req);
}

static CallbackLog log_new(void)
{
    CallbackLog l;
    memset(&l, 0, sizeof(l));
    return l;
}

#if defined(DITTY_TLS_MBEDTLS)
static void https_get(const char *resp, int notify, int trust, HttpStatus want,
                      const char *err_part)
{
    char cert[512], key[512], url[128], err[256] = "";
    snprintf(cert, sizeof(cert), "%s/tests/fixtures/http_test_cert.pem",
             DITTY_TEST_SRCDIR);
    snprintf(key, sizeof(key), "%s/tests/fixtures/http_test_key.pem",
             DITTY_TEST_SRCDIR);
    g_tls_notify = notify;
    ServerReply rep = { resp, strlen(resp) };
    TlsServer srv = tls_server_start(&rep, cert, key);
    snprintf(url, sizeof(url), "https://localhost:%d/tls", srv.port);
    DittyTlsConfig *tls =
        ditty_tls_config_new(trust ? cert : NULL, err, sizeof(err));
    ASSERT_NOT_NULL(tls);
    HttpClientConfig cfg = { .tls = tls };
    HttpClient *client = http_client_new(&cfg);
    HttpRequestOptions opts = { .url = url, .timeout_ms = 5000 };
    HttpRequest *req = http_request_start(client, &opts, NULL);
    ASSERT_NOT_NULL(req);
    ASSERT_EQ(http_request_run(req), want);
    if (err_part)
        ASSERT_TRUE(strstr(http_request_error(req), err_part) != NULL);
    http_client_free(client);
    ditty_tls_config_free(tls);
    tls_server_stop(srv);
    g_tls_notify = 1;
}

#define SIZED                                                           \
    "HTTP/1.1 200 OK\r\nContent-Length: 6\r\nConnection: close\r\n\r\n" \
    "secure"
#define UNSIZED "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\nsecure"

static void test_https_request(void)
{
    https_get(SIZED, 1, 1, HTTP_OK, NULL);
    https_get(SIZED, 0, 1, HTTP_OK, NULL); /* framed: close_notify optional */
    https_get(UNSIZED, 1, 1, HTTP_OK, NULL);
    https_get(UNSIZED, 0, 1, HTTP_ERR_CLOSED, "close_notify");
    https_get(SIZED, 1, 0, HTTP_ERR_TLS, "not trusted");
}
#endif

static void test_plain_get_and_async_step(void)
{
    const char *resp =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: text/plain\r\n"
        "Content-Length: 11\r\n"
        "X-Test: yes\r\n"
        "Connection: close\r\n"
        "\r\n"
        "hello world";
    ServerReply rep = { resp, strlen(resp) };
    Server srv = server_start(&rep, 1, 0);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/path?x=1", srv.port);

    HttpClient *client = http_client_new(NULL);
    ASSERT_NOT_NULL(client);
    CallbackLog l = log_new();
    HttpCallbacks cb = { &l, cb_headers, cb_body, cb_done };
    HttpRequestOptions opts = { 0 };
    opts.url = url;
    HttpRequest *req = http_request_start(client, &opts, &cb);
    ASSERT_NOT_NULL(req);

    /* The async contract: start is non-blocking, a source exists while
     * the connection is in flight, and step() is what makes progress. */
    HttpSource src;
    while (!http_request_source(req, &src))
        ASSERT_EQ(http_request_step(req), HTTP_PENDING);
    ASSERT_TRUE(src.handle >= 0);
    ASSERT_TRUE((src.flags & (HTTP_IO_READ | HTTP_IO_WRITE)) != 0);
    HttpStatus st = http_request_step(req);
    ASSERT_TRUE(st == HTTP_PENDING || st == HTTP_OK);

    st = http_request_run(req);
    ASSERT_EQ(st, HTTP_OK);
    ASSERT_EQ(http_request_status(req), HTTP_OK);
    ASSERT_EQ(l.headers, 1);
    ASSERT_EQ(l.done, 1);
    ASSERT_EQ(l.done_status, HTTP_OK);
    ASSERT_EQ(l.status, 200);
    ASSERT_STR_EQ(l.content_type, "text/plain");
    ASSERT_EQ((int)l.seen_body.len, 11);
    ASSERT_MEM_EQ(l.seen_body.p, "hello world", 11);
    ASSERT_EQ(http_request_http_status(req), 200);
    ASSERT_STR_EQ(http_request_header(req, "x-test"), "yes");
    ASSERT_STR_EQ(http_request_header(req, "content-type"), "text/plain");
    const HttpBuf *body = http_request_body(req);
    ASSERT_NOT_NULL(body);
    ASSERT_EQ((int)body->len, 11);
    ASSERT_MEM_EQ(body->p, "hello world", 11);
    ASSERT_STR_EQ(http_request_final_url(req), url);
    const HttpHead *head = http_request_head(req);
    ASSERT_NOT_NULL(head);
    ASSERT_EQ(head->status, 200);
    ASSERT_EQ(head->content_length, 11);
    ASSERT_EQ(head->chunked, 0);

    http_request_free(req);
    http_request_free(req); /* double free guarded */
    http_buf_free(&l.body);
    http_buf_free(&l.seen_body);
    http_client_free(client);
    server_stop(srv);
}

static void build_chunked_gzip(HttpBuf *out, const char *trailer_name,
                               const char *trailer_val)
{
    http_buf_puts(out,
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: application/octet-stream\r\n"
                  "Content-Encoding: gzip\r\n"
                  "Transfer-Encoding: chunked\r\n"
                  "Connection: close\r\n"
                  "\r\n");
    char chunk[32];
    snprintf(chunk, sizeof(chunk), "%zx\r\n", sizeof(gzip_hello));
    http_buf_puts(out, chunk);
    http_buf_add(out, (const char *)gzip_hello, sizeof(gzip_hello));
    http_buf_puts(out, "\r\n0\r\n");
    if (trailer_name) {
        http_buf_puts(out, trailer_name);
        http_buf_puts(out, ": ");
        http_buf_puts(out, trailer_val);
        http_buf_puts(out, "\r\n");
    }
    http_buf_puts(out, "\r\n");
}

static void test_chunked_gzip_trailers(void)
{
    HttpBuf resp = { 0 };
    build_chunked_gzip(&resp, "X-Trailer", "done");
    ServerReply rep = { resp.p, resp.len };
    Server srv = server_start(&rep, 1, 0);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/gz", srv.port);

    HttpClient *client = http_client_new(NULL);
    CallbackLog l = log_new();
    HttpCallbacks cb = { &l, cb_headers, cb_body, cb_done };
    HttpRequestOptions opts = { 0 };
    opts.url = url;
    opts.stream = 1; /* do not collect into the request body */
    HttpRequest *req = http_request_start(client, &opts, &cb);
    ASSERT_NOT_NULL(req);
    ASSERT_EQ(http_request_run(req), HTTP_OK);
    ASSERT_EQ(l.status, 200);
    ASSERT_EQ((int)l.seen_body.len, (int)strlen(HELLO_PLAIN));
    ASSERT_MEM_EQ(l.seen_body.p, HELLO_PLAIN, strlen(HELLO_PLAIN));
    ASSERT_EQ(http_request_body(req)->len, 0); /* streaming: not collected */
    ASSERT_STR_EQ(http_request_header(req, "x-trailer"), "done");
    ASSERT_EQ((int)http_request_header_count(req), 5);
    http_request_free(req);
    http_buf_free(&l.seen_body);
    http_client_free(client);
    server_stop(srv);
    http_buf_free(&resp);
}

static void test_redirect(void)
{
    const char *r1 =
        "HTTP/1.1 302 Found\r\n"
        "Location: /final\r\n"
        "Content-Length: 0\r\n"
        "Connection: close\r\n"
        "\r\n";
    const char *r2 =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: text/plain\r\n"
        "Content-Length: 4\r\n"
        "Connection: close\r\n"
        "\r\n"
        "Done";
    ServerReply reps[2] = { { r1, strlen(r1) }, { r2, strlen(r2) } };
    Server srv = server_start(reps, 2, 0);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/start", srv.port);

    HttpClient *client = http_client_new(NULL);
    CallbackLog l = log_new();
    HttpCallbacks cb = { &l, cb_headers, cb_body, cb_done };
    HttpRequestOptions opts = { 0 };
    opts.url = url;
    opts.max_redirects = 3;
    HttpRequest *req = http_request_start(client, &opts, &cb);
    ASSERT_NOT_NULL(req);
    ASSERT_EQ(http_request_run(req), HTTP_OK);
    ASSERT_EQ(l.headers, 1); /* only the final response hits on_headers */
    ASSERT_EQ(l.status, 200);
    ASSERT_EQ(http_request_http_status(req), 200);
    ASSERT_EQ((int)http_request_body(req)->len, 4);
    ASSERT_MEM_EQ(http_request_body(req)->p, "Done", 4);
    char want[128];
    snprintf(want, sizeof(want), "http://127.0.0.1:%d/final", srv.port);
    ASSERT_STR_EQ(http_request_final_url(req), want);
    http_request_free(req);
    http_buf_free(&l.seen_body);
    http_client_free(client);
    server_stop(srv);
}

static void test_head_bodyless(void)
{
    /* A HEAD response advertises Content-Length but carries no body; the
     * request completes once the head is parsed. */
    const char *resp =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: text/plain\r\n"
        "Content-Length: 1234\r\n"
        "Connection: close\r\n"
        "\r\n";
    ServerReply rep = { resp, strlen(resp) };
    Server srv = server_start(&rep, 1, 0);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/head", srv.port);

    HttpClient *client = http_client_new(NULL);
    CallbackLog l = log_new();
    HttpCallbacks cb = { &l, cb_headers, cb_body, cb_done };
    HttpRequestOptions opts = { 0 };
    opts.url = url;
    opts.method = "HEAD";
    HttpRequest *req = http_request_start(client, &opts, &cb);
    ASSERT_NOT_NULL(req);
    ASSERT_EQ(http_request_run(req), HTTP_OK);
    ASSERT_EQ(l.headers, 1);
    ASSERT_EQ(l.status, 200);
    ASSERT_EQ(l.done, 1);
    ASSERT_EQ(l.body_calls, 0);
    ASSERT_EQ(http_request_http_status(req), 200);
    const HttpHead *head = http_request_head(req);
    ASSERT_NOT_NULL(head);
    ASSERT_EQ(head->content_length, 1234);
    ASSERT_EQ((int)http_request_body(req)->len, 0);
    http_request_free(req);
    http_buf_free(&l.seen_body);
    http_client_free(client);
    server_stop(srv);
}

static void test_interim_100_skipped(void)
{
    /* The client never sends Expect: 100-continue, but a server (or
     * proxy) may still emit an interim 1xx head; it is skipped and the
     * final response is delivered. */
    const char *resp =
        "HTTP/1.1 100 Continue\r\n"
        "\r\n"
        "HTTP/1.1 200 OK\r\n"
        "Content-Length: 2\r\n"
        "Connection: close\r\n"
        "\r\n"
        "ok";
    ServerReply rep = { resp, strlen(resp) };
    Server srv = server_start(&rep, 1, 0);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/continue", srv.port);

    HttpClient *client = http_client_new(NULL);
    CallbackLog l = log_new();
    HttpCallbacks cb = { &l, cb_headers, cb_body, cb_done };
    HttpRequestOptions opts = { 0 };
    opts.url = url;
    HttpRequest *req = http_request_start(client, &opts, &cb);
    ASSERT_NOT_NULL(req);
    ASSERT_EQ(http_request_run(req), HTTP_OK);
    ASSERT_EQ(l.headers, 1); /* only the final head reaches on_headers */
    ASSERT_EQ(l.status, 200);
    ASSERT_EQ((int)http_request_body(req)->len, 2);
    ASSERT_MEM_EQ(http_request_body(req)->p, "ok", 2);
    http_request_free(req);
    http_buf_free(&l.seen_body);
    http_client_free(client);
    server_stop(srv);
}

static void test_303_redirect(void)
{
    /* 303 with GET stays GET and follows Location. */
    const char *r1 =
        "HTTP/1.1 303 See Other\r\n"
        "Location: /final\r\n"
        "Content-Length: 0\r\n"
        "Connection: close\r\n"
        "\r\n";
    const char *r2 =
        "HTTP/1.1 200 OK\r\n"
        "Content-Length: 4\r\n"
        "Connection: close\r\n"
        "\r\n"
        "Done";
    ServerReply reps[2] = { { r1, strlen(r1) }, { r2, strlen(r2) } };
    Server srv = server_start(reps, 2, 0);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/start", srv.port);

    HttpClient *client = http_client_new(NULL);
    CallbackLog l = log_new();
    HttpCallbacks cb = { &l, cb_headers, cb_body, cb_done };
    HttpRequestOptions opts = { 0 };
    opts.url = url;
    opts.max_redirects = 1;
    HttpRequest *req = http_request_start(client, &opts, &cb);
    ASSERT_NOT_NULL(req);
    ASSERT_EQ(http_request_run(req), HTTP_OK);
    ASSERT_EQ(l.headers, 1);
    ASSERT_EQ(l.status, 200);
    ASSERT_EQ((int)http_request_body(req)->len, 4);
    ASSERT_MEM_EQ(http_request_body(req)->p, "Done", 4);
    char want[128];
    snprintf(want, sizeof(want), "http://127.0.0.1:%d/final", srv.port);
    ASSERT_STR_EQ(http_request_final_url(req), want);
    http_request_free(req);
    http_buf_free(&l.seen_body);
    http_client_free(client);
    server_stop(srv);
}

static void test_body_cap(void)
{
    const char *resp =
        "HTTP/1.1 200 OK\r\n"
        "Content-Length: 10\r\n"
        "Connection: close\r\n"
        "\r\n"
        "0123456789";
    ServerReply rep = { resp, strlen(resp) };

    /* Truncate mode: keep body_max and complete OK. */
    Server srv = server_start(&rep, 1, 0);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/body", srv.port);
    HttpClient *client = http_client_new(NULL);
    CallbackLog l = log_new();
    HttpCallbacks cb = { &l, cb_headers, cb_body, cb_done };
    HttpRequestOptions opts = { 0 };
    opts.url = url;
    opts.body_max = 4;
    opts.body_truncate = 1;
    HttpRequest *req = http_request_start(client, &opts, &cb);
    ASSERT_NOT_NULL(req);
    ASSERT_EQ(http_request_run(req), HTTP_OK);
    ASSERT_EQ((int)http_request_body(req)->len, 4);
    ASSERT_MEM_EQ(http_request_body(req)->p, "0123", 4);
    ASSERT_EQ(http_request_body_truncated(req), 1);
    http_request_free(req);
    http_buf_free(&l.seen_body);
    http_client_free(client);
    server_stop(srv);

    /* Fail mode: over-cap body is an error. */
    srv = server_start(&rep, 1, 0);
    client = http_client_new(NULL);
    l = log_new();
    cb = (HttpCallbacks){ &l, cb_headers, cb_body, cb_done };
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/body", srv.port);
    opts = (HttpRequestOptions){ 0 };
    opts.url = url;
    opts.body_max = 4;
    opts.body_truncate = 0;
    req = http_request_start(client, &opts, &cb);
    ASSERT_NOT_NULL(req);
    ASSERT_EQ(http_request_run(req), HTTP_ERR_BODY_LIMIT);
    ASSERT_EQ(l.done, 1);
    ASSERT_EQ(l.done_status, HTTP_ERR_BODY_LIMIT);
    http_request_free(req);
    http_buf_free(&l.seen_body);
    http_client_free(client);
    server_stop(srv);
}

static void test_body_abort_callback(void)
{
    const char *resp =
        "HTTP/1.1 200 OK\r\n"
        "Content-Length: 20\r\n"
        "Connection: close\r\n"
        "\r\n"
        "abcdefghijklmnopqrst";
    ServerReply rep = { resp, strlen(resp) };
    Server srv = server_start(&rep, 1, 0);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/abort", srv.port);
    HttpClient *client = http_client_new(NULL);
    CallbackLog l = log_new();
    l.abort_after = 1;
    HttpCallbacks cb = { &l, cb_headers, cb_body, cb_done };
    HttpRequestOptions opts = { 0 };
    opts.url = url;
    HttpRequest *req = http_request_start(client, &opts, &cb);
    ASSERT_NOT_NULL(req);
    ASSERT_EQ(http_request_run(req), HTTP_ERR_ABORTED);
    ASSERT_EQ(l.done, 1);
    ASSERT_EQ(l.done_status, HTTP_ERR_ABORTED);
    http_request_free(req);
    http_buf_free(&l.seen_body);
    http_client_free(client);
    server_stop(srv);
}

static void test_keepalive_reuse(void)
{
    const char *r1 =
        "HTTP/1.1 200 OK\r\n"
        "Content-Length: 1\r\n"
        "Connection: keep-alive\r\n"
        "\r\nA";
    const char *r2 =
        "HTTP/1.1 200 OK\r\n"
        "Content-Length: 1\r\n"
        "Connection: keep-alive\r\n"
        "\r\nB";
    ServerReply reps[2] = { { r1, strlen(r1) }, { r2, strlen(r2) } };
    /* max_conns=1: if the client does not reuse the pooled connection,
     * the second request is refused and the test fails. */
    Server srv = server_start(reps, 2, 1);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/keep", srv.port);

    HttpClientConfig cfg = { 0 };
    cfg.keepalive = 1;
    HttpClient *client = http_client_new(&cfg);
    for (int i = 0; i < 2; i++) {
        CallbackLog l = log_new();
        HttpCallbacks cb = { &l, cb_headers, cb_body, cb_done };
        HttpRequestOptions opts = { 0 };
        opts.url = url;
        HttpRequest *req = http_request_start(client, &opts, &cb);
        ASSERT_NOT_NULL(req);
        ASSERT_EQ(http_request_run(req), HTTP_OK);
        ASSERT_EQ(http_request_body(req)->len, 1);
        ASSERT_EQ(http_request_body(req)->p[0], i == 0 ? 'A' : 'B');
        http_request_free(req);
        http_buf_free(&l.seen_body);
    }
    http_client_free(client);
    server_stop(srv);
}

static void test_cancel_and_reuse(void)
{
    const char *resp =
        "HTTP/1.1 200 OK\r\n"
        "Content-Length: 2\r\n"
        "Connection: close\r\n"
        "\r\nok";
    ServerReply rep = { resp, strlen(resp) };
    Server srv = server_start(&rep, 1, 0);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/cancel", srv.port);

    HttpClient *client = http_client_new(NULL);
    CallbackLog quiet = log_new();
    HttpCallbacks cb = { &quiet, cb_headers, cb_body, cb_done };
    HttpRequestOptions opts = { 0 };
    opts.url = url;
    HttpRequest *req = http_request_start(client, &opts, &cb);
    ASSERT_NOT_NULL(req);
    http_request_cancel(req);
    /* The silent cancel fires no callback at all. */
    ASSERT_EQ(quiet.headers, 0);
    ASSERT_EQ(quiet.body_calls, 0);
    ASSERT_EQ(quiet.done, 0);
    ASSERT_EQ(http_request_status(req), HTTP_ERR_CANCELLED);
    ASSERT_EQ(http_request_step(req), HTTP_ERR_CANCELLED);
    ASSERT_EQ(http_request_source(req, &(HttpSource){ 0 }), 0);
    http_request_free(req);

    /* The freed request object (and its buffers) are reused for the
     * next request on the same client. */
    CallbackLog l = log_new();
    cb = (HttpCallbacks){ &l, cb_headers, cb_body, cb_done };
    req = http_request_start(client, &opts, &cb);
    ASSERT_NOT_NULL(req);
    ASSERT_EQ(http_request_run(req), HTTP_OK);
    ASSERT_EQ((int)http_request_body(req)->len, 2);
    ASSERT_MEM_EQ(http_request_body(req)->p, "ok", 2);
    http_request_free(req);
    http_buf_free(&l.seen_body);
    http_client_free(client);
    server_stop(srv);
}

/* http_request_cancel_notify(): the notifying cancel fires on_done exactly
 * once with HTTP_ERR_CANCELLED, from inside the call, and stays idempotent. */
static void test_cancel_notify(void)
{
    /* A listener that never accepts: the client's connect and send complete
     * in the kernel, and the request parks waiting for a response head. */
    int port = 0;
    int lfd = listen_loopback(&port);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/cancel", port);

    HttpClient *client = http_client_new(NULL);
    ASSERT_NOT_NULL(client);
    CallbackLog l = log_new();
    HttpCallbacks cb = { &l, cb_headers, cb_body, cb_done };
    HttpRequestOptions opts = { 0 };
    opts.url = url;
    HttpRequest *req = http_request_start(client, &opts, &cb);
    ASSERT_NOT_NULL(req);
    ASSERT_EQ(http_request_step(req), HTTP_PENDING);
    ASSERT_EQ(l.done, 0);

    http_request_cancel_notify(req);
    ASSERT_EQ(l.done, 1);
    ASSERT_EQ(l.done_status, HTTP_ERR_CANCELLED);
    ASSERT_STR_EQ(l.detail, "cancelled");
    ASSERT_EQ(http_request_status(req), HTTP_ERR_CANCELLED);
    ASSERT_EQ(http_request_step(req), HTTP_ERR_CANCELLED);

    /* Idempotent: a second cancel and any later step fire nothing more. */
    http_request_cancel_notify(req);
    ASSERT_EQ(l.done, 1);
    ASSERT_EQ(http_request_step(req), HTTP_ERR_CANCELLED);
    ASSERT_EQ(l.done, 1);
    HttpSource src;
    ASSERT_EQ(http_request_source(req, &src), 0);
    http_request_free(req);

    /* Not active at all: a fresh request cancelled before any step, with
     * an on_done that frees the request (the callback runs last). */
    CallbackLog freed = log_new();
    freed.free_in_done = 1;
    HttpCallbacks cb2 = { &freed, cb_headers, cb_body, cb_done };
    req = http_request_start(client, &opts, &cb2);
    ASSERT_NOT_NULL(req);
    http_request_cancel_notify(req);
    ASSERT_EQ(freed.done, 1);
    ASSERT_EQ(freed.done_status, HTTP_ERR_CANCELLED);

    /* A completed request is not re-notified. */
    close(lfd);
    const char *resp =
        "HTTP/1.1 200 OK\r\n"
        "Content-Length: 2\r\n"
        "Connection: close\r\n"
        "\r\nok";
    ServerReply rep = { resp, strlen(resp) };
    Server srv = server_start(&rep, 1, 0);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/done", srv.port);
    CallbackLog done = log_new();
    HttpCallbacks cb3 = { &done, cb_headers, cb_body, cb_done };
    opts.url = url;
    req = http_request_start(client, &opts, &cb3);
    ASSERT_NOT_NULL(req);
    ASSERT_EQ(http_request_run(req), HTTP_OK);
    ASSERT_EQ(done.done, 1);
    ASSERT_EQ(done.done_status, HTTP_OK);
    http_request_cancel_notify(req);
    ASSERT_EQ(done.done, 1);
    ASSERT_EQ(done.done_status, HTTP_OK);
    http_request_free(req);
    http_buf_free(&done.seen_body);
    http_client_free(client);
    server_stop(srv);
}

static int slow_resolve(void *ud, const char *host, int port, DittyAddr *out,
                        int cap, char *err, size_t errcap)
{
    int *calls = ud;
    if (++*calls < 3)
        return 0;
    return ditty_net_resolve(NULL, host, port, out, cap, err, errcap);
}

static void test_resolver_pending(void)
{
    const char *resp = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n"
                       "Connection: close\r\n\r\nok";
    ServerReply rep = { resp, strlen(resp) };
    Server srv = server_start(&rep, 1, 0);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/r", srv.port);
    int calls = 0;
    HttpClientConfig cfg = { .resolve = slow_resolve, .resolve_ud = &calls };
    HttpClient *client = http_client_new(&cfg);
    HttpRequestOptions opts = { .url = url, .timeout_ms = 5000 };
    HttpRequest *req = http_request_start(client, &opts, NULL);
    HttpSource src;
    ASSERT_EQ(calls, 0); /* start() never resolves */
    ASSERT_EQ(http_request_source(req, &src), 0);
    ASSERT_EQ(http_request_run(req), HTTP_OK);
    ASSERT_EQ(calls, 3);
    http_client_free(client);
    server_stop(srv);
}

#endif /* !_WIN32 */

/* ---------------------------------------------------------------- */
/* Offline error paths (run everywhere)                             */
/* ---------------------------------------------------------------- */

static void test_bad_url_and_tls_name(void)
{
    HttpClient *client = http_client_new(NULL);
    ASSERT_NOT_NULL(client);
    HttpCallbacks cb = { 0 };
    HttpRequestOptions opts = { 0 };
    opts.url = "not-a-url";
    HttpRequest *req = http_request_start(client, &opts, &cb);
    ASSERT_NOT_NULL(req);
    ASSERT_EQ(http_request_step(req), HTTP_ERR_BAD_URL);
    ASSERT_EQ(http_request_status(req), HTTP_ERR_BAD_URL);
    ASSERT_TRUE(strstr(http_request_error(req), "invalid") != NULL);
    http_request_free(req);
    http_client_free(client);

    /* The compiled backend has a name, or TLS was configured out. */
    const char *name = ditty_tls_backend();
    if (name)
        printf("  TLS backend: %s\n", name);
}

int main(void)
{
    RUN_TEST(test_buf_reuse);
    RUN_TEST(test_url);
    RUN_TEST(test_inflate);
    RUN_TEST(test_inflate_bounded_history);
    RUN_TEST(test_bad_url_and_tls_name);
#ifndef _WIN32
    RUN_TEST(test_plain_get_and_async_step);
    RUN_TEST(test_resolver_pending);
    RUN_TEST(test_chunked_gzip_trailers);
    RUN_TEST(test_redirect);
    RUN_TEST(test_303_redirect);
    RUN_TEST(test_head_bodyless);
    RUN_TEST(test_interim_100_skipped);
    RUN_TEST(test_body_cap);
    RUN_TEST(test_body_abort_callback);
    RUN_TEST(test_keepalive_reuse);
    RUN_TEST(test_cancel_and_reuse);
    RUN_TEST(test_cancel_notify);
#if defined(DITTY_TLS_MBEDTLS)
    RUN_TEST(test_https_request);
#endif
#endif
    TEST_SUMMARY();
}
