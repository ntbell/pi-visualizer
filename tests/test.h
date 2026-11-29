/* Minimal test harness: CHECK records failures and keeps going. */
#ifndef VIS_TEST_H
#define VIS_TEST_H

#include <stdio.h>

static int test_failures, test_checks;

#define CHECK(cond, ...) do {                                              \
        test_checks++;                                                     \
        if (!(cond)) {                                                     \
            test_failures++;                                               \
            fprintf(stderr, "  FAIL %s:%d: %s — ", __FILE__, __LINE__, #cond); \
            fprintf(stderr, __VA_ARGS__);                                  \
            fprintf(stderr, "\n");                                         \
        }                                                                  \
    } while (0)

#define RUN(fn) do { fprintf(stderr, "%s\n", #fn); fn(); } while (0)

#define TEST_SUMMARY() (fprintf(stderr, "%d checks, %d failed\n", test_checks, test_failures), \
                        test_failures ? 1 : 0)

#endif
