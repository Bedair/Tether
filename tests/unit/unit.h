/* SPDX-License-Identifier: Apache-2.0 */
/* Minimal unit-test helpers for host tests (tests/unit/test_*.c). */
#ifndef TETHER_UNIT_H
#define TETHER_UNIT_H

#include <stdio.h>
#include <stdlib.h>

static int unit_failures;
static int unit_checks;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        unit_checks++;                                                                    \
        if (!(cond)) {                                                                    \
            unit_failures++;                                                              \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                                 \
    } while (0)

#define CHECK_EQ(a, b) CHECK((long long)(a) == (long long)(b))

static inline int unit_done(const char *name)
{
    (void)printf("%s: %d checks, %d failed\n", name, unit_checks, unit_failures);
    return unit_failures == 0 ? 0 : 1;
}

#endif
