/* test_addr_cache.c - the name service's answers, remembered
 *
 * Pure table: no sockets, no resolver, no network. The clock is the fake
 * (this binary links fake_clock.c INSTEAD of src/ditty_clock.c), so expiry
 * is moved through instead of waited out.
 */

#include <stdio.h>
#include <string.h>

#include "addr_cache.h"
#include "fake_clock.h"
#include "flare_testkit.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netinet/in.h>
#endif

/* A list of `n` IPv4 addresses: 10.0.0.<i+1>, port 443. The table never
 * interprets what it holds - it copies bytes and hands back the same
 * bytes - so the port is written verbatim rather than through htons. */
static int make_list(DittyAddr *addrs, int n)
{
    for (int i = 0; i < n; i++) {
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = (unsigned short)443;
        unsigned char *b = (unsigned char *)&sa.sin_addr;
        b[0] = 10;
        b[1] = 0;
        b[2] = 0;
        b[3] = (unsigned char)(i + 1);
        memset(&addrs[i], 0, sizeof(addrs[i]));
        memcpy(addrs[i].u.bytes, &sa, sizeof(sa));
        addrs[i].len = (unsigned)sizeof(sa);
    }
    return n;
}

static int addrs_equal(const DittyAddr *a, const DittyAddr *b)
{
    return a->len == b->len && memcmp(a->u.bytes, b->u.bytes, a->len) == 0;
}

