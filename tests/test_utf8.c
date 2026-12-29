/* test_utf8.c - UTF-8 helpers must not read past truncated sequences.
 *
 * Each input is allocated in an exactly sized buffer so AddressSanitizer
 * reports any read beyond the terminating NUL.
 */

#include "../include/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int tests_run = 0;
static int tests_passed = 0;

#define ASSERT_TRUE(cond, msg)                                   \
    do {                                                         \
        tests_run++;                                             \
        if (cond) {                                              \
            tests_passed++;                                      \
        } else {                                                 \
            fprintf(stderr, "FAIL: %s: condition false\n", msg); \
        }                                                        \
    } while (0)

#define ASSERT_INT(actual, expected, msg)                           \
    do {                                                            \
        tests_run++;                                                \
        if ((actual) == (expected)) {                               \
            tests_passed++;                                         \
        } else {                                                    \
            fprintf(stderr, "FAIL: %s: expected %d, got %d\n", msg, \
                    (int)(expected), (int)(actual));                \
        }                                                           \
    } while (0)

#define ASSERT_PTR_EQ(actual, expected, msg)                      \
    do {                                                          \
        tests_run++;                                              \
        if ((const char *)(actual) == (const char *)(expected)) { \
            tests_passed++;                                       \
        } else {                                                  \
            fprintf(stderr, "FAIL: %s: pointer mismatch\n", msg); \
        }                                                         \
    } while (0)

/* Copy BYTES (including the trailing NUL) into an exact-size heap buffer. */
static char *exact_copy(const unsigned char *bytes, size_t len)
{
    char *buf = malloc(len);
    if (!buf) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    memcpy(buf, bytes, len);
    return buf;
}

/* Exercise every public decoder on a truncated input. EXPECT_BYTES is the
 * number of bytes utf8_char_bytes() consumes for the first character. */
static void check_truncated(const unsigned char *bytes, size_t len,
                            int expect_bytes, const char *label)
{
    char *str = exact_copy(bytes, len);

    ASSERT_INT(utf8_char_bytes(str), expect_bytes, label);
    ASSERT_INT(utf8_strlen(str), 1, label);
    ASSERT_PTR_EQ(utf8_char_at(str, 0), str, label);
    ASSERT_PTR_EQ(utf8_next_char(str), str + expect_bytes, label);
    ASSERT_INT(utf8_byte_offset(str, 1), expect_bytes, label);
    ASSERT_INT(utf8_grapheme_bytes(str), (int)expect_bytes, label);
    ASSERT_INT(utf8_get_codepoint(str), -1, label);
    ASSERT_TRUE(utf8_validate(str) == 0, label);
    (void)utf8_grapheme_byte_offset(str, 1);
    (void)utf8_display_width(str);

    free(str);
}

static void test_truncated_2_byte(void)
{
    static const unsigned char seq[] = { 0xC3, 0x00 };
    check_truncated(seq, sizeof(seq), 1, "truncated 2-byte sequence");
}

static void test_truncated_3_byte(void)
{
    static const unsigned char lead[] = { 0xE2, 0x00 };
    static const unsigned char one_cont[] = { 0xE2, 0x82, 0x00 };
    check_truncated(lead, sizeof(lead), 1, "3-byte lead only");
    check_truncated(one_cont, sizeof(one_cont), 2, "3-byte with one continuation");
}

static void test_truncated_4_byte(void)
{
    static const unsigned char lead[] = { 0xF0, 0x00 };
    static const unsigned char one_cont[] = { 0xF0, 0x9F, 0x00 };
    static const unsigned char two_cont[] = { 0xF0, 0x9F, 0x92, 0x00 };
    check_truncated(lead, sizeof(lead), 1, "4-byte lead only");
    check_truncated(one_cont, sizeof(one_cont), 2, "4-byte with one continuation");
    check_truncated(two_cont, sizeof(two_cont), 3, "4-byte with two continuations");
}

static void test_truncated_before_non_continuation(void)
{
    static const unsigned char mixed[] = { 0xE2, 'A', 0x00 };
    char *str = exact_copy(mixed, sizeof(mixed));

    ASSERT_INT(utf8_char_bytes(str), 1, "stops at non-continuation byte");
    ASSERT_INT(utf8_get_codepoint(str), -1, "invalid sequence yields -1");
    ASSERT_INT(utf8_strlen(str), 2, "invalid byte then ASCII");
    ASSERT_INT(utf8_display_width(str), 2, "display width survives invalid byte");
    ASSERT_TRUE(utf8_validate(str) == 0, "non-continuation is invalid");

    free(str);
}

