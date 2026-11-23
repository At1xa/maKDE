#include "helpers.h"
#include <CoreGraphics/CGGeometry.h>
#include <stdint.h>

#include "../src/menubar/companion-trace.h"
#include "../src/menubar/companions.h"

static unsigned char space[0x140], links[4][0x300];
static struct mak4_companion_literal seen;
static unsigned calls, bounds_calls;
static int fixed;

static double height(void *v) { CHECK(v == space); return 20; }
static CGRect bounds(void *v) { CHECK(v == space); return CGRectMake(10, 0, 1000, 24); }
static float offset(void *v) { CHECK(v == space); return 10; }
static int stationary(void *v) { CHECK(v == space); return fixed; }
static void walk(void *v, void (^visit)(void *, void *)) {
	CHECK(v == space); visit(space, (void *)(uintptr_t)1); visit(space, (void *)(uintptr_t)2);
}
static void invoke(struct mak4_companion_literal *lit, void *v, void *w) {
	CHECK(v == space && (w == (void *)(uintptr_t)1 || w == (void *)(uintptr_t)2) && lit->space == space);
	seen = *lit; ++calls;
}
static CGRect window_bounds(void *w) { CHECK(w != NULL); ++bounds_calls; return CGRectMake(0, 0, 100, 20); }
static void *info(unsigned conn, void *v) { CHECK(conn == 7 && v == space); return NULL; }

int
main(void)
{
	struct mak4_companions state = {0};
	static const size_t offsets[] = {0x20, 0xe0, 0x290};
	void *session = links[0], *next;
	uint64_t mode = 9;
	size_t i;

	for (i = 0; i < 3; ++i) {
		next = links[i + 1];
		memcpy(links[i] + offsets[i], &next, sizeof(next));
	}
	memcpy(links[3] + 0x10, &mode, sizeof(mode));
	state.native = (struct mak4_companion_native){height, bounds, offset,
	    stationary, walk, invoke, window_bounds, info, NULL};
	state.session = &session;
	state.bar_height = 48;
	mak4_companions_place(&state, space, 7, .5);
	CHECK(calls == 2 && state.moves == 2 && state.placements == 1 &&
	    seen.mode == mode && seen.travel == 29 &&
	    seen.bar.size.height == 48 && seen.bar.origin.x == 10 &&
	    bounds_calls == 4 && state.trace.count == 3);
	mak4_companion_trace_clear(&state.trace);

	/* A missing session link uses the native zero mode. */
	memset(links[1] + offsets[1], 0, sizeof(next));
	state.bar_height = 0;
	mak4_companions_place(&state, space, 0, 0);
	CHECK(seen.mode == 0 && seen.travel == 34 && seen.bar.size.height == 24);
	mak4_companion_trace_clear(&state.trace);

	fixed = 1; state.session = NULL; state.trace.count = MAK4_COMPANION_TRACE_LIMIT;
	bounds_calls = 0;
	mak4_companions_place(&state, space, 7, 0);
	CHECK(seen.travel == 0 && calls == 6 && state.moves == 6 && bounds_calls == 0 && state.placements == 3);
	state.trace.count = 0;
	puts("PASS: companion placement, mode chain and bounded tracing");
	return 0;
}
