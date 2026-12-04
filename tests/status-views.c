#define TEST_APPKIT
#include "helpers.h"

#include "../src/menubar/status-views.h"

static id
noroot(id view, CGRect *slot)
{
	(void)view;
	(void)slot;
	return nil;
}

static void
nomark(id root)
{
	(void)root;
}

static void
lock_unlock(void *ctx)
{
	id view = (id)ctx;

	MSG(void, view, "lockFocus");
	MSG(void, view, "unlockFocus");
}

static int
focuses(id view)
{
	return !mak4_try(lock_unlock, view);
}

int
main(void)
{
	void *pool;
	struct StatusViewCalls calls = { noroot, nomark };
	id view, context, model;

	pool = objc_autoreleasePoolPush();
	MSG(id, CLS("NSApplication"), "sharedApplication");
	view = MSG1(id, MSG(id, CLS("NSView"), "alloc"),
	            "initWithFrame:", CGRect, CGRectMake(0, 0, 22, 22));
	/* The contract: AppKit raises for a windowless view. */
	CHECK(!focuses(view));
	mak4_status_views_hook(&calls);
	CHECK(mak4_status_views_hooked());
	/* Hooked, a windowless view outside any item draws nowhere. */
	context = MSG(id, CLS("NSGraphicsContext"), "currentContext");
	CHECK(focuses(view));
	CHECK(MSG(id, CLS("NSGraphicsContext"), "currentContext") == context);
	model = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	             "initWithContentRect:styleMask:backing:defer:", CGRect,
	             CGRectMake(0, 0, 22, 22), unsigned long, 0UL,
	             unsigned long, 2UL, BOOL, YES);
	MSG1(void, model, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, MSG(id, model, "contentView"), "addSubview:", id, view);
	CHECK(MSG(id, view, "window") == model &&
	      MSG(long, model, "windowNumber") == -1);
	CHECK(focuses(view));
	CHECK(MSG(long, model, "windowNumber") == -1);
	CHECK(MSG(id, CLS("NSGraphicsContext"), "currentContext") == context);
	MSG(void, view, "removeFromSuperview");
	MSG(void, model, "close");
	MSG(void, model, "release");
	mak4_status_views_unhook();
	CHECK(!mak4_status_views_hooked());
	CHECK(!focuses(view));
	MSG(void, view, "release");
	objc_autoreleasePoolPop(pool);
	return 0;
}
