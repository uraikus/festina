/* Random values in the runtime (specification.md 3.20): what each kind
 * looks like, the range it keeps to, and what it refuses. Nothing here
 * can say that the values are random, only that they are spread as random
 * ones would be, by margins a fair source misses less than once in 10^15
 * runs. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "check.h"
#include "festrt.h"

/* Inside a loop, a check that fails is kept for one CHECK after it, so a
 * loop of thousands counts as the one check it is. */
static bool held = true;
#define HOLD(condition) (held = held && (condition))
#define HELD()                                                                           \
    do {                                                                                 \
        CHECK(held);                                                                     \
        held = true;                                                                     \
    } while (0)

/* Runs nothing itself: takes the failure a call just kept and checks it. */
static void failed_with(const char *expected)
{
    FestText kept = {NULL, 0, 0};
    int64_t line = -1;
    CHECK(festrt_take_failure(&kept, &line) && !festrt_failing());
    festrt_append_text(&kept, "", 1);
    CHECK_STR(kept.data != NULL ? kept.data : "", expected);
    festrt_text_free(&kept);
}

static void texts(void)
{
    FestText text = {NULL, 0, 0};
    int seen[128] = {0};
    festrt_random_text(&text, 0, 0);
    CHECK(text.length == 0);
    festrt_random_text(&text, 1, 0);
    CHECK(text.length == 1);
    festrt_random_text(&text, 62000, 0);
    CHECK(text.length == 62000);
    for (uint64_t i = 0; i < text.length; i++) {
        unsigned char c = (unsigned char)text.data[i];
        HOLD(c < 128 && ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                          (c >= '0' && c <= '9')));
        if (c < 128) {
            seen[c]++;
        }
    }
    HELD();
    /* Each of the 62 characters is as likely as the next: about 1000 each. */
    int kinds = 0;
    for (int c = 0; c < 128; c++) {
        kinds += seen[c] > 0;
        HOLD(seen[c] == 0 || (seen[c] > 700 && seen[c] < 1300));
    }
    HELD();
    CHECK(kinds == 62);
    /* A new text replaces what the slot held, and two are not alike. */
    FestText other = {NULL, 0, 0};
    festrt_random_text(&text, 22, 0);
    festrt_random_text(&other, 22, 0);
    CHECK(text.length == 22 && other.length == 22 && memcmp(text.data, other.data, 22) != 0);

    festrt_catch(NULL, true);
    festrt_random_text(&text, -1, 0);
    failed_with("random text can't have -1 characters.");
    CHECK(text.length == 22); /* left as it was */
    festrt_random_text(&text, INT64_MIN, 0);
    failed_with("random text can't have -9223372036854775808 characters.");
    festrt_catch(NULL, false);
    festrt_text_free(&text);
    festrt_text_free(&other);
}

/* Whether `text` is a UUID of `version`: lowercase hex in groups of 8, 4,
 * 4, 4 and 12, with the version and the variant where RFC 9562 puts them. */