static void test_miss_is_not_an_error(void)
{
    DittyAddrCache cache;
    memset(&cache, 0, sizeof(cache));
    DittyAddr out[DITTY_ADDR_CACHE_MAX_ADDRS];

    ASSERT_EQ(ditty_addr_cache_get(&cache, "never.stored", 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              0);
    ASSERT_EQ(ditty_addr_cache_get(&cache, NULL, 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              0);
    ASSERT_EQ(ditty_addr_cache_get(&cache, "never.stored", 443, NULL,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              0);
    ASSERT_EQ(ditty_addr_cache_get(&cache, "never.stored", 443, out, 0), 0);
    ASSERT_EQ(ditty_addr_cache_get(NULL, "never.stored", 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              0);
    ditty_addr_cache_put(&cache, NULL, 443, out, 1); /* nothing remembered */
    ASSERT_EQ(ditty_addr_cache_get(&cache, "never.stored", 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              0);
}

static void test_put_then_get_round_trips_the_list(void)
{
    ditty_test_clock_reset();
    DittyAddrCache cache;
    memset(&cache, 0, sizeof(cache));
    DittyAddr in[DITTY_ADDR_CACHE_MAX_ADDRS];
    DittyAddr out[DITTY_ADDR_CACHE_MAX_ADDRS];

    int n = make_list(in, 3);
    ditty_addr_cache_put(&cache, "round.trip", 8443, in, n);

    int got = ditty_addr_cache_get(&cache, "round.trip", 8443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS);
    ASSERT_EQ(got, 3);
    for (int i = 0; i < got; i++) {
        ASSERT_TRUE(addrs_equal(&in[i], &out[i]));
        ASSERT_EQ(out[i].len, (unsigned)sizeof(struct sockaddr_in));
    }

    /* The caller's cap is honoured. */
    ASSERT_EQ(ditty_addr_cache_get(&cache, "round.trip", 8443, out, 2), 2);
}

static void test_key_is_the_name_and_the_port(void)
{
    ditty_test_clock_reset();
    DittyAddrCache cache;
    memset(&cache, 0, sizeof(cache));
    DittyAddr in[DITTY_ADDR_CACHE_MAX_ADDRS];
    DittyAddr out[DITTY_ADDR_CACHE_MAX_ADDRS];

    int n = make_list(in, 1);
    ditty_addr_cache_put(&cache, "Keyed.Host", 443, in, n);

    ASSERT_EQ(ditty_addr_cache_get(&cache, "Keyed.Host", 8443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              0);
    ASSERT_EQ(ditty_addr_cache_get(&cache, "Other.Host", 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              0);
    ASSERT_EQ(ditty_addr_cache_get(&cache, "keyed.HOST", 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              1);

    /* Re-storing the same key refreshes in place rather than leaving a
     * second answer for one name. */
    n = make_list(in, 2);
    ditty_addr_cache_put(&cache, "KEYED.host", 443, in, n);
    ASSERT_EQ(ditty_addr_cache_get(&cache, "keyed.host", 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              2);
}

static void test_answers_expire(void)
{
    ditty_test_clock_reset();
    DittyAddrCache cache;
    memset(&cache, 0, sizeof(cache));
    DittyAddr in[DITTY_ADDR_CACHE_MAX_ADDRS];
    DittyAddr out[DITTY_ADDR_CACHE_MAX_ADDRS];

    int n = make_list(in, 1);
    ditty_addr_cache_put(&cache, "Expiring.Host", 443, in, n);
    ASSERT_EQ(ditty_addr_cache_get(&cache, "expiring.host", 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              1);

    /* A second short of the deadline: still an answer. */
    ditty_test_clock_advance_ms(
        (long)(DITTY_ADDR_CACHE_TTL_SECONDS * 1000.0) - 1000);
    ASSERT_EQ(ditty_addr_cache_get(&cache, "expiring.host", 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              1);

    /* Past it: a miss, and the next lookup reports the expiry too. */
    ditty_test_clock_advance_ms(2000);
    ASSERT_EQ(ditty_addr_cache_get(&cache, "expiring.host", 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              0);
    ASSERT_EQ(ditty_addr_cache_get(&cache, "expiring.host", 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              0);

    /* And it can be remembered again. */
    n = make_list(in, 1);
    ditty_addr_cache_put(&cache, "expiring.host", 443, in, n);
    ASSERT_EQ(ditty_addr_cache_get(&cache, "expiring.host", 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              1);
}

static void test_refusals_are_quiet(void)
{
    ditty_test_clock_reset();
    DittyAddrCache cache;
    memset(&cache, 0, sizeof(cache));
    DittyAddr in[DITTY_ADDR_CACHE_MAX_ADDRS];
    DittyAddr out[DITTY_ADDR_CACHE_MAX_ADDRS];

    int n = make_list(in, 1);

    char longhost[512];
    memset(longhost, 'a', sizeof(longhost) - 1);
    longhost[sizeof(longhost) - 1] = '\0';
    ditty_addr_cache_put(&cache, longhost, 443, in, n);
    ASSERT_EQ(ditty_addr_cache_get(&cache, longhost, 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              0);

    /* A list whose lengths are impossible is refused rather than copied. */
    in[0].len = 0;
    ditty_addr_cache_put(&cache, "Bad.Lengths", 443, in, n);
    in[0].len = 129;
    ditty_addr_cache_put(&cache, "Bad.Lengths", 443, in, n);
    in[0].len = (unsigned)sizeof(struct sockaddr_in);
    ASSERT_EQ(ditty_addr_cache_get(&cache, "bad.lengths", 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              0);
    ASSERT_EQ(ditty_addr_cache_get(&cache, "Bad.Lengths", 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              0);

    /* Fill the table and one past it: the newest name is remembered (the
     * table's own hand decides what gives), and every remembered answer is
     * still exactly what was stored. */
    char name[64];
    for (int i = 0; i < 32; i++) {
        snprintf(name, sizeof(name), "fill%02d.host", i);
        n = make_list(in, 1);
        ditty_addr_cache_put(&cache, name, 443, in, n);
    }
    snprintf(name, sizeof(name), "fill31.host");
    ASSERT_EQ(ditty_addr_cache_get(&cache, name, 443, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              1);
    const struct sockaddr_in *sa =
        (const struct sockaddr_in *)(const void *)out[0].u.bytes;
    ASSERT_EQ(sa->sin_family, (int)AF_INET);
    for (int i = 32 - DITTY_ADDR_CACHE_ENTRIES; i < 32; i++) {
        snprintf(name, sizeof(name), "fill%02d.host", i);
        ASSERT_EQ(ditty_addr_cache_get(&cache, name, 443, out,
                                       DITTY_ADDR_CACHE_MAX_ADDRS),
                  1);
    }
}

static void test_flush_empties_the_table(void)
{
    ditty_test_clock_reset();
    DittyAddrCache cache;
    memset(&cache, 0, sizeof(cache));
    DittyAddr in[DITTY_ADDR_CACHE_MAX_ADDRS];
    DittyAddr out[DITTY_ADDR_CACHE_MAX_ADDRS];

    int n = make_list(in, 2);
    ditty_addr_cache_put(&cache, "flush.me", 80, in, n);
    ASSERT_EQ(ditty_addr_cache_get(&cache, "flush.me", 80, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              2);
    ditty_addr_cache_flush(&cache);
    ASSERT_EQ(ditty_addr_cache_get(&cache, "flush.me", 80, out,
                                   DITTY_ADDR_CACHE_MAX_ADDRS),
              0);
    ditty_addr_cache_flush(NULL); /* NULL-safe */
}

int main(void)
{
    printf("test_addr_cache:\n");
    RUN_TEST(test_miss_is_not_an_error);
    RUN_TEST(test_put_then_get_round_trips_the_list);
    RUN_TEST(test_key_is_the_name_and_the_port);
    RUN_TEST(test_answers_expire);
    RUN_TEST(test_refusals_are_quiet);
    RUN_TEST(test_flush_empties_the_table);
    TEST_SUMMARY();
}
