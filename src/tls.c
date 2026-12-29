/* tls.c - TLS client (see include/ditty/tls.h). mbedTLS 2.28, 3.x, 4.x. */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "ditty/tls.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef DITTY_TLS_MBEDTLS /* --with-tls=none */

const char *ditty_tls_backend(void) { return NULL; }

DittyTlsConfig *ditty_tls_config_new(const char *ca_file, char *err,
                                     size_t errcap)
{
    (void)ca_file;
    if (err && errcap)
        snprintf(err, errcap, "TLS support is not compiled in");
    return NULL;
}

DittyTlsConfig *ditty_tls_config_new_pem(const char *ca_pem, char *err,
                                         size_t errcap)
{
    (void)ca_pem;
    if (err && errcap)
        snprintf(err, errcap, "TLS support is not compiled in");
    return NULL;
}

void ditty_tls_config_free(DittyTlsConfig *cfg) { (void)cfg; }

DittyTls *ditty_tls_new(DittyTlsConfig *cfg, intptr_t sock, const char *host,
                        char *err, size_t errcap)
{
    (void)cfg;
    (void)sock;
    (void)host;
    if (err && errcap)
        snprintf(err, errcap, "TLS support is not compiled in");
    return NULL;
}

DittyTlsStatus ditty_tls_handshake(DittyTls *t)
{
    (void)t;
    return DITTY_TLS_ERROR;
}

DittyTlsStatus ditty_tls_read(DittyTls *t, void *buf, size_t cap, size_t *n)
{
    (void)t;
    (void)buf;
    (void)cap;
    *n = 0;
    return DITTY_TLS_ERROR;
}

DittyTlsStatus ditty_tls_write(DittyTls *t, const void *buf, size_t len,
                               size_t *n)
{
    (void)t;
    (void)buf;
    (void)len;
    *n = 0;
    return DITTY_TLS_ERROR;
}

int ditty_tls_pending(const DittyTls *t)
{
    (void)t;
    return 0;
}

const char *ditty_tls_error(const DittyTls *t)
{
    (void)t;
    return "TLS support is not compiled in";
}

void ditty_tls_free(DittyTls *t) { (void)t; }

#else /* DITTY_TLS_MBEDTLS */

#ifdef _WIN32
#include <winsock2.h> /* before windows.h */
#include <windows.h>
#include <wincrypt.h>
#else
#include <errno.h>
#include <sys/socket.h>
#include <sys/types.h>
#endif

#include <mbedtls/version.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h> /* MBEDTLS_ERR_NET_* only */
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

#if MBEDTLS_VERSION_NUMBER < 0x04000000
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#endif

#define TLS_ERR_MAX 192

struct DittyTlsConfig
{
    mbedtls_ssl_config conf;
    mbedtls_x509_crt cacert;
#if MBEDTLS_VERSION_NUMBER < 0x04000000
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
#endif
};

struct DittyTls
{
    mbedtls_ssl_context ssl;
    intptr_t sock;
    char err[TLS_ERR_MAX];
};

const char *ditty_tls_backend(void) { return "mbedtls"; }

static void set_mbed_error(char *out, size_t cap, int ret)
{
    char text[128];
    if (!out || !cap)
        return;
    text[0] = '\0';
    mbedtls_strerror(ret, text, sizeof(text));
    snprintf(out, cap, "%s (-0x%04x)", text[0] ? text : "TLS error",
             (unsigned)-ret);
}

/* 1 if any system anchors loaded. */
static int load_system_anchors(mbedtls_x509_crt *ca)
{
    int loaded = 0;
#ifdef _WIN32
    HCERTSTORE store = CertOpenSystemStoreA(0, "ROOT");
    if (store) {
        PCCERT_CONTEXT cert = NULL;
        while ((cert = CertEnumCertificatesInStore(store, cert)) != NULL)
            if (mbedtls_x509_crt_parse_der(ca, cert->pbCertEncoded,
                                           cert->cbCertEncoded) == 0)
                loaded = 1;
        CertCloseStore(store, 0);
    }
#else
    static const char *paths[] = { "/etc/ssl/certs/ca-certificates.crt",
                                   "/etc/pki/tls/certs/ca-bundle.crt",
                                   "/etc/ssl/cert.pem",
                                   "/usr/local/etc/openssl/cert.pem", NULL };
    for (int i = 0; paths[i]; i++)
        /* >= 0: loaded, possibly skipping some unparsable certificates */
        if (mbedtls_x509_crt_parse_file(ca, paths[i]) >= 0) {
            loaded = 1;
            break;
        }
#endif
    return loaded;
}

