/* ditty/tls.h - non-blocking TLS client over a connected socket
 *
 * Usable on its own: no HTTP, no Lisp, no Boehm GC. The caller owns the
 * socket and the event loop. No call here blocks on the network when the
 * socket is non-blocking.
 *
 * Not thread-safe: use a DittyTls, and the config behind it, from one
 * thread at a time.
 */

#ifndef DITTY_TLS_H
#define DITTY_TLS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Extra PEM trust anchors, added to the system store by every config. */
#define DITTY_TLS_CA_FILE_ENV "DITTY_TLS_CA_FILE"

typedef struct DittyTlsConfig DittyTlsConfig; /* trust anchors + settings */
typedef struct DittyTls DittyTls;             /* one connection */

typedef enum
{
    DITTY_TLS_OK = 0,
    DITTY_TLS_WANT_READ,  /* call again when the socket is readable */
    DITTY_TLS_WANT_WRITE, /* call again when the socket is writable */
    DITTY_TLS_CLOSED,     /* peer sent close_notify */
    DITTY_TLS_ERROR       /* see ditty_tls_error() */
} DittyTlsStatus;

/* "mbedtls", or NULL when built with --with-tls=none. */
const char *ditty_tls_backend(void);

/* System trust store, plus `ca_file` (PEM path, may be NULL), plus the
 * DITTY_TLS_CA_FILE environment variable. NULL on failure, reason in
 * `err`. */
DittyTlsConfig *ditty_tls_config_new(const char *ca_file, char *err,
                                     size_t errcap);
/* Like ditty_tls_config_new(), but adds trust anchors from PEM text in
 * memory (`ca_pem`) instead of a file path. */
DittyTlsConfig *ditty_tls_config_new_pem(const char *ca_pem, char *err,
                                         size_t errcap);
void ditty_tls_config_free(DittyTlsConfig *cfg);

/* Wrap a connected socket. Performs no I/O. `cfg` must be non-NULL and
 * outlive the DittyTls; owners such as HttpClient or a Lisp interpreter
 * keep their default config per instance. `host` is used for SNI and
 * certificate verification. */
DittyTls *ditty_tls_new(DittyTlsConfig *cfg, intptr_t sock, const char *host,
                        char *err, size_t errcap);

DittyTlsStatus ditty_tls_handshake(DittyTls *t);

/* On OK, *n > 0 bytes were read. Otherwise *n is 0. A TCP close without
 * close_notify is DITTY_TLS_ERROR (the data may be truncated). */
DittyTlsStatus ditty_tls_read(DittyTls *t, void *buf, size_t cap, size_t *n);

/* On OK, *n bytes (possibly fewer than len) were accepted; call again for
 * the rest. After WANT_READ / WANT_WRITE, call again with the SAME buf
 * and len. */
DittyTlsStatus ditty_tls_write(DittyTls *t, const void *buf, size_t len,
                               size_t *n);

/* 1 if a read can make progress without the socket becoming readable. */
int ditty_tls_pending(const DittyTls *t);

const char *ditty_tls_error(const DittyTls *t); /* "" when none */

/* Best-effort close_notify, then release. NULL-safe. Does not close the
 * socket. */
void ditty_tls_free(DittyTls *t);

#ifdef __cplusplus
}
#endif

#endif /* DITTY_TLS_H */
