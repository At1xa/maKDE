#import <AppKit/AppKit.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/status-model-layout.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static id retired;
static unsigned calls;

int
mak4_status_model_context(void *window)
{
	return window == (__bridge void *)retired;
}

@interface LayoutWindow : NSWindow
@end

@implementation LayoutWindow
- (id)_windowResizeConstraints
{
	calls++;
	return nil;
}
@end

static void
unsupported(id self, SEL selector)
{
	(void)self;
	(void)selector;
}

int
main(void)
{
	@autoreleasepool {
		LayoutWindow *window, *other;
		Method method;
		IMP original;
		SEL selector;

		[NSApplication sharedApplication];
		selector = NSSelectorFromString(
		    @"_changeWindowFrameFromConstraintsIfNecessary");
		method = class_getInstanceMethod(NSWindow.class, selector);
		CHECK(method);
		original = method_setImplementation(method, (IMP)unsupported);
		CHECK(!mak4_status_model_layout_hook());
		CHECK(method_getImplementation(method) == (IMP)unsupported);
		method_setImplementation(method, original);
		window = [[LayoutWindow alloc] initWithContentRect:
		    NSMakeRect(0, 0, 110, 48) styleMask:NSWindowStyleMaskBorderless
		    backing:NSBackingStoreBuffered defer:YES];
		other = [[LayoutWindow alloc] initWithContentRect:
		    NSMakeRect(0, 0, 110, 48) styleMask:NSWindowStyleMaskBorderless
		    backing:NSBackingStoreBuffered defer:YES];
		CHECK(window && other);
		CHECK(mak4_status_model_layout_hook());
		CHECK(mak4_status_model_layout_hook());
		retired = window;
		calls = 0;
		((void (*)(id, SEL))method_getImplementation(method))(
		    window, selector);
		CHECK(!calls);
		((void (*)(id, SEL))method_getImplementation(method))(
		    other, selector);
		CHECK(calls == 1);
		retired = nil;
		((void (*)(id, SEL))method_getImplementation(method))(
		    window, selector);
		CHECK(calls == 2);
		mak4_status_model_layout_unhook();
		CHECK(method_getImplementation(method) == original);
		CHECK(mak4_status_model_layout_hook());
		mak4_status_model_layout_unhook();
		CHECK(method_getImplementation(method) == original);
		mak4_status_model_layout_unhook();
	}
	puts("PASS: model layout admission, scoped gate, forwarding and rehook");
	return 0;
}