static bool is_uuid(const FestText *text, char version)
{
    if (text->length != 36) {
        return false;
    }
    for (size_t i = 0; i < 36; i++) {
        char c = text->data[i];
        bool hyphen = i == 8 || i == 13 || i == 18 || i == 23;
        if (hyphen ? c != '-' : !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return text->data[14] == version && strchr("89ab", text->data[19]) != NULL;
}

static void uuids(void)
{
    FestText text = {NULL, 0, 0}, last = {NULL, 0, 0};
    int ones[128] = {0};
    for (int i = 0; i < 2000; i++) {
        festrt_random_uuid(&text, false);
        HOLD(is_uuid(&text, '4'));
        for (size_t bit = 0; bit < 128 && text.length == 36; bit++) {
            /* Bit `bit` of the 32 hex digits. */
            size_t digit = bit / 4, skip = (digit >= 8) + (digit >= 12) + (digit >= 16) +
                                           (digit >= 20);
            char c = text.data[digit + skip];
            int value = c <= '9' ? c - '0' : c - 'a' + 10;
            ones[bit] += (value >> (3 - bit % 4)) & 1;
        }
    }
    HELD();
    /* Six bits are fixed: 0100 for the version and 10 for the variant. The
     * other 122 are each set about half the time. */
    for (size_t bit = 0; bit < 128; bit++) {
        if (bit >= 48 && bit < 52) {
            HOLD(ones[bit] == (bit == 49 ? 2000 : 0));
        } else if (bit == 64 || bit == 65) {
            HOLD(ones[bit] == (bit == 64 ? 2000 : 0));
        } else {
            HOLD(ones[bit] > 800 && ones[bit] < 1200);
        }
    }
    HELD();

    /* Version 7 from the clock: each sorts after the one before, as text. */
    festrt_random_uuid(&last, true);
    CHECK(is_uuid(&last, '7'));
    for (int i = 0; i < 5000; i++) {
        festrt_random_uuid(&text, true);
        HOLD(is_uuid(&text, '7'));
        HOLD(text.length == 36 && last.length == 36 && memcmp(last.data, text.data, 36) < 0);
        festrt_text_copy(&last, &text);
    }
    HELD();

    /* The 16 bytes, with the time given: it fills the first 48 bits, then
     * come the version, 12 bits, the variant and 62 bits. */
    uint8_t bytes[16], before[16];
    uint64_t far = UINT64_C(0x0000F00000000000); /* later than any clock gave above */
    festrt_uuid7_bytes(far + UINT64_C(0x123456789A), bytes);
    static const uint8_t time[6] = {0xF0, 0x12, 0x34, 0x56, 0x78, 0x9A};
    CHECK(memcmp(bytes, time, 6) == 0);
    CHECK((bytes[6] & 0xF0) == 0x70 && (bytes[8] & 0xC0) == 0x80);
    /* The same millisecond, many times over: still in order, and the time
     * stays. A clock that goes back changes nothing about that. */
    for (int i = 0; i < 20000; i++) {
        memcpy(before, bytes, 16);
        festrt_uuid7_bytes(far + UINT64_C(0x123456789A) - (i % 3 == 0 ? 500 : 0), bytes);
        HOLD(memcmp(before, bytes, 16) < 0);
        HOLD(memcmp(bytes, time, 6) == 0);
        HOLD((bytes[6] & 0xF0) == 0x70 && (bytes[8] & 0xC0) == 0x80);
    }
    HELD();
    /* A later millisecond starts afresh, with room left to count upward. */
    memcpy(before, bytes, 16);
    festrt_uuid7_bytes(far + UINT64_C(0x123456789B), bytes);
    CHECK(memcmp(before, bytes, 16) < 0 && bytes[5] == 0x9B);
    CHECK((bytes[6] & 0x08) == 0);
    /* Each of the 74 bits after the time is sometimes set and sometimes
     * clear when a millisecond starts, but for the first, kept clear. */
    uint8_t set[16] = {0}, clear[16] = {0};
    for (uint64_t i = 0; i < 400; i++) {
        festrt_uuid7_bytes(far + UINT64_C(0x4000000000) + i, bytes);
        for (size_t b = 6; b < 16; b++) {
            set[b] |= bytes[b];
            clear[b] |= (uint8_t)~bytes[b];
        }
    }
    CHECK(set[6] == 0x77 && clear[6] == 0x8F); /* 0111, then a clear bit and three free */
    CHECK(set[8] == 0xBF && clear[8] == 0x7F); /* 10, then six free */
    for (size_t b = 7; b < 16; b++) {
        CHECK(b == 8 || (set[b] == 0xFF && clear[b] == 0xFF));
    }
    /* The random bits differ from one time to the next. */
    uint8_t one[16], two[16];
    festrt_uuid7_bytes(far + UINT64_C(0x2000000000), one);
    festrt_uuid7_bytes(far + UINT64_C(0x3000000000), two);
    CHECK(memcmp(one + 7, two + 7, 9) != 0);
    festrt_text_free(&text);
    festrt_text_free(&last);
}

static void integers(void)
{
    int faces[7] = {0};
    for (int i = 0; i < 60000; i++) {
        int64_t roll = festrt_random_integer(1, 6, 0);
        HOLD(roll >= 1 && roll <= 6);
        if (roll >= 1 && roll <= 6) {
            faces[roll]++;
        }
    }
    HELD();
    for (int face = 1; face <= 6; face++) {
        HOLD(faces[face] > 9000 && faces[face] < 11000); /* about 10,000 each */
    }
    HELD();
    CHECK(festrt_random_integer(5, 5, 0) == 5);
    CHECK(festrt_random_integer(-7, -7, 0) == -7);
    CHECK(festrt_random_integer(INT64_MAX, INT64_MAX, 0) == INT64_MAX);
    CHECK(festrt_random_integer(INT64_MIN, INT64_MIN, 0) == INT64_MIN);
    /* Both ends come up, below zero too, and at the ends of what an
     * integer holds. */
    bool low = false, high = false, negative = false, positive = false, top = false,
         bottom = false;
    for (int i = 0; i < 2000; i++) {
        int64_t picked = festrt_random_integer(-1, 0, 0);
        HOLD(picked == -1 || picked == 0);
        low = low || picked == -1;
        high = high || picked == 0;
        picked = festrt_random_integer(INT64_MIN, INT64_MAX, 0);
        negative = negative || picked < 0;
        positive = positive || picked > 0;
        picked = festrt_random_integer(INT64_MAX - 1, INT64_MAX, 0);
        HOLD(picked >= INT64_MAX - 1);
        top = top || picked == INT64_MAX;
        picked = festrt_random_integer(INT64_MIN, INT64_MIN + 1, 0);
        HOLD(picked <= INT64_MIN + 1);
        bottom = bottom || picked == INT64_MIN;
    }
    HELD();
    CHECK(low && high && negative && positive && top && bottom);
    /* A span that is no power of two, where taking the bits as they come
     * would favour the low numbers: three quarters of what 64 bits hold. */
    int upper = 0;
    int64_t most = (int64_t)(UINT64_C(3) << 61);
    for (int i = 0; i < 30000; i++) {
        int64_t picked = festrt_random_integer(0, most - 1, 0);
        HOLD(picked >= 0 && picked < most);
        upper += picked >= most / 3 * 2; /* the top third */
    }
    HELD();
    CHECK(upper > 9300 && upper < 10700);

    festrt_catch(NULL, true);
    CHECK(festrt_random_integer(6, 1, 0) == 0);
    failed_with("a random number runs from the lower bound to the higher, and 6 is greater "
                "than 1.");
    CHECK(festrt_random_integer(INT64_MAX, INT64_MIN, 0) == 0);
    failed_with("a random number runs from the lower bound to the higher, and "
                "9223372036854775807 is greater than -9223372036854775808.");
    festrt_catch(NULL, false);
}

static void decimals(void)
{
    int tenths[10] = {0};
    bool fractional = false;
    for (int i = 0; i < 50000; i++) {
        double picked = festrt_random_decimal(0, 1, 0);
        HOLD(picked >= 0 && picked < 1);
        if (picked >= 0 && picked < 1) {
            tenths[(int)(picked * 10)]++;
        }
        picked = festrt_random_decimal(-2.5, 7.5, 0);
        HOLD(picked >= -2.5 && picked < 7.5);
        fractional = fractional || picked != floor(picked);
    }
    HELD();
    for (int i = 0; i < 10; i++) {
        HOLD(tenths[i] > 4400 && tenths[i] < 5600); /* about 5000 each */
    }
    HELD();
    CHECK(fractional);
    CHECK(festrt_random_decimal(2, 2, 0) == 2);
    CHECK(festrt_random_decimal(-0.5, -0.5, 0) == -0.5);
    for (int i = 0; i < 2000; i++) {
        /* A range wider than a decimal's largest number, and one so narrow
         * that only its lower end is in it. */
        double wide = festrt_random_decimal(-1.7e308, 1.7e308, 0);
        HOLD(isfinite(wide) && wide >= -1.7e308 && wide < 1.7e308);
        double narrow = festrt_random_decimal(1, nextafter(1, 2), 0);
        HOLD(narrow == 1);
        double small = festrt_random_decimal(1e-300, 2e-300, 0);
        HOLD(small >= 1e-300 && small < 2e-300);
    }
    HELD();

    festrt_catch(NULL, true);
    CHECK(festrt_random_decimal(1, 0.5, 0) == 0);
    failed_with("a random number runs from the lower bound to the higher, and 1 is greater "
                "than 0.5.");
    festrt_catch(NULL, false);
}

void test_random(void)
{
    uint8_t bytes[64] = {0}, zeros[64] = {0};
    festrt_set_source("app.fest", true);
    festrt_random_bytes(bytes, 0);
    CHECK(memcmp(bytes, zeros, sizeof bytes) == 0);
    festrt_random_bytes(bytes, sizeof bytes);
    CHECK(memcmp(bytes, zeros, sizeof bytes) != 0);
    texts();
    uuids();
    integers();
    decimals();
}
