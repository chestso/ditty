/* dns_internal.h - plumbing between the DNS module and its Lisp builtins */

#ifndef DITTY_DNS_INTERNAL_H
#define DITTY_DNS_INTERNAL_H

#include "../include/ditty/dns.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Like ditty_dns_resolve(), with `fresh` skipping the cached answer. */
int ditty_dns_resolve_opts(DittyDns *dns, const char *host, int port,
                           int fresh, DittyAddr *out, int cap, char *err,
                           size_t errcap);

/* 1 when the numeric address text is globally routable unicast. Parses
 * IPv4 and IPv6 literals; invalid text is not public. */
int ditty_dns_text_is_public(const char *text);

/* Address family of a resolved address: 4, 6, or 0 for an unknown family. */
int ditty_dns_addr_family(const DittyAddr *addr);

#ifdef __cplusplus
}
#endif

#endif /* DITTY_DNS_INTERNAL_H */
