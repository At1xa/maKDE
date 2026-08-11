#import <AppKit/AppKit.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/status-contract.h"
#include "../src/menubar/status-lifecycle.h"

@interface NSStatusItem (LifecycleFixture)
- (NSScreen *)screen;
- (NSRect)_approximatedWindowFrame;
- (instancetype)_initWithStatusBar:(NSStatusBar *)bar
                            length:(double)length
                          priority:(NSInteger)priority
                 systemInsertOrder:(NSInteger)order;
@end

@interface LifecycleSubclass : NSStatusItem
@end
@implementation LifecycleSubclass
@end

@interface LifecycleOwnedView : NSView
@end
@implementation LifecycleOwnedView
- (BOOL)mak4WindowlessTrayView
{
	return YES;
}
@end

@interface LifecycleWindowSubclass : NSStatusItem
@property BOOL initializedWithWindow;
@end
@implementation LifecycleWindowSubclass
- (instancetype)_initWithStatusBar:(NSStatusBar *)bar
                            length:(double)length
                          priority:(NSInteger)priority
                 systemInsertOrder:(NSInteger)order
{
	Ivar window;

	self = [super _initWithStatusBar:bar length:length priority:priority
	    systemInsertOrder:order];
	window = class_getInstanceVariable(NSStatusItem.class, "_fWindow");
	if (self)
		_initializedWithWindow = object_getIvar(self, window) != nil;
	return self;
}
@end

#define CHECK(x) check(!!(x), __LINE__, #x)

static void
check(int value, int line, const char *expression)
{
	if (value)
		return;
	fprintf(stderr, "%s:%d: %s\n", __FILE__, line, expression);
	exit(1);
}

static unsigned changes;
static IMP allocation;
static int failallocation;
static IMP attachment;
static unsigned attachments;
static int failattachment;
static id allocate(id self, SEL selector, NSZone *zone)
    __attribute__((ns_returns_retained));

static void
changed(void)
{
	++changes;
}

static id
allocate(id self, SEL selector, NSZone *zone)
{
	typedef id (*Alloc)(id, SEL, NSZone *)
	    __attribute__((ns_returns_retained));

	if (failallocation)
		return nil;
	return ((Alloc)allocation)(self, selector, zone);
}

static void
attach(id self, SEL selector, id view)
{
	((void (*)(id, SEL, id))attachment)(self, selector, view);
	if (view && failattachment && ++attachments == 2)
		@throw [NSException exceptionWithName:@"FixtureAttachment"
		    reason:@"Second attachment failed" userInfo:nil];
}

