#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/reveal-notice.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); } } while (0)

static int refused, allocation_failure;
static unsigned calls;
static unsigned placements;
static void *expected;
static double canonical, placed;

static void *
allocate(size_t size)
{
	return allocation_failure ? NULL : malloc(size);
}

#define malloc allocate
#include "../src/menubar/reveal-notice.c"
#undef malloc

static int
post(void)
{
	++calls;
	return refused;
}

static double
readamount(void *space)
{
	CHECK(space == expected);
	return canonical;
}

static void
place(void *space, unsigned connection, double amount)
{
	CHECK(space == expected && connection == 17);
	++placements;
	placed = amount;
}

int
main(void)
{
	struct mak4_reveal_notices state = {0};
	int first, second;
	unsigned before;

	CHECK(!mak4_reveal_notice(&state, NULL, 0, post));
	CHECK(!mak4_reveal_notice(&state, &first, NAN, post));
	CHECK(!mak4_reveal_notice(&state, &first, -1, post));
	CHECK(!mak4_reveal_notice(&state, &first, INFINITY, post));
	CHECK(!mak4_reveal_notice(&state, &first, 2, post));
	CHECK(!calls);
	CHECK(mak4_reveal_notice(&state, &first, 1, post) == 1);
	/* A rebuild positions at zero while the canonical amount stays .6.
	 * Remember .6 so the final canonical zero still posts.
	 */
	CHECK(mak4_reveal_notice(&state, &first, .6, post) == 1);
	CHECK(!mak4_reveal_notice(&state, &first, .6, post));
	CHECK(mak4_reveal_notice(&state, &first, 0, post) == 1);
	CHECK(!mak4_reveal_notice(&state, &first, 0, post));
	CHECK(mak4_reveal_notice(&state, &second, 0, post) == 1);
	CHECK(calls == 4 && state.posts == 4);
	refused = 1;
	CHECK(mak4_reveal_notice(&state, &first, .5, post) < 0);
	CHECK(state.posts == 4 && state.failures == 1);
	refused = 0;
	CHECK(mak4_reveal_notice(&state, &first, .5, post) == 1);
	CHECK(calls == 6 && state.posts == 5);
	mak4_reveal_notices_clear(&state);
	CHECK(!state.entries && state.posts == 5);
	CHECK(state.failures == 1);
	allocation_failure = 1;
	CHECK(mak4_reveal_notice(&state, &first, 0, post) == 1);
	CHECK(mak4_reveal_notice(&state, &first, 0, post) == 1);
	CHECK(!state.entries);
	allocation_failure = 0;
	CHECK(mak4_reveal_notice(&state, &first, 0, post) == 1);
	CHECK(!mak4_reveal_notice(&state, &first, 0, post));
	mak4_reveal_notices_clear(&state);
	mak4_reveal_notices_clear(&state);
	expected = &first;
	before = calls;
	canonical = .6;
	mak4_reveal_step(&state, &first, 17, readamount, place, post);
	mak4_reveal_step(&state, &first, 17, readamount, place, post);
	CHECK(placements == 2 && placed == .6 && calls == before + 1);
	canonical = 0;
	mak4_reveal_step(&state, &first, 17, readamount, place, post);
	CHECK(placements == 3 && placed == 0 && calls == before + 2);
	canonical = NAN;
	mak4_reveal_step(&state, &first, 17, readamount, place, post);
	mak4_reveal_step(&state, NULL, 17, readamount, place, post);
	CHECK(placements == 3 && calls == before + 2);
	mak4_reveal_notices_clear(&state);
	puts("PASS: canonical reveal, final hide, independent Spaces, "
	    "notification retry and allocation recovery");
	return 0;
}
