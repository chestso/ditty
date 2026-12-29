/* fake_clock.c - the test-owned clock (see fake_clock.h) */

#include <stdint.h>

#include "fake_clock.h"

/* A nonzero base: a deadline of 0 must never look "already passed"
 * because the origin happened to be 0. */
#define DITTY_FAKE_CLOCK_BASE_SECONDS 100000ULL

static uint64_t g_now_ns = DITTY_FAKE_CLOCK_BASE_SECONDS * 1000000000ULL;

uint64_t ditty_monotonic_ns(void)
{
    return g_now_ns;
}

void ditty_test_clock_advance_ms(long ms)
{
    if (ms > 0)
        g_now_ns += (uint64_t)ms * 1000000ULL;
}

void ditty_test_clock_reset(void)
{
    g_now_ns = DITTY_FAKE_CLOCK_BASE_SECONDS * 1000000000ULL;
}
