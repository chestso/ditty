/* builtins_dns.c - the `dns` module (granted by lisp_register_dns) */

#include "builtins_internal.h"
#include "dns_internal.h"

#define DNS_ERR_MAX 320

static void dns_destroy(void *dns)
{
    ditty_dns_free((DittyDns *)dns);
}

/* Created on first use; lisp_free() calls dns_destroy through L->dns_destroy
 * so a core-only interpreter does not link the DNS/net code. */
struct DittyDns *lisp_dns(Lisp *L)
{
    if (!L)
        return NULL;
    if (!L->dns) {
        L->dns = ditty_dns_new();
        if (L->dns)
            L->dns_destroy = dns_destroy;
    }
    return L->dns;
}

static LispObject *raise_dns_error(Lisp *L, const char *message)
{
    return lisp_raise_typed_data(L, sym_network_error, message,
                                 lisp_make_keyword(L, ":dns"));
}

/* (dns:resolve "example.com" [:family :v4|:v6|:any] [:fresh BOOL])
 * => list of numeric address strings, in resolver order. */
static LispObject *builtin_dns_resolve(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error,
                                "dns:resolve requires a host string");
    LispObject *host_obj = lisp_car(args);
    if (LISP_TYPE(host_obj) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error,
                                "dns:resolve: host must be a string");

    LispObject *kw_family = lisp_make_keyword(L, ":family");
    LispObject *kw_fresh = lisp_make_keyword(L, ":fresh");
    LispObject *fam_v4 = lisp_make_keyword(L, ":v4");
    LispObject *fam_v6 = lisp_make_keyword(L, ":v6");
    LispObject *fam_any = lisp_make_keyword(L, ":any");

    int family = 0; /* 0 = any, 4 = IPv4, 6 = IPv6 */
    int fresh = 0;
    LispObject *rest = lisp_cdr(args);
    while (rest != NIL && LISP_TYPE(rest) == LISP_CONS) {
        LispObject *kw = lisp_car(rest);
        LispObject *value_cell = lisp_cdr(rest);
        if (value_cell == NIL || LISP_TYPE(value_cell) != LISP_CONS)
            return lisp_raise_typed(L, sym_program_error,
                                    "dns:resolve: missing value for keyword argument");
        LispObject *value = lisp_car(value_cell);
        if (kw == kw_family) {
            if (value == fam_v4)
                family = 4;
            else if (value == fam_v6)
                family = 6;
            else if (value == fam_any || value == NIL)
                family = 0;
            else
                return lisp_raise_typed(L, sym_type_error,
                                        "dns:resolve: :family must be :v4, :v6 or :any");
        } else if (kw == kw_fresh) {
            fresh = lisp_is_truthy(value);
        } else {
            return lisp_raise_typed(L, sym_program_error,
                                    "dns:resolve: unknown keyword argument");
        }
        rest = lisp_cdr(value_cell);
    }
    if (rest != NIL)
        return lisp_raise_typed(L, sym_program_error,
                                "dns:resolve: malformed keyword arguments");

    DittyAddr addrs[DITTY_DNS_CACHE_MAX_ADDRS];
    char err[DNS_ERR_MAX];
    int n = ditty_dns_resolve_opts(lisp_dns(L), LISP_STR_VAL(host_obj), 0,
                                   fresh, addrs, DITTY_DNS_CACHE_MAX_ADDRS,
                                   err, sizeof(err));
    if (n < 0)
        return raise_dns_error(L, err[0] ? err : "DNS resolution failed");

    LispObject *result = NIL;
    LispObject *tail = NULL;
    for (int i = 0; i < n; i++) {
        if (family != 0 && ditty_dns_addr_family(&addrs[i]) != family)
            continue;
        char text[128];
        if (ditty_addr_format(&addrs[i], text, sizeof(text)) != 0)
            continue;
        /* The host's policy floor applies to answers too: a PUBLIC_ONLY
         * interpreter does not even list private addresses. */
        if ((L->net_policy & LISP_NET_PUBLIC_ONLY) &&
            !ditty_dns_text_is_public(text))
            continue;
        LIST_APPEND(result, tail, lisp_make_string(text));
    }
    return result;
}

/* (dns:flush) - drop every cached answer. */
static LispObject *builtin_dns_flush(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;
    ditty_dns_flush(lisp_dns(L));
    return NIL;
}

/* (dns:public? "10.0.0.1") => nil; "8.8.8.8" => #t. */
static LispObject *builtin_dns_public_question(Lisp *L, LispObject *args,
                                               Environment *env)
{
    (void)env;
    CHECK_ARGS_1("dns:public?");
    LispObject *arg = lisp_car(args);
    if (LISP_TYPE(arg) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error,
                                "dns:public?: address must be a string");
    return ditty_dns_text_is_public(LISP_STR_VAL(arg)) ? LISP_TRUE : NIL;
}

static const LispExport dns_exports[] = {
    { "resolve", builtin_dns_resolve,
      "Resolve a host name to a list of numeric address strings, in resolver order." },
    { "flush", builtin_dns_flush, "Drop every cached DNS answer." },
    { "public?", builtin_dns_public_question,
      "Return #t when the numeric address is globally routable unicast." },
    { NULL, NULL, NULL },
};

void lisp_register_dns(Lisp *L, unsigned policy)
{
    if (!L)
        return;
    L->net_policy |= policy & LISP_NET_PUBLIC_ONLY;
    (void)lisp_dns(L);
    lisp_define_module(L, "dns", dns_exports);
}
