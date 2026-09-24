#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/objc.h"
#include "../src/menubar/status-views.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static NSView *
noroot(NSView *view, NSRect *slot)
{
	(void)view;
	(void)slot;
	return nil;
}

static void
nomark(NSView *root)
{
	(void)root;
}

static int
focuses(NSView *view)
{
	@try {
		[view performSelector:@selector(lockFocus)];
		[view performSelector:@selector(unlockFocus)];
	} @catch (NSException *exception) {
		(void)exception;
		return 0;
	}
	return 1;
}

int
main(void)
{
	@autoreleasepool {
		struct StatusViewCalls calls = {noroot, nomark};
		NSView *view = [[NSView alloc]
		    initWithFrame:NSMakeRect(0, 0, 22, 22)];
		NSGraphicsContext *context;
		NSWindow *model;

		[NSApplication sharedApplication];
		/* The contract: AppKit raises for a windowless view. */
		CHECK(!focuses(view));
		mak4_status_views_hook(&calls);
		CHECK(mak4_status_views_hooked());
		/* Hooked, a windowless view outside any item draws nowhere. */
		context = NSGraphicsContext.currentContext;
		CHECK(focuses(view));
		CHECK(NSGraphicsContext.currentContext == context);
		model = [[NSWindow alloc]
		    initWithContentRect:NSMakeRect(0, 0, 22, 22)
		    styleMask:NSWindowStyleMaskBorderless
		    backing:NSBackingStoreBuffered defer:YES];
		model.releasedWhenClosed = NO;
		[model.contentView addSubview:view];
		CHECK(view.window == model && model.windowNumber == -1);
		CHECK(focuses(view));
		CHECK(model.windowNumber == -1);
		CHECK(NSGraphicsContext.currentContext == context);
		[view removeFromSuperview];
		[model close];
		mak4_status_views_unhook();
		CHECK(!mak4_status_views_hooked());
		CHECK(!focuses(view));
	}
	return 0;
}
