/* dns.c - name resolution with a fixed-size per-instance cache
 *
 * See include/ditty/dns.h. The resolver is blocking getaddrinfo; the
 * cache exists so a name is asked once per minute, not once per dial.
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "addr_cache.h"
#include "ditty/dns.h"
#include "dns_internal.h"
#include "http_idna.h"

struct DittyDns
{
    DittyAddrCache cache;
};

DittyDns *ditty_dns_new(void)
{
    return calloc(1, sizeof(DittyDns));
}

void ditty_dns_free(DittyDns *dns)
{
    free(dns);
}

void ditty_dns_flush(DittyDns *dns)
{
    if (dns)
        ditty_addr_cache_flush(&dns->cache);
}

int ditty_dns_resolve_opts(DittyDns *dns, const char *host, int port,
                           int fresh, DittyAddr *out, int cap, char *err,
                           size_t errcap)
{
    if (!out || cap <= 0) {
        if (err && errcap)
            snprintf(err, errcap, "DNS: invalid output buffer");
        return -1;
    }
    if (!host || !host[0]) {
        if (err && errcap)
            snprintf(err, errcap, "DNS: empty host name");
        return -1;
    }
    if (err && errcap)
        err[0] = '\0';

    /* IDN: an ASCII host passes through unchanged (validated); a label
     * carrying non-ASCII bytes becomes its A-labels. The cache key is the
     * encoded spelling, so the Unicode and punycode forms share answers.
     * A bracketed IPv6 literal is not a name: strip the brackets and skip
     * IDNA (getaddrinfo wants the bare literal). */
    char encoded[DITTY_ADDR_CACHE_HOST_MAX];
    size_t host_len = strlen(host);
    if (host_len >= 2 && host[0] == '[' && host[host_len - 1] == ']' &&
        memchr(host + 1, ':', host_len - 2) != NULL) {
        if (host_len - 2 >= sizeof(encoded)) {
            if (err && errcap)
                snprintf(err, errcap, "DNS: %s: host name too long", host);
            return -1;
        }
        memcpy(encoded, host + 1, host_len - 2);
        encoded[host_len - 2] = '\0';
    } else if (http_idna_host(host, host_len, encoded, sizeof(encoded)) !=
               0) {
        if (err && errcap)
            snprintf(err, errcap, "DNS: %s: invalid host name", host);
        return -1;
    }

    DittyAddrCache *cache = dns ? &dns->cache : NULL;
    if (cache && !fresh) {
        int got = ditty_addr_cache_get(cache, encoded, port, out, cap);
        if (got > 0)
            return got;
    }

    DittyAddr list[DITTY_ADDR_CACHE_MAX_ADDRS];
    int n = ditty_net_resolve(NULL, encoded, port, list,
                              DITTY_ADDR_CACHE_MAX_ADDRS, err, errcap);
    if (n <= 0)
        return -1; /* failed resolves store nothing */
    if (cache)
        ditty_addr_cache_put(cache, encoded, port, list, n);

    int take = n < cap ? n : cap;
    memcpy(out, list, (size_t)take * sizeof(*out));
    return take;
}

int ditty_dns_resolve(void *dns, const char *host, int port, DittyAddr *out,
                      int cap, char *err, size_t errcap)
{
    return ditty_dns_resolve_opts((DittyDns *)dns, host, port, 0, out, cap,
                                  err, errcap);
}

int ditty_dns_text_is_public(const char *text)
{
    if (!text)
        return 0;
    DittyAddr addr;
    if (ditty_addr_parse(text, &addr) != 0)
        return 0;
    return ditty_net_keep_public(&addr, 1) == 1;
}

int ditty_dns_addr_family(const DittyAddr *addr)
{
    if (!addr || addr->len < sizeof(unsigned short))
        return 0;
    const struct sockaddr *sa = (const struct sockaddr *)(const void *)addr->u.bytes;
    if (sa->sa_family == AF_INET)
        return 4;
    if (sa->sa_family == AF_INET6)
        return 6;
    return 0;
}