int
main(void)
{
	@autoreleasepool {
		NSStatusItem *existing, *item, *custom, *next, *owned;
		NSStatusBarButton *button, *nextbutton;
		NSView *view;
		NSView *ownedview;
		NSLayoutConstraint *fixed;
		__weak NSWindow *ownedwindow;
		NSWindow *original;
		NSSet *windows;
		NSMenu *menu;
		NSDictionary *record;
		NSString *key;
		Method method, attachmethod;
		Ivar window, cgs;
		uint64_t identity;

		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:
		           NSApplicationActivationPolicyProhibited];
		window =
		    class_getInstanceVariable(NSStatusItem.class, "_fWindow");
		cgs =
		    class_getInstanceVariable(NSStatusItem.class, "_cgsItem");
		existing =
		    [NSStatusBar.systemStatusBar statusItemWithLength:30];
		original = object_getIvar(existing, window);
		CHECK(original);
		@autoreleasepool {
			owned = [[LifecycleWindowSubclass alloc]
			    _initWithStatusBar:NSStatusBar.systemStatusBar
			    length:22 priority:1000 systemInsertOrder:0];
			ownedview = [[LifecycleOwnedView alloc]
			    initWithFrame:NSMakeRect(0, 0, 22, 22)];
			((void (*)(id, SEL, id))objc_msgSend)(owned,
			    sel_registerName("setView:"), ownedview);
			ownedwindow = ownedview.window;
			CHECK(ownedwindow);
			fixed = [ownedview.heightAnchor
			    constraintEqualToConstant:22];
			fixed.active = YES;
		}
		CHECK(mak4_status_lifecycle_hook(changed, 1));
		@autoreleasepool {
			CHECK(mak4_status_lifecycle_retire(owned));
		}
		CHECK(!ownedwindow && !ownedview.window);
		CHECK(!object_getIvar(owned, window) && !fixed.active);
		CHECK(mak4_status_lifecycle_state(owned)[@"root"] ==
		    ownedview);
		CHECK(mak4_status_lifecycle_unhook());
		CHECK(ownedview.window && fixed.active);
		CHECK(object_getIvar(owned, window) == ownedview.window);
		[NSStatusBar.systemStatusBar removeStatusItem:owned];
		CHECK(mak4_status_lifecycle_hook(changed, 1));
		CHECK([existing screen] == original.screen);
		@autoreleasepool {
			NSStatusItem *subclass = [[LifecycleSubclass alloc]
			    _initWithStatusBar:NSStatusBar.systemStatusBar
			                length:22
			              priority:1000
			     systemInsertOrder:0];
			CHECK(!object_getIvar(subclass, window));
			CHECK(mak4_status_lifecycle_state(subclass));
			[NSStatusBar.systemStatusBar
			    removeStatusItem:subclass];
		}
		@autoreleasepool {
			LifecycleWindowSubclass *subclass =
			    [[LifecycleWindowSubclass alloc]
			        _initWithStatusBar:NSStatusBar.systemStatusBar
			                    length:22 priority:1000
			           systemInsertOrder:0];

			CHECK(subclass.initializedWithWindow);
			CHECK(object_getIvar(subclass, window));
			CHECK(!mak4_status_lifecycle_state(subclass));
			[NSStatusBar.systemStatusBar
			    removeStatusItem:subclass];
		}
		windows = [NSSet setWithArray:NSApp.windows];
		item = [NSStatusBar.systemStatusBar statusItemWithLength:48];
		CHECK(item && !object_getIvar(item, window) &&
		      !object_getIvar(item, cgs));
		button = item.button;
		button.title = @"Windowless";
		record = mak4_status_lifecycle_state(item);
		CHECK(record && [record[@"root"] frame].size.width == 48);
		identity = [record[@"identity"] unsignedLongLongValue];
		CHECK(identity > UINT32_MAX && !button.window);
		CHECK([item screen] == nil);
		CHECK(NSEqualRects([item _approximatedWindowFrame],
		    NSZeroRect));
		mak4_status_lifecycle_place(item,
		    NSMakeRect(800, 600, 48, 48));
		CHECK(NSEqualRects([item _approximatedWindowFrame],
		    NSMakeRect(800, 600, 48, 48)));
		mak4_status_lifecycle_place(item, NSZeroRect);
		mak4_status_lifecycle_place(item, NSMakeRect(NAN, 0, 1, 1));
		CHECK(NSEqualRects([item _approximatedWindowFrame],
		    NSMakeRect(800, 600, 48, 48)));
		for (NSScreen *screen in NSScreen.screens) {
			mak4_status_lifecycle_place(item,
			    NSMakeRect(NSMidX(screen.frame) - 24,
			    NSMidY(screen.frame) - 24, 48, 48));
			CHECK([item screen] == screen);
		}
		CHECK(item.button == button);
		CHECK(object_getIvar(existing, window) == original);
		item.length = 90;
		CHECK([record[@"root"] frame].size.width == 90);
		item.length = NSVariableStatusItemLength;
		button.title = @"Longer variable status item";
		CHECK([record[@"root"] frame].size.width > 90);
		item.visible = NO;
		CHECK(!item.visible);
		item.visible = YES;
		CHECK(item.visible && changes > 0);
		/* The saved position, read through the admitted contract. */
		key = [@"NSStatusItem Preferred Position "
		    stringByAppendingString:item.autosaveName];
		[NSUserDefaults.standardUserDefaults removeObjectForKey:key];
		CHECK(isinf(mak4_status_preferred_position(
		    (__bridge void *)item)));
		[NSUserDefaults.standardUserDefaults setFloat:123 forKey:key];
		CHECK(mak4_status_preferred_position((__bridge void *)item) ==
		    123);
		[NSUserDefaults.standardUserDefaults removeObjectForKey:key];
		CHECK(isinf(mak4_status_preferred_position(
		    (__bridge void *)item)));
		CHECK(isinf(mak4_status_preferred_position(NULL)));
		menu = [NSMenu new];
		[menu addItemWithTitle:@"Fixture"
		                action:nil
		         keyEquivalent:@""];
		item.menu = menu;
		custom = [NSStatusBar.systemStatusBar statusItemWithLength:24];
		view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 24, 22)];
		((void (*)(id, SEL, id))objc_msgSend)(
		    custom, sel_registerName("setView:"), view);
		CHECK(mak4_status_lifecycle_state(custom)[@"root"] == view);
		CHECK(!custom.button && !view.window);
		[NSStatusBar.systemStatusBar removeStatusItem:custom];
		CHECK(mak4_status_lifecycle_items().count == 1);
		CHECK([[NSSet setWithArray:NSApp.windows] isEqual:windows]);
		method =
		    class_getClassMethod(objc_getClass("NSStatusBarWindow"),
		                         @selector(allocWithZone:));
		allocation = method_setImplementation(method, (IMP)allocate);
		failallocation = 1;
		CHECK(!mak4_status_lifecycle_unhook());
		CHECK(mak4_status_lifecycle_state(item) == record);
		CHECK(!object_getIvar(item, window) && item.button == button);
		failallocation = 0;
		next = [NSStatusBar.systemStatusBar statusItemWithLength:30];
		nextbutton = next.button;
		nextbutton.title = @"Second item";
		CHECK(mak4_status_lifecycle_state(next));
		attachmethod = class_getInstanceMethod(
		    objc_getClass("NSStatusBarWindow"),
		    sel_registerName("setStatusBarView:"));
		attachment =
		    method_setImplementation(attachmethod, (IMP)attach);
		failattachment = 1;
		@autoreleasepool {
			CHECK(!mak4_status_lifecycle_unhook());
		}
		CHECK(attachments == 2);
		CHECK(!object_getIvar(item, window) &&
		    !object_getIvar(next, window));
		CHECK(!object_getIvar(item, cgs) &&
		    !object_getIvar(next, cgs));
		CHECK(button.superview == record[@"root"]);
		CHECK(nextbutton.superview ==
		    mak4_status_lifecycle_state(next)[@"root"]);
		CHECK(button.translatesAutoresizingMaskIntoConstraints &&
		    nextbutton.translatesAutoresizingMaskIntoConstraints);
		CHECK([[NSSet setWithArray:NSApp.windows] isEqual:windows]);
		next.length = 60;
		CHECK(NSWidth(nextbutton.frame) == 60);
		failattachment = 0;
		method_setImplementation(attachmethod, attachment);
		CHECK(mak4_status_lifecycle_unhook());
		CHECK(object_getIvar(item, window) && button.window &&
		      item.button == button);
		CHECK([item screen] == button.window.screen);
		CHECK(object_getIvar(item, cgs) && item.menu == menu &&
		      item.visible);
		CHECK(!object_getIvar(custom, window));
		CHECK(next.button == nextbutton && nextbutton.window);
		[NSStatusBar.systemStatusBar removeStatusItem:next];
		CHECK(mak4_status_lifecycle_hook(changed, 1));
		CHECK(method_getImplementation(method) == (IMP)allocate);
		next = [NSStatusBar.systemStatusBar statusItemWithLength:22];
		CHECK(!object_getIvar(next, window));
		CHECK([mak4_status_lifecycle_state(next)[@"identity"]
		          unsignedLongLongValue] > identity);
		[NSStatusBar.systemStatusBar removeStatusItem:next];
		CHECK(mak4_status_lifecycle_unhook());
		method_setImplementation(method, allocation);
		CHECK(mak4_status_lifecycle_unhook());
		[NSStatusBar.systemStatusBar removeStatusItem:item];
		[NSStatusBar.systemStatusBar removeStatusItem:existing];
		puts(
		    "PASS: windowless creation, content/length/visibility, "
		    "removal, failed restoration recovery and chained rehook");
	}
	return 0;
}
