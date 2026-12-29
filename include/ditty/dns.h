/* ditty/dns.h - name resolution with a small, fixed-size cache
 *
 * A name is asked once: `ditty_dns_resolve` consults a per-instance table
 * (8 entries, up to 16 addresses each, 60 s expiry), encodes the host to
 * its ASCII A-label form (IDN), then calls the blocking `getaddrinfo`
 * resolver. A failed resolve is never cached, and nothing persists across
 * processes.
 *
 * The cache stores the resolver's own order and nothing else. Connect
 * policy (`PUBLIC_ONLY`, family preference) is applied by the caller to
 * every answer, cached or fresh, so a remembered private address cannot
 * bypass the policy.
 *
 * `ditty_dns_resolve` matches the `DittyResolveFn` contract in
 * <ditty/net.h>; pass `ditty_dns_new()`'s result as `HttpClientConfig.resolve_ud`
 * (with `ditty_dns_resolve` as the callback). It blocks in `getaddrinfo`
 * when the cache misses.
 */

#ifndef DITTY_DNS_H
#define DITTY_DNS_H

#include <ditty/net.h>

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DITTY_DNS_CACHE_MAX_ADDRS   16
#define DITTY_DNS_CACHE_TTL_SECONDS 60.0

typedef struct DittyDns DittyDns;

DittyDns *ditty_dns_new(void);
void ditty_dns_free(DittyDns *dns);
/* Drop every remembered answer; keep the instance usable. */
void ditty_dns_flush(DittyDns *dns);

/* A DittyResolveFn: cache, IDN, then getaddrinfo.
 * > 0 = addresses written to `out`; -1 = failed, reason in `err`.
 * Never returns 0: getaddrinfo blocks and has no "not ready yet". */
int ditty_dns_resolve(void *dns, const char *host, int port, DittyAddr *out,
                      int cap, char *err, size_t errcap);

#ifdef __cplusplus
}
#endif

#endif /* DITTY_DNS_H */