static DittyTlsConfig *tls_config_build(const char *ca_file,
                                        const char *ca_pem, char *err,
                                        size_t errcap)
{
    DittyTlsConfig *c = calloc(1, sizeof(*c));
    if (!c) {
        if (err && errcap)
            snprintf(err, errcap, "out of memory");
        return NULL;
    }
    mbedtls_ssl_config_init(&c->conf);
    mbedtls_x509_crt_init(&c->cacert);
#if MBEDTLS_VERSION_NUMBER < 0x04000000
    mbedtls_entropy_init(&c->entropy);
    mbedtls_ctr_drbg_init(&c->drbg);
#endif

    /* Required by 4.x, and by TLS 1.3 in 3.x. Safe to call repeatedly. */
#if defined(MBEDTLS_PSA_CRYPTO_C) || MBEDTLS_VERSION_NUMBER >= 0x04000000
    if (psa_crypto_init() != PSA_SUCCESS) {
        if (err && errcap)
            snprintf(err, errcap, "psa_crypto_init failed");
        ditty_tls_config_free(c);
        return NULL;
    }
#endif

    int ret = 0;
#if MBEDTLS_VERSION_NUMBER < 0x04000000
    ret = mbedtls_ctr_drbg_seed(&c->drbg, mbedtls_entropy_func, &c->entropy,
                                (const unsigned char *)"ditty-tls", 9);
    if (ret != 0) {
        set_mbed_error(err, errcap, ret);
        ditty_tls_config_free(c);
        return NULL;
    }
#endif
    ret = mbedtls_ssl_config_defaults(&c->conf, MBEDTLS_SSL_IS_CLIENT,
                                      MBEDTLS_SSL_TRANSPORT_STREAM,
                                      MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0) {
        set_mbed_error(err, errcap, ret);
        ditty_tls_config_free(c);
        return NULL;
    }

    int loaded = load_system_anchors(&c->cacert);
    /* A named file that does not load fails: never ignore a trust knob. */
    const char *extra[2];
    extra[0] = ca_file;
    extra[1] = getenv(DITTY_TLS_CA_FILE_ENV);
    for (int i = 0; i < 2; i++) {
        if (!extra[i] || !*extra[i])
            continue;
        ret = mbedtls_x509_crt_parse_file(&c->cacert, extra[i]);
        if (ret != 0) {
            if (err && errcap)
                snprintf(err, errcap, "cannot load CA file %s", extra[i]);
            ditty_tls_config_free(c);
            return NULL;
        }
        loaded = 1;
    }
    if (ca_pem) {
        size_t pem_len = strlen(ca_pem);
        if (pem_len == 0) {
            if (err && errcap)
                snprintf(err, errcap, "empty CA PEM text");
            ditty_tls_config_free(c);
            return NULL;
        }
        /* mbedTLS' PEM parser wants the terminating NUL within the length. */
        ret = mbedtls_x509_crt_parse(&c->cacert,
                                     (const unsigned char *)ca_pem,
                                     pem_len + 1);
        if (ret != 0) {
            if (err && errcap)
                snprintf(err, errcap, "cannot parse CA PEM text");
            ditty_tls_config_free(c);
            return NULL;
        }
        loaded = 1;
    }
    if (!loaded) {
        if (err && errcap)
            snprintf(err, errcap, "no trusted CA certificates found");
        ditty_tls_config_free(c);
        return NULL;
    }
    mbedtls_ssl_conf_ca_chain(&c->conf, &c->cacert, NULL);
    mbedtls_ssl_conf_authmode(&c->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
#if MBEDTLS_VERSION_NUMBER < 0x04000000
    mbedtls_ssl_conf_rng(&c->conf, mbedtls_ctr_drbg_random, &c->drbg);
#endif
    return c;
}

DittyTlsConfig *ditty_tls_config_new(const char *ca_file, char *err,
                                     size_t errcap)
{
    return tls_config_build(ca_file, NULL, err, errcap);
}

DittyTlsConfig *ditty_tls_config_new_pem(const char *ca_pem, char *err,
                                         size_t errcap)
{
    return tls_config_build(NULL, ca_pem, err, errcap);
}

void ditty_tls_config_free(DittyTlsConfig *c)
{
    if (!c)
        return;
    mbedtls_ssl_config_free(&c->conf);
    mbedtls_x509_crt_free(&c->cacert);
#if MBEDTLS_VERSION_NUMBER < 0x04000000
    mbedtls_ctr_drbg_free(&c->drbg);
    mbedtls_entropy_free(&c->entropy);
#endif
    free(c);
}

/* ---- socket callbacks: these are the only writes mbedTLS makes ---- */

static int would_block(void)
{
#ifdef _WIN32
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINTR;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}

static int bio_recv(void *ctx, unsigned char *buf, size_t len)
{
    DittyTls *t = ctx;
    if (len > 0x7fffffff)
        len = 0x7fffffff;
#ifdef _WIN32
    int n = recv((SOCKET)t->sock, (char *)buf, (int)len, 0);
#else
    int n = (int)recv((int)t->sock, buf, len, 0);
#endif
    if (n < 0)
        return would_block() ? MBEDTLS_ERR_SSL_WANT_READ
                             : MBEDTLS_ERR_NET_RECV_FAILED;
    return n; /* 0 = transport EOF; mbedTLS handles it */
}

static int bio_send(void *ctx, const unsigned char *buf, size_t len)
{
    DittyTls *t = ctx;
    if (len > 0x7fffffff)
        len = 0x7fffffff;
#ifdef _WIN32
    int n = send((SOCKET)t->sock, (const char *)buf, (int)len, 0);
#else
#ifdef MSG_NOSIGNAL
    int flags = MSG_NOSIGNAL; /* a dead peer is EPIPE, not SIGPIPE */
#else
    int flags = 0; /* BSD/macOS: SO_NOSIGPIPE, set in ditty_tls_new */
#endif
    int n = (int)send((int)t->sock, buf, len, flags);
#endif
    if (n < 0)
        return would_block() ? MBEDTLS_ERR_SSL_WANT_WRITE
                             : MBEDTLS_ERR_NET_SEND_FAILED;
    return n;
}

DittyTls *ditty_tls_new(DittyTlsConfig *cfg, intptr_t sock, const char *host,
                        char *err, size_t errcap)
{
    if (!host || !*host) {
        if (err && errcap)
            snprintf(err, errcap, "missing host name");
        return NULL;
    }
    if (!cfg) {
        if (err && errcap)
            snprintf(err, errcap, "missing TLS config");
        return NULL;
    }
    DittyTls *t = calloc(1, sizeof(*t));
    if (!t) {
        if (err && errcap)
            snprintf(err, errcap, "out of memory");
        return NULL;
    }
    t->sock = sock;
#if !defined(_WIN32) && defined(SO_NOSIGPIPE)
    {
        int one = 1;
        (void)setsockopt((int)sock, SOL_SOCKET, SO_NOSIGPIPE, &one,
                         sizeof(one));
    }
#endif
    mbedtls_ssl_init(&t->ssl);
    int ret = mbedtls_ssl_setup(&t->ssl, &cfg->conf);
    if (ret == 0)
        ret = mbedtls_ssl_set_hostname(&t->ssl, host);
    if (ret != 0) {
        set_mbed_error(err, errcap, ret);
        mbedtls_ssl_free(&t->ssl);
        free(t);
        return NULL;
    }
    mbedtls_ssl_set_bio(&t->ssl, t, bio_send, bio_recv, NULL);
    return t;
}

static const char *verify_reason(uint32_t flags)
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
    return "certificate verification failed";
}

