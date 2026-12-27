/* greatest with an assertion on zoib_result that prints both codes. */
#ifndef TEST_TEST_H
#define TEST_TEST_H
#include "greatest.h"

#define ASSERT_RC(want, call) do { \
    int rc_ = (int)(call); \
    ASSERT_EQ_FMT((int)(want), rc_, "%d"); \
} while (0)

#endif
