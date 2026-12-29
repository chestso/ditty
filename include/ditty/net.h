/* ditty/net.h - resolve, non-blocking connect and socket wait
 *
 * No TLS, no HTTP, no Lisp, no Boehm GC.
 */

#ifndef DITTY_NET_H
#define DITTY_NET_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* I/O interest bits. */
#define DITTY_IO_READ  1u /* readable / EOF */
#define DITTY_IO_WRITE 2u /* connect completion, send room */

#define DITTY_NET_MAX_ADDRS          8   /* addresses one dial walks */
#define DITTY_NET_CONNECT_ATTEMPT_MS 750 /* default per-address budget */

/* A resolved address (holds a sockaddr; opaque to callers). */
typedef struct DittyAddr
{
    unsigned len;
    union
    {
        unsigned char bytes[128];
        uint64_t align;
    } u;
} DittyAddr;

/* Write the numeric text of `addr` ("93.184.215.14" or an IPv6 literal)
 * into `out` (NUL-terminated within `cap`). 0 on success, -1 when the
 * address cannot be formatted or the buffer is too small. */
int ditty_addr_format(const DittyAddr *addr, char *out, size_t cap);

/* Parse a numeric IPv4 or IPv6 literal into `addr` (port 0). A bracketed
 * IPv6 literal ("[::1]") is accepted. 0 on success, -1 when the text is
 * not a numeric address. */
int ditty_addr_parse(const char *text, DittyAddr *out);

/* Resolver contract: > 0 = that many addresses written to `out`; 0 = not
 * ready, call again later; -1 = failed, reason in `err`. */
typedef int (*DittyResolveFn)(void *ud, const char *host, int port,
                              DittyAddr *out, int cap, char *err,
                              size_t errcap);

/* The default resolver: BLOCKING getaddrinfo. Never returns 0. */
int ditty_net_resolve(void *ud, const char *host, int port, DittyAddr *out,
                      int cap, char *err, size_t errcap);

/* Drop loopback/private/link-local addresses in place; returns the number
 * kept. */
int ditty_net_keep_public(DittyAddr *addrs, int n);

/* A bounded walk over addresses, one non-blocking connect at a time.
 * Caller-allocated. A zeroed DittyDial is valid and empty. Only `sock`
 * (while n > 0) and `error` are for callers to read. */
typedef struct DittyDial
{
    intptr_t sock; /* current attempt's socket, or -1 */
    char error[320];
    DittyAddr addr[DITTY_NET_MAX_ADDRS];
    int n, idx, attempt_ms;
    double attempt_t0;
    char reason[DITTY_NET_MAX_ADDRS][96];
} DittyDial;

/* Performs no I/O; the first step() opens the first socket. */
void ditty_dial_start(DittyDial *d, const DittyAddr *addrs, int n,
                      int attempt_ms);
/* 1 = connected, 0 = in flight (wait for DITTY_IO_WRITE), -1 = all
 * failed (see d->error). Never blocks. */
int ditty_dial_step(DittyDial *d);
/* Milliseconds until the current attempt is abandoned; 0 = step now. */
int ditty_dial_wait_ms(const DittyDial *d);
/* Hand the connected socket to the caller, who must close it. */
intptr_t ditty_dial_take(DittyDial *d);
/* Close the socket if still owned, and empty the dial. */
void ditty_dial_close(DittyDial *d);

/* Non-blocking send/receive on a connected socket. > 0 = bytes transferred;
 * recv returns 0 on orderly EOF; DITTY_IO_WOULD_BLOCK when the socket would
 * block; -1 on error (reason in `err` when given). */
#define DITTY_IO_WOULD_BLOCK (-2)
long ditty_net_send(intptr_t sock, const void *buf, size_t len, char *err,
                    size_t errcap);
long ditty_net_recv(intptr_t sock, void *buf, size_t len, char *err,
                    size_t errcap);

/* Wait until `sock` is ready for `interest`: 1 = ready, 0 = timeout or
 * interrupted, -1 = error. With sock -1 or no interest, just sleeps.
 * timeout_ms < 0 waits forever. */
int ditty_net_wait(intptr_t sock, unsigned interest, int timeout_ms);
void ditty_net_close(intptr_t sock);

#ifdef __cplusplus
}
#endif

#endif /* DITTY_NET_H */
