/* addr_cache.h - the name service's answers, remembered
 *
 * A per-instance fixed table (8 entries, up to 16 addresses each, 60 s
 * expiry), no allocation. The cache stores the resolver's own order and
 * nothing else: policy (PUBLIC_ONLY, family preference) is applied by the
 * caller to every answer. A miss, an expired entry, a name too long for
 * the key, a full table - all mean "ask". Failed resolves store nothing
 * (no negative caching) and nothing survives the process (no persistence).
 */

#ifndef DITTY_ADDR_CACHE_H
#define DITTY_ADDR_CACHE_H

#include <ditty/dns.h>

#define DITTY_ADDR_CACHE_ENTRIES     8
#define DITTY_ADDR_CACHE_MAX_ADDRS   DITTY_DNS_CACHE_MAX_ADDRS
#define DITTY_ADDR_CACHE_TTL_SECONDS DITTY_DNS_CACHE_TTL_SECONDS
#define DITTY_ADDR_CACHE_HOST_MAX    256

typedef struct DittyAddrCacheEntry
{
    char host[DITTY_ADDR_CACHE_HOST_MAX];
    int port;
    double expires; /* ditty_monotonic_seconds() */
    int n;          /* 0 = nothing here */
    DittyAddr addrs[DITTY_ADDR_CACHE_MAX_ADDRS];
} DittyAddrCacheEntry;

typedef struct DittyAddrCache
{
    DittyAddrCacheEntry entries[DITTY_ADDR_CACHE_ENTRIES];
    unsigned hand; /* the replacement hand, round robin */
} DittyAddrCache;

/* Empty the table (also valid on a zeroed cache). NULL-safe. */
void ditty_addr_cache_flush(DittyAddrCache *cache);

/* Copy the remembered resolver-order addresses for host:port into `out`,
 * at most max_addrs of them. Returns the count, or 0 when there is no live
 * entry for that exact host AND port. An expired entry is reported as a
 * miss and its slot becomes free. */
int ditty_addr_cache_get(DittyAddrCache *cache, const char *host, int port,
                         DittyAddr *out, int max_addrs);

/* Remember host:port's resolver-order list. A name too long for the key is
 * not remembered at all rather than remembered under a truncated spelling.
 * Anything the table cannot hold is simply not held. */
void ditty_addr_cache_put(DittyAddrCache *cache, const char *host, int port,
                          const DittyAddr *addrs, int n_addrs);

#endif /* DITTY_ADDR_CACHE_H */
