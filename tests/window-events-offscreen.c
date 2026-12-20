#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include "helpers.h"

#include "../src/menubar/skylight-build.h"
#include "../src/objc.h"
#include "../src/panel/window-events.h"

struct watch_ctx {
	id window;
	id sentinel;
	struct mkd_window_events *events;
	uint32_t identifier;
	uint32_t sentinel_id;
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

static id
make_offscreen_panel(CGFloat x, CGFloat y)
{
	id panel;

	panel = MSG4(id, MSG(id, CLS("NSPanel"), "alloc"),
	             "initWithContentRect:styleMask:backing:defer:", CGRect,
	             CGRectMake(x, y, 1, 1), unsigned long, 0UL, unsigned long,
	             2UL, BOOL, NO);
	MSG1(void, panel, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, panel, "setIgnoresMouseEvents:", BOOL, YES);
	MSG1(void, panel, "setAlphaValue:", CGFloat, 0.0);
	MSG(void, panel, "orderFrontRegardless");
	return panel;
}

static void
run_watch(void *arg)
{
	struct watch_ctx *ctx = arg;
	__block unsigned moves = 0;
	__block unsigned sentinel_moves = 0;
	unsigned before, before_sentinel;
	uint32_t ident = ctx->identifier;
	uint32_t sentinel_id = ctx->sentinel_id;
	struct moves_wait wait;
	int (*move_win)(int, uint32_t, const CGPoint *);
	int conn;
	void (^cb)(uint32_t, uint32_t);

	move_win = mkd_skylight_sym("SLSMoveWindow");
	conn = mkd_skylight_conn();
	CHECK(move_win && conn);
	cb = ^(uint32_t type, uint32_t wid) {
	  if (type != 0x326)
		  return;
	  if (wid == ident)
		  ++moves;
	  else if (wid == sentinel_id)
		  ++sentinel_moves;
	};
	ctx->events = mkd_window_events_start(cb);
	CHECK(ctx->events &&
	      mkd_window_events_watch(ctx->events, &ident, 1) == 1);
	CHECK(move_win(conn, ident, &(CGPoint){ ctx->outside + 10, 0 }) == 0);
	wait.moves = &moves;
	wait.target = 0;
	test_pump_app_until(moves_above, &wait, .5);
	CHECK(moves > 0 &&
	      mkd_window_events_watch(ctx->events, NULL, 0) == 1 &&
	      mkd_window_events_watch(ctx->events, &sentinel_id, 1) == 1);
	before = moves;
	before_sentinel = sentinel_moves;
	CHECK(move_win(conn, ident, &(CGPoint){ ctx->outside + 20, 0 }) == 0);
	CHECK(move_win(conn, sentinel_id,
	               &(CGPoint){ ctx->outside + 20, 20 }) == 0);
	wait.moves = &sentinel_moves;
	wait.target = before_sentinel;
	test_pump_app_until(moves_above, &wait, .5);
	CHECK(sentinel_moves > before_sentinel && moves == before);
	mkd_window_events_stop(ctx->events);
	ctx->events = mkd_window_events_start(cb);
	CHECK(ctx->events &&
	      mkd_window_events_watch(ctx->events, &ident, 1) == 1);
	CHECK(move_win(conn, ident, &(CGPoint){ ctx->outside + 30, 0 }) == 0);
	wait.moves = &moves;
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
	CGDirectDisplayID displays[16];
	uint32_t i, n = 0;
	CGFloat outside = 0;
	struct watch_ctx ctx;
	int threw;

	pool = objc_autoreleasePoolPush();
	test_app_init(0);
	if (CGGetActiveDisplayList(16, displays, &n) == kCGErrorSuccess) {
		for (i = 0; i < n; i++) {
			CGRect frame = CGDisplayBounds(displays[i]);

			if (CGRectGetMaxX(frame) > outside)
				outside = CGRectGetMaxX(frame);
		}
	}
	outside += 100;
	memset(&ctx, 0, sizeof(ctx));
	ctx.outside = outside;
	ctx.window = make_offscreen_panel(outside, 0);
	ctx.identifier = (uint32_t)MSG(long, ctx.window, "windowNumber");
	ctx.sentinel = make_offscreen_panel(outside, 20);
	ctx.sentinel_id = (uint32_t)MSG(long, ctx.sentinel, "windowNumber");
	CHECK(ctx.identifier && ctx.sentinel_id &&
	      ctx.identifier != ctx.sentinel_id);

	threw = mkd_try(run_watch, &ctx);
	mkd_window_events_stop(ctx.events);
	MSG(void, ctx.sentinel, "close");
	MSG(void, ctx.sentinel, "release");
	MSG(void, ctx.window, "close");
	MSG(void, ctx.window, "release");
	CHECK(!threw);
	objc_autoreleasePoolPop(pool);
	return 0;
}
