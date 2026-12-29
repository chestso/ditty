/* addr_cache.c - what the name service said, kept for a minute */

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "addr_cache.h"
#include "ditty_clock.h"

/* Case-insensitive ASCII name equality. DNS names are case-insensitive;
 * the port is not a name and compares exactly. */
static int addr_host_eq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z')
            ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z')
            cb = (char)(cb - 'A' + 'a');
        if (ca != cb)
            return 0;
    }
    return *a == *b;
}

/* The entry for this exact host:port, expired or not; NULL when the table
 * never heard of it. Expiry is the caller's business - a lookup frees the
 * slot, a store reuses it - because "expired" is one answer to two
 * different questions. */
static DittyAddrCacheEntry *addr_entry_find(DittyAddrCache *cache,
                                            const char *host, int port)
{
    for (unsigned i = 0; i < DITTY_ADDR_CACHE_ENTRIES; i++) {
        DittyAddrCacheEntry *e = &cache->entries[i];
        if (e->n > 0 && e->port == port && addr_host_eq(e->host, host))
            return e;
    }
    return NULL;
}

void ditty_addr_cache_flush(DittyAddrCache *cache)
{
    if (!cache)
        return;
    memset(cache, 0, sizeof(*cache));
}

int ditty_addr_cache_get(DittyAddrCache *cache, const char *host, int port,
                         DittyAddr *out, int max_addrs)
{
    if (!cache || !host || !host[0] || !out || max_addrs <= 0)
        return 0;

    double now = ditty_monotonic_seconds();

    for (unsigned i = 0; i < DITTY_ADDR_CACHE_ENTRIES; i++) {
        DittyAddrCacheEntry *e = &cache->entries[i];
        if (e->n <= 0 || e->port != port || !addr_host_eq(e->host, host))
            continue;
        if (now >= e->expires) {
            e->n = 0; /* expired: a miss, and the slot is free now */
            continue;
        }
        int take = e->n < max_addrs ? e->n : max_addrs;
        memcpy(out, e->addrs, (size_t)take * sizeof(*out));
        return take;
    }
    return 0;
}

void ditty_addr_cache_put(DittyAddrCache *cache, const char *host, int port,
                          const DittyAddr *addrs, int n_addrs)
{
    if (!cache || !host || !host[0] || !addrs || n_addrs <= 0)
        return;
    if (strlen(host) >= DITTY_ADDR_CACHE_HOST_MAX)
        return; /* no truncated key, ever */

    /* The caller has already dropped any address too long for the storage
     * it fills. A list that violates that is a bug; the safe reading of a
     * bug here is to remember nothing rather than overrun a fixed entry. */
    for (int i = 0; i < n_addrs && i < DITTY_ADDR_CACHE_MAX_ADDRS; i++) {
        if (addrs[i].len == 0 || addrs[i].len > sizeof(addrs[i].u.bytes))
            return;
    }
    if (n_addrs > DITTY_ADDR_CACHE_MAX_ADDRS)
        n_addrs = DITTY_ADDR_CACHE_MAX_ADDRS;

    DittyAddrCacheEntry *e = addr_entry_find(cache, host, port);
    if (!e) {
        /* Not the same name: take a free or expired slot, and when every
         * one is live, the hand's - the oldest answer goes first, and a
         * full table means "stop remembering", never "fail". */
        double now = ditty_monotonic_seconds();
        for (unsigned i = 0; i < DITTY_ADDR_CACHE_ENTRIES; i++) {
            if (cache->entries[i].n <= 0 ||
                now >= cache->entries[i].expires) {
                e = &cache->entries[i];
                break;
            }
        }
        if (!e) {
            e = &cache->entries[cache->hand];
            cache->hand = (cache->hand + 1) % DITTY_ADDR_CACHE_ENTRIES;
        }
    }

    snprintf(e->host, sizeof(e->host), "%s", host);
    e->port = port;
    e->n = n_addrs;
    e->expires = ditty_monotonic_seconds() + DITTY_ADDR_CACHE_TTL_SECONDS;
    memcpy(e->addrs, addrs, (size_t)n_addrs * sizeof(*addrs));
}
