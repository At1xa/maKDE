#ifndef MAK4_TESTS_CHECK_H
#define MAK4_TESTS_CHECK_H

#include <stdio.h>

static int check_passed = 0;
static int check_failed = 0;

static inline void
check_section(const char *name)
{
	printf("\n== %s\n", name);
}

static inline void
check_that(int ok, const char *description)
{
	printf("  %s  %s\n", ok ? "PASS" : "FAIL", description);
	if (ok)
		check_passed++;
	else
		check_failed++;
}

static inline void
check_equal_ll(long long actual, long long expected, const char *description)
{
	int ok = actual == expected;

	check_that(ok, description);
	if (!ok)
		printf("        got %lld, expected %lld\n", actual, expected);
}

static inline void
check_equal_ull(unsigned long long actual, unsigned long long expected,
    const char *description)
{
	int ok = actual == expected;

	check_that(ok, description);
	if (!ok)
		printf("        got %llu, expected %llu\n", actual, expected);
}

static inline int
check_finish(const char *suite)
{
	printf("\n%s: %d passed, %d failed\n", suite, check_passed,
	    check_failed);
	return check_failed ? 1 : 0;
}

#endif
