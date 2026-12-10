#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include "helpers.h"

#include "../src/objc.h"
#include "../src/panel/window-events.h"

struct watch_ctx {
	id window;
	struct mak4_window_events *events;
	uint32_t identifier;
	CGFloat outside;
};

struct moves_wait {
	unsigned *moves;
	unsigned target;
};

static int
moves_above(void *ctx)
{
	struct moves_wait *w = ctx;

	return *w->moves > w->target;
}

static void
run_watch(void *arg)
{
	struct watch_ctx *ctx = arg;
	__block unsigned moves = 0;
	unsigned before;
	uint32_t ident = ctx->identifier;
	struct moves_wait wait;
	void (^cb)(uint32_t, uint32_t);

	cb = ^(uint32_t type, uint32_t wid) {
	  if (type == 0x326 && wid == ident)
		  ++moves;
	};
	ctx->events = mak4_window_events_start(cb);
	CHECK(ctx->events &&
	      mak4_window_events_watch(ctx->events, &ident, 1) == 1);
	MSG1(void, ctx->window, "setFrameOrigin:", CGPoint,
	     CGPointMake(ctx->outside + 10, 0));
	wait.moves = &moves;
	wait.target = 0;
	test_pump_app_until(moves_above, &wait, .5);
	CHECK(moves > 0 &&
	      mak4_window_events_watch(ctx->events, NULL, 0) == 1);
	test_pump_app_for(.15);
	before = moves;
	MSG1(void, ctx->window, "setFrameOrigin:", CGPoint,
	     CGPointMake(ctx->outside + 20, 0));
	test_pump_app_for(.15);
	CHECK(moves == before);
	mak4_window_events_stop(ctx->events);
	ctx->events = mak4_window_events_start(cb);
	CHECK(ctx->events &&
	      mak4_window_events_watch(ctx->events, &ident, 1) == 1);
	MSG1(void, ctx->window, "setFrameOrigin:", CGPoint,
	     CGPointMake(ctx->outside + 30, 0));
	wait.target = before;
	test_pump_app_until(moves_above, &wait, .5);
	CHECK(moves > before);
	puts("PASS: own-window movement, withdrawal and restart without "
	     "native menu windows");
}

int
main(void)
{
	void *pool;
	id screens;
	unsigned long i, n;
	CGFloat outside = 0;
	struct watch_ctx ctx;
	int threw;

	pool = objc_autoreleasePoolPush();
	test_app_init(1);
	screens = MSG(id, CLS("NSScreen"), "screens");
	n = mak4_count(screens);
	for (i = 0; i < n; i++) {
		CGRect frame = MSG(CGRect, mak4_at(screens, i), "frame");

		if (CGRectGetMaxX(frame) > outside)
			outside = CGRectGetMaxX(frame);
	}
	outside += 100;
	memset(&ctx, 0, sizeof(ctx));
	ctx.outside = outside;
	ctx.window =
		MSG4(id, MSG(id, CLS("NSPanel"), "alloc"),
		     "initWithContentRect:styleMask:backing:defer:", CGRect,
		     CGRectMake(outside, 0, 1, 1), unsigned long, 0UL,
		     unsigned long, 2UL, BOOL, NO);
	MSG1(void, ctx.window, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, ctx.window, "setIgnoresMouseEvents:", BOOL, YES);
	MSG(void, ctx.window, "orderFrontRegardless");
	ctx.identifier = (uint32_t)MSG(long, ctx.window, "windowNumber");

	threw = mak4_try(run_watch, &ctx);
	mak4_window_events_stop(ctx.events);
	MSG(void, ctx.window, "close");
	MSG(void, ctx.window, "release");
	CHECK(!threw);
	objc_autoreleasePoolPop(pool);
	return 0;
}
