/* fake_clock.h - the test-owned monotonic clock.
 *
 * A test binary that links fake_clock.c INSTEAD of src/ditty_clock.c owns
 * time: it stands still unless the test advances it. The production code
 * calls ditty_monotonic_ns() and gets whichever definition is linked.
 */

#ifndef DITTY_TEST_FAKE_CLOCK_H
#define DITTY_TEST_FAKE_CLOCK_H

/* Move the clock forward (never backwards). */
void ditty_test_clock_advance_ms(long ms);

/* Back to the base - a fresh test starts from a known instant. */
void ditty_test_clock_reset(void);

#endif /* DITTY_TEST_FAKE_CLOCK_H */