static DittyTlsStatus io_status(DittyTls *t, int ret)
{
    if (ret == MBEDTLS_ERR_SSL_WANT_READ)
        return DITTY_TLS_WANT_READ;
    if (ret == MBEDTLS_ERR_SSL_WANT_WRITE)
        return DITTY_TLS_WANT_WRITE;
    if (ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
        return DITTY_TLS_CLOSED;
    set_mbed_error(t->err, sizeof(t->err), ret);
    return DITTY_TLS_ERROR;
}

DittyTlsStatus ditty_tls_handshake(DittyTls *t)
{
    t->err[0] = '\0';
    int ret = mbedtls_ssl_handshake(&t->ssl);
    if (ret == 0)
        return DITTY_TLS_OK;
    if (ret != MBEDTLS_ERR_SSL_WANT_READ &&
        ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
        /* 0xFFFFFFFF means "no verdict": the handshake never got as far
         * as the certificate (e.g. the peer is not speaking TLS). */
        uint32_t vf = mbedtls_ssl_get_verify_result(&t->ssl);
        if (vf != 0 && vf != 0xFFFFFFFFu) {
            snprintf(t->err, sizeof(t->err),
                     "certificate verification failed: %s",
                     verify_reason(vf));
            return DITTY_TLS_ERROR;
        }
    }
    return io_status(t, ret);
}

DittyTlsStatus ditty_tls_read(DittyTls *t, void *buf, size_t cap, size_t *n)
{
    int ret;
    *n = 0;
    t->err[0] = '\0';
    do {
        ret = mbedtls_ssl_read(&t->ssl, buf, cap);
    }
#ifdef MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET
    while (ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET);
#else
    while (0);
#endif
    if (ret > 0) {
        *n = (size_t)ret;
        return DITTY_TLS_OK;
    }
    if (ret == 0) { /* mbedTLS: transport EOF without close_notify */
        snprintf(t->err, sizeof(t->err),
                 "connection closed without TLS close_notify");
        return DITTY_TLS_ERROR;
    }
    return io_status(t, ret);
}

DittyTlsStatus ditty_tls_write(DittyTls *t, const void *buf, size_t len,
                               size_t *n)
{
    *n = 0;
    t->err[0] = '\0';
    int ret = mbedtls_ssl_write(&t->ssl, buf, len);
    if (ret >= 0) {
        *n = (size_t)ret;
        return DITTY_TLS_OK;
    }
    return io_status(t, ret);
}

int ditty_tls_pending(const DittyTls *t)
{
    if (!t)
        return 0;
    return mbedtls_ssl_get_bytes_avail(&t->ssl) > 0 ||
           mbedtls_ssl_check_pending(&t->ssl) != 0;
}

const char *ditty_tls_error(const DittyTls *t) { return t ? t->err : ""; }

void ditty_tls_free(DittyTls *t)
{
    if (!t)
        return;
    (void)mbedtls_ssl_close_notify(&t->ssl);
    mbedtls_ssl_free(&t->ssl);
    free(t);
}

#endif /* DITTY_TLS_MBEDTLS */
