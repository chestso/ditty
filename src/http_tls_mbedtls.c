/* http_tls_mbedtls.c - mbedTLS TLS backend (the one backend, every OS)
 *
 * Compiled only when DITTY_TLS_MBEDTLS is defined (--with-tls=mbedtls,
 * or auto-detected by configure). One code path on Linux, macOS and
 * Windows: mbedTLS 2.28+/3.x, with system trust from the usual PEM
 * bundles on Unix and from the Windows ROOT certificate store via
 * CryptoAPI. Hostname verification is mbedtls_ssl_set_hostname.
 *
 * Memory model: one config + trust store + DRBG for the process
 * lifetime (created on first use, never freed); one ssl context per
 * connection, freed at close. No per-read allocation.
 */

#ifdef HAVE_CONFIG_H
#include "config.h" /* DITTY_TLS_* configure-time backend */
#endif

#ifdef DITTY_TLS_MBEDTLS

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#include <wincrypt.h>
#else
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

#include "http_internal.h"

#define MB_MAX_ERR 128

typedef struct MbCtx
{
    mbedtls_ssl_context ssl;
    int fd;
} MbCtx;

/* Process-lifetime shared state (memory reuse). */
static mbedtls_ssl_config g_conf;
static mbedtls_x509_crt g_cacert;
static mbedtls_entropy_context g_entropy;
static mbedtls_ctr_drbg_context g_drbg;
static int g_ready;

static const char *mb_errstr(int ret)
{
    static char buf[MB_MAX_ERR];
    mbedtls_strerror(ret, buf, sizeof(buf));
    return buf;
}

/* The verification verdict outranks mbedtls's one generic
 * "X509 - Certificate verification failed" text: the flag names the cause
 * a reader can act on. First match wins, expired ahead of not-trusted so
 * an expired self-signed certificate reads as expired. */
static const char *mb_verify_reason(uint32_t flags)
{
    if (flags & MBEDTLS_X509_BADCERT_EXPIRED)
        return "certificate has expired";
    if (flags & MBEDTLS_X509_BADCERT_FUTURE)
        return "certificate is not yet valid";
    if (flags & MBEDTLS_X509_BADCERT_CN_MISMATCH)
        return "certificate hostname mismatch";
    if (flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED)
        return "certificate not trusted (self-signed or unknown issuer)";
    if (flags & MBEDTLS_X509_BADCERT_REVOKED)
        return "certificate revoked";
    if (flags & (MBEDTLS_X509_BADCRL_NOT_TRUSTED |
                 MBEDTLS_X509_BADCRL_EXPIRED | MBEDTLS_X509_BADCRL_FUTURE))
        return "certificate revocation check failed";
    return "certificate verification failed";
}

/* The handshake failure text: a certificate verification verdict is
 * named by its reason, everything else by the library's message. */
static const char *mb_step_errstr(mbedtls_ssl_context *ssl, int ret)
{
    uint32_t vf = mbedtls_ssl_get_verify_result(ssl);
    if (vf != 0) {
        static char buf[MB_MAX_ERR];
        snprintf(buf, sizeof(buf), "certificate verification failed: %s",
                 mb_verify_reason(vf));
        return buf;
    }
    return mb_errstr(ret);
}

