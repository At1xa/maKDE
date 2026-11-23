#define TEST_APPKIT
#include "helpers.h"
#include <objc/message.h>
#include <objc/runtime.h>

#include "../src/objc.h"
#include "../src/menubar/icon-owner.h"
#include "../src/menubar/status-contract.h"
#include "../src/menubar/status-lifecycle.h"
#include "../src/menubar/status-model.h"

#define require REQUIRE

@interface WindowlessOwnerView : NSView
@end
@implementation WindowlessOwnerView
- (BOOL)mak4WindowlessTrayView { return YES; }
- (void)viewDidMoveToWindow { [super viewDidMoveToWindow]; }
@end

static unsigned notifications;
static void changed(void) { ++notifications; }
static id emptywindow(id self, SEL selector) { (void)self; (void)selector; return nil; }

int
main(void)
{
	@autoreleasepool {
		__weak NSStatusItem *weak = nil;
		Method getter;
		IMP native;

		test_app_init(0);
		require(!mak4_status_view_requires_window((__bridge void *)[WindowlessOwnerView new]),
		    "explicit windowless view keeps its windowless contract despite window-change callbacks");
		require(mak4_status_contract(), "admitted AppKit contract");
		getter = class_getInstanceMethod(NSStatusItem.class, sel_registerName("_window"));
		native = method_setImplementation(getter, (IMP)emptywindow);
		require(!mak4_status_contract(), "altered getter is rejected");
		method_setImplementation(getter, native);
		require(mak4_status_contract(), "original getter is admitted again");
		getter = class_getInstanceMethod(NSStatusBar.class, sel_registerName("_statusItems"));
		native = method_setImplementation(getter, (IMP)emptywindow);
		require(!mak4_icon_owner_applied(0, nil, "mak4.absent.fixture"),
		    "unavailable inventory cannot pass as an absent item");
		method_setImplementation(getter, native);
		mak4_icon_owner_watch(changed); mak4_icon_owner_watch(changed);
		[NSNotificationCenter.defaultCenter postNotificationName:@"org.mak4.status-items.changed" object:nil];
		require(notifications == 1, "watching twice keeps one observer");
		mak4_icon_owner_watch(NULL);
		[NSNotificationCenter.defaultCenter postNotificationName:@"org.mak4.status-items.changed" object:nil];
		require(notifications == 1, "stopped observer is inert");
		require(mak4_status_lifecycle_hook(NULL, 1), "lifecycle hook");
		@autoreleasepool {
			const char *name = "mak4.owner.fixture";
			NSStatusItem *item = [NSStatusBar.systemStatusBar statusItemWithLength:22];
			NSView *overlay;

			weak = item; item.autosaveName = @(name);
			require(!mak4_icon_owner_applied(0, nil, name), "present native item without a replacement cannot pass");
			require(mak4_icon_owner_applied(0, nil, "mak4.absent.fixture"), "absent item can wait for publication");
			overlay = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 22, 22)];
			test_status_set_view(item, overlay);
			[overlay removeFromSuperview];
			require(overlay.window == nil, "detached overlay fixture");
			require(mak4_icon_owner_find(name) == item, "item is found in the native inventory");
			mak4_icon_owner_set(0, item);
			require(mak4_icon_owner_get(0) == item, "weak owner lookup preserves item identity");
			require(!mak4_icon_owner_attached(0, overlay), "unmarked detached view is rejected");
			require(!mak4_icon_owner_applied(0, overlay, name), "detached replacement does not pass apply verification");
			objc_setAssociatedObject(overlay, sel_registerName("mak4WindowlessTray"), @YES, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
			require(mak4_icon_owner_attached(0, overlay), "windowless replacement remains attached to its item");
			require(mak4_icon_owner_applied(0, overlay, name), "windowless replacement passes ownership verification");
			require(mak4_icon_owner_scale(0) > 0, "windowless scale comes from the screen");
			[NSStatusBar.systemStatusBar removeStatusItem:item];
		}
		test_pump_runloop_until(^BOOL { return !weak; }, 1);
		require(!weak && !mak4_icon_owner_get(0), "owner lookup does not retain removed items or their windows");
		require(mak4_status_lifecycle_unhook(), "lifecycle restoration");
		puts("PASS: admitted item inventory, windowless ownership and weak owner lifetime");
	}
	return 0;
}