static void test_valid_sequences(void)
{
    static const unsigned char ascii[] = { 'A', 0x00 };
    static const unsigned char two[] = { 0xC3, 0xA9, 0x00 };              /* é */
    static const unsigned char three[] = { 0xE2, 0x82, 0xAC, 0x00 };      /* € */
    static const unsigned char four[] = { 0xF0, 0x9F, 0x98, 0x80, 0x00 }; /* 😀 */

    char *s = exact_copy(ascii, sizeof(ascii));
    ASSERT_INT(utf8_strlen(s), 1, "ascii length");
    ASSERT_INT(utf8_get_codepoint(s), 'A', "ascii codepoint");
    ASSERT_INT(utf8_char_bytes(s), 1, "ascii bytes");
    ASSERT_INT(utf8_display_width(s), 1, "ascii width");
    ASSERT_TRUE(utf8_validate(s) == 1, "ascii valid");
    free(s);

    s = exact_copy(two, sizeof(two));
    ASSERT_INT(utf8_strlen(s), 1, "2-byte length");
    ASSERT_INT(utf8_get_codepoint(s), 0x00E9, "2-byte codepoint");
    ASSERT_INT(utf8_char_bytes(s), 2, "2-byte bytes");
    ASSERT_INT(utf8_display_width(s), 1, "2-byte width");
    ASSERT_TRUE(utf8_validate(s) == 1, "2-byte valid");
    free(s);

    s = exact_copy(three, sizeof(three));
    ASSERT_INT(utf8_strlen(s), 1, "3-byte length");
    ASSERT_INT(utf8_get_codepoint(s), 0x20AC, "3-byte codepoint");
    ASSERT_INT(utf8_char_bytes(s), 3, "3-byte bytes");
    ASSERT_INT(utf8_display_width(s), 1, "3-byte width");
    ASSERT_TRUE(utf8_validate(s) == 1, "3-byte valid");
    free(s);

    s = exact_copy(four, sizeof(four));
    ASSERT_INT(utf8_strlen(s), 1, "4-byte length");
    ASSERT_INT(utf8_get_codepoint(s), 0x1F600, "4-byte codepoint");
    ASSERT_INT(utf8_char_bytes(s), 4, "4-byte bytes");
    ASSERT_INT(utf8_display_width(s), 2, "4-byte width");
    ASSERT_TRUE(utf8_validate(s) == 1, "4-byte valid");
    free(s);
}

static void test_complete_prefix(void)
{
    static const unsigned char plain[] = "abc";
    ASSERT_INT(utf8_complete_prefix(plain, 3), 3, "ascii prefix is whole");

    static const unsigned char one_of_three[] = { 'a', 'b', 0xE2 };
    ASSERT_INT(utf8_complete_prefix(one_of_three, 3), 2,
               "incomplete 3-byte lead is held back");

    static const unsigned char two_of_three[] = { 'a', 'b', 0xE2, 0x82 };
    ASSERT_INT(utf8_complete_prefix(two_of_three, 4), 2,
               "incomplete 3-byte continuation is held back");

    static const unsigned char three_of_four[] = { 'x', 0xF0, 0x9F, 0x98 };
    ASSERT_INT(utf8_complete_prefix(three_of_four, 4), 1,
               "incomplete 4-byte sequence is held back");

    static const unsigned char full[] = { 'a', 0xE2, 0x82, 0xAC, 'b' };
    ASSERT_INT(utf8_complete_prefix(full, 5), 5,
               "complete multibyte sequence is not held back");

    static const unsigned char bad_lead[] = { 'a', 0xFF };
    ASSERT_INT(utf8_complete_prefix(bad_lead, 2), 2,
               "invalid lead byte decodes now as U+FFFD");

    static const unsigned char bad_cont[] = { 'a', 0xE2, 0x28 };
    ASSERT_INT(utf8_complete_prefix(bad_cont, 3), 3,
               "invalid continuation decodes now as U+FFFD");

    static const unsigned char bad_range[] = { 0xE0, 0x80 };
    ASSERT_INT(utf8_complete_prefix(bad_range, 2), 2,
               "overlong prefix is invalid, not incomplete");

    ASSERT_INT(utf8_complete_prefix(NULL, 0), 0, "empty input has no prefix");
}

int main(void)
{
    test_truncated_2_byte();
    test_truncated_3_byte();
    test_truncated_4_byte();
    test_truncated_before_non_continuation();
    test_valid_sequences();
    test_complete_prefix();

    printf("%d/%d tests passed.\n", tests_passed, tests_run);
    return tests_passed == tests_run ? 0 : 1;
}
