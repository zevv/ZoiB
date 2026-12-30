/* greatest with an assertion on zoib_result that prints both codes. */
#ifndef TEST_TEST_H
#define TEST_TEST_H
#define GREATEST_VA_ARGS
#include "greatest.h"

#define ASSERT_RC(want, call) do { \
    int rc_ = (int)(call); \
    ASSERT_EQ_FMT((int)(want), rc_, "%d"); \
} while (0)

/* The wire fields include all eight bytes, without a terminator when full. */
template<class Field, size_t N>
static bool valid_field(int (*check)(const Field *), const char (&text)[N])
{
    Field value{};
    static_assert(N - 1 <= sizeof value.text);
    memcpy(value.text, text, N - 1);
    return check(&value);
}

#endif