static int mb_init_once(void)
{
    if (g_ready)
        return 0;
    mbedtls_ssl_config_init(&g_conf);
    mbedtls_x509_crt_init(&g_cacert);
    mbedtls_entropy_init(&g_entropy);
    mbedtls_ctr_drbg_init(&g_drbg);
    int ret = mbedtls_ctr_drbg_seed(&g_drbg, mbedtls_entropy_func, &g_entropy,
                                    (const unsigned char *)"ditty-http", 10);
    if (ret != 0)
        return ret;
    ret = mbedtls_ssl_config_defaults(&g_conf, MBEDTLS_SSL_IS_CLIENT,
                                      MBEDTLS_SSL_TRANSPORT_STREAM,
                                      MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0)
        return ret;
    /* System trust anchors. Unix: the usual PEM bundles (at least one
     * must load). Windows: the OS ROOT certificate store, exported to
     * DER one certificate at a time (mbedTLS has no OS-store reader).
     * A bundle may carry individual certificates the parser skips;
     * parse_file returns "0 + kept" or a POSITIVE "error class + how
     * many failed" — the kept ones are in the store either way, so
     * only a negative answer means "this path is not a bundle". */
    int loaded = 0;
#ifdef _WIN32
    HCERTSTORE store = CertOpenSystemStoreA(0, "ROOT");
    if (store) {
        PCCERT_CONTEXT cert = NULL;
        while ((cert = CertEnumCertificatesInStore(store, cert)) != NULL) {
            if (mbedtls_x509_crt_parse_der(&g_cacert, cert->pbCertEncoded,
                                           cert->cbCertEncoded) == 0)
                loaded = 1;
        }
        CertCloseStore(store, 0);
    }
#else
    const char *paths[] = { "/etc/ssl/certs/ca-certificates.crt",
                            "/etc/pki/tls/certs/ca-bundle.crt",
                            "/etc/ssl/cert.pem",
                            "/usr/local/etc/openssl/cert.pem", NULL };
    for (int i = 0; paths[i]; i++) {
        int pr = mbedtls_x509_crt_parse_file(&g_cacert, paths[i]);
        if (pr >= 0) {
            loaded = 1;
            break;
        }
    }
#endif
    /* Plus any anchor the env names (see HTTP_TLS_CA_FILE_ENV): a
     * private CA, and the loopback positive test's self-signed cert.
     * A named file that will not parse fails the init — a trust knob
     * that silently does nothing is worse than a loud refusal. */
    const char *extra = getenv(HTTP_TLS_CA_FILE_ENV);
    if (extra && *extra) {
        ret = mbedtls_x509_crt_parse_file(&g_cacert, extra);
        if (ret != 0)
            return ret;
        loaded = 1;
    }
    if (!loaded)
        return MBEDTLS_ERR_X509_FILE_IO_ERROR;
    mbedtls_ssl_conf_ca_chain(&g_conf, &g_cacert, NULL);
    mbedtls_ssl_conf_authmode(&g_conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_rng(&g_conf, mbedtls_ctr_drbg_random, &g_drbg);
    g_ready = 1;
    return 0;
}

/* I/O callbacks over the raw fd (mbedtls_net would own its own fd
 * state; we already have one). A would-block errno is MBEDTLS's
 * "not ready yet" (WANT_READ/WANT_WRITE), never a failure: the
 * transport runs the handshake and the record layer on a NON-BLOCKING
 * fd, and the callers wait for readiness themselves (the handshake
 * against its budget, the stream against the event loop). Mapping it
 * to -1 would report a healthy no-data-yet as a fatal read error. */
static int mb_would_block(void)
{
#ifdef _WIN32
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINTR;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}

static int mb_recv(void *ctx, unsigned char *buf, size_t len)
{
    MbCtx *c = ctx;
    if (len > INT_MAX)
        len = INT_MAX;
#ifdef _WIN32
    int n = recv(c->fd, (char *)buf, (int)len, 0);
#else
    ssize_t n = recv(c->fd, buf, len, 0);
#endif
    if (n < 0) {
        if (mb_would_block())
            return MBEDTLS_ERR_SSL_WANT_READ;
        return -1;
    }
    if (n == 0)
        return MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY;
    return (int)n;
}

static int mb_send(void *ctx, const unsigned char *buf, size_t len)
{
    MbCtx *c = ctx;
    if (len > INT_MAX)
        len = INT_MAX;
#ifdef _WIN32
    int n = send(c->fd, (const char *)buf, (int)len, 0);
#else
    ssize_t n = send(c->fd, buf, len, 0);
#endif
    if (n < 0) {
        if (mb_would_block())
            return MBEDTLS_ERR_SSL_WANT_WRITE;
        return -1;
    }
    return (int)n;
}

static void mbedtls_close(void *ctx);

/* The connection's TLS state, over an already-connected socket: the
 * process-global config init, the per-connection context, the SNI name and
 * the fd's bio. No I/O — the caller steps it. */
static void *mbedtls_handshake_new(int fd, const char *host,
                                   const char **err)
{
    if (err)
        *err = NULL;
    int ret = mb_init_once();
    if (ret != 0) {
        if (err) {
            static char dbg[96];
            snprintf(dbg, sizeof(dbg), "mbedTLS init failed: -0x%04x", -ret);
            *err = dbg;
        }
        return NULL;
    }

    MbCtx *c = calloc(1, sizeof(MbCtx));
    if (!c) {
        if (err)
            *err = "out of memory";
        return NULL;
    }
    c->fd = fd;
    mbedtls_ssl_init(&c->ssl);
    if ((ret = mbedtls_ssl_setup(&c->ssl, &g_conf)) != 0 ||
        (ret = mbedtls_ssl_set_hostname(&c->ssl, host)) != 0) {
        if (err)
            *err = mb_errstr(ret);
        mbedtls_close(c);
        return NULL;
    }
    mbedtls_ssl_set_bio(&c->ssl, c, mb_send, mb_recv, NULL);
    return c;
}

/* ONE mbedtls_ssl_handshake attempt. The transport runs this on a
 * NON-BLOCKING fd, so a step that needs the peer reports WANT_READ/WANT_WRITE
 * (the return code carries the direction); the connection waits, against
 * the handshake budget (handshake_timeout), which is what bounds a peer
 * that goes silent mid-exchange. Without a budget (`off`) the wait is
 * indefinite — the OS default, by request. */
static HttpTlsStep mbedtls_handshake_step(void *ctx, int *want_write,
                                          const char **err)
{
    MbCtx *c = ctx;
    if (err)
        *err = NULL;
    int ret = mbedtls_ssl_handshake(&c->ssl);
    if (ret == 0)
        return HTTP_TLS_STEP_DONE;
    if (ret == MBEDTLS_ERR_SSL_WANT_READ ||
        ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
        *want_write = ret == MBEDTLS_ERR_SSL_WANT_WRITE;
        return HTTP_TLS_STEP_WANT;
    }
    if (err)
        *err = mb_step_errstr(&c->ssl, ret);
    return HTTP_TLS_STEP_ERR;
}

static long mbedtls_write(void *ctx, const char *buf, size_t len,
                          const char **err)
{
    MbCtx *c = ctx;
    if (err)
        *err = NULL;
    size_t off = 0;
    while (off < len) {
        int ret = mbedtls_ssl_write(&c->ssl, (const unsigned char *)buf + off,
                                    len - off);
        /* Not ready on a non-blocking fd: the send path steps again on
         * writability (-1 with *err NULL is the record layer's
         * would-block convention). The bytes ACCEPTED so far must be
         * reported, not discarded: mbedtls buffers the record it could
         * not flush, so the caller's next call re-enters here with the
         * remainder — and a caller told "nothing was written" re-passes
         * the whole buffer, re-sending the records that already went out
         * (a duplicated body the peer answers with HTTP 400). The fd's
         * send window filling mid-request is the trigger; `off > 0` is
         * the partial-write contract http_conn_write documents. */
        if (ret == MBEDTLS_ERR_SSL_WANT_READ ||
            ret == MBEDTLS_ERR_SSL_WANT_WRITE)
            return off > 0 ? (long)off : -1;
        if (ret <= 0) {
            if (err)
                *err = mb_errstr(ret);
            return -1;
        }
        off += (size_t)ret;
    }
    return (long)len;
}

static long mbedtls_read(void *ctx, char *buf, size_t len, const char **err)
{
    MbCtx *c = ctx;
    if (err)
        *err = NULL;
    for (;;) {
        int ret = mbedtls_ssl_read(&c->ssl, (unsigned char *)buf, len);
        if (ret == MBEDTLS_ERR_SSL_WANT_READ ||
            ret == MBEDTLS_ERR_SSL_WANT_WRITE)
            return HTTP_READ_WOULD_BLOCK; /* event loop re-drives on ready */
        if (ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
            return 0;
        if (ret < 0) {
            if (err)
                *err = mb_errstr(ret);
            return -1;
        }
        return ret; /* 0-length reads loop; peer-close maps to 0 */
    }
}

static void mbedtls_close(void *ctx)
{
    MbCtx *c = ctx;
    if (!c)
        return;
    mbedtls_ssl_close_notify(&c->ssl);
    mbedtls_ssl_free(&c->ssl);
    free(c);
}

const HttpTlsBackend *http_tls_backend_mbedtls(void)
{
    static const HttpTlsBackend backend = {
        "mbedtls",
        mbedtls_handshake_new,
        mbedtls_handshake_step,
        mbedtls_write,
        mbedtls_read,
        mbedtls_close,
    };
    return &backend;
}

#endif /* DITTY_TLS_MBEDTLS */
