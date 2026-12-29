/* ditty_clock.h - the one monotonic clock. Leaf module: no dependencies. */

#ifndef DITTY_CLOCK_H
#define DITTY_CLOCK_H

#include <stdint.h>

/* Nanoseconds from an unspecified origin; never goes backwards. */
uint64_t ditty_monotonic_ns(void);

static inline double ditty_monotonic_seconds(void)
{
    return (double)ditty_monotonic_ns() / 1e9;
}

/* Milliseconds from now to `deadline` (monotonic seconds). 0 means due;
 * a positive remainder never truncates to 0. */
static inline int ditty_until_ms(double deadline)
{
    double left = (deadline - ditty_monotonic_seconds()) * 1000.0;
    if (!(left > 1e-6))
        return 0;
    if (left >= 2147483000.0)
        return 2147483000;
    int ms = (int)(left + 1e-6);
    return ms > 0 ? ms : 1;
}

#endif /* DITTY_CLOCK_H */
