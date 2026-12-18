#define TEST_APPKIT
#include "helpers.h"
#include <objc/runtime.h>

#include "../src/objc.h"
#include "../src/menubar/popup-hold.h"

@interface HoldBase : NSObject
@property(nonatomic) unsigned closes, shows;
- (void)close;
@end
@implementation HoldBase
- (void)close { self.closes++; }
@end

@interface HoldPopup : HoldBase
@property(nonatomic) unsigned displays;
- (void)_setVisible:(BOOL)visible;
@end
@implementation HoldPopup
- (void)_setVisible:(BOOL)visible { if (visible) self.shows++; }
- (void)displayIfNeeded { self.displays++; }
@end

@interface HoldWrong : HoldBase
- (void)_setVisible:(int)visible;
@end
@implementation HoldWrong
- (void)_setVisible:(int)visible { (void)visible; }
@end

static IMP predecessor;
static unsigned foreigncalls;
static void foreignclose(id object, SEL selector) { foreigncalls++; ((void (*)(id, SEL))predecessor)(object, selector); }

static unsigned displayed;
static void
did_show(id window)
{
	HoldPopup *popup = window;

	CHECK(popup.shows && popup.displays);
	displayed++;
}

static void
verify_replay(void)
{
	HoldPopup *old = [HoldPopup new], *next = [HoldPopup new];
	id pending;

	CHECK(mkd_popup_hold_begin(HoldPopup.class));
	[old close];
	pending = mkd_popup_hold_take();
	mkd_popup_hold_end(1);
	CHECK(!old.closes && !mkd_popup_hold_status().holding);
	CHECK(mkd_popup_on_show(HoldPopup.class, did_show));
	[next _setVisible:NO];
	CHECK(!displayed);
	[next _setVisible:YES];
	[next _setVisible:YES];
	CHECK(displayed == 1 && next.displays == 1 && !old.closes);
	mkd_popup_hold_release(pending);
	CHECK(old.closes == 1);
	CHECK(mkd_popup_on_show(HoldPopup.class, did_show));
	CHECK(mkd_popup_on_show(Nil, NULL));
	[next _setVisible:YES];
	CHECK(displayed == 1 && mkd_popup_hold_remove());
}

static void
verify(void)
{
	HoldPopup *old = [HoldPopup new], *next = [HoldPopup new];
	HoldBase *other = [HoldBase new];
	Method close = class_getInstanceMethod(HoldPopup.class, @selector(close)),
	    visible = class_getInstanceMethod(HoldPopup.class, @selector(_setVisible:));
	IMP nativeclose = method_getImplementation(close), nativevisible = method_getImplementation(visible);
	struct MkdPopupHold before;
	__weak HoldPopup *released;

	CHECK(!mkd_popup_hold_begin(HoldWrong.class) && !mkd_popup_hold_begin(Nil));
	before = mkd_popup_hold_status();
	CHECK(mkd_popup_hold_begin(HoldPopup.class) && mkd_popup_hold_begin(HoldPopup.class) &&
	    mkd_popup_hold_status().switches == before.switches + 1);
	[old close]; CHECK(!old.closes && mkd_popup_hold_status().count == 1);
	[other close]; CHECK(other.closes == 1);
	[old _setVisible:YES]; CHECK(!old.closes && old.shows == 1);
	[next _setVisible:NO]; CHECK(!old.closes);
	[next _setVisible:YES];
	CHECK(old.closes == 1 && next.shows == 1 && !mkd_popup_hold_status().holding &&
	    mkd_popup_hold_status().shown == before.shown + 1);
	CHECK(mkd_popup_hold_begin(HoldPopup.class));
	[old close]; mkd_popup_hold_end(1);
	CHECK(old.closes == 2 && mkd_popup_hold_status().early == before.early + 1);
	mkd_popup_hold_end(1);
	CHECK(old.closes == 2 && mkd_popup_hold_status().early == before.early + 1);
	CHECK(mkd_popup_hold_begin(HoldPopup.class));
	[old close];
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.2, false);
	CHECK(old.closes == 2 && mkd_popup_hold_status().holding);
	mkd_popup_hold_end(1);
	CHECK(old.closes == 3 && !mkd_popup_hold_status().holding && mkd_popup_hold_status().early == before.early + 2);
	CHECK(mkd_popup_hold_begin(HoldPopup.class));
	@autoreleasepool {
		HoldPopup *temporary = [HoldPopup new];
		released = temporary;
		[temporary close];
	}
	CHECK(released);
	CHECK(mkd_popup_hold_remove());
	CHECK(!released && !mkd_popup_hold_status().holding);
	CHECK(method_getImplementation(class_getInstanceMethod(HoldPopup.class, @selector(close))) == nativeclose &&
	    method_getImplementation(visible) == nativevisible);
	CHECK(mkd_popup_hold_begin(HoldPopup.class));
	close = class_getInstanceMethod(HoldPopup.class, @selector(close));
	predecessor = method_setImplementation(close, (IMP)foreignclose);
	CHECK(!mkd_popup_hold_remove() && method_getImplementation(close) == (IMP)foreignclose);
	[old close]; CHECK(old.closes == 4 && foreigncalls == 1 && mkd_popup_hold_begin(HoldPopup.class));
	[old close]; CHECK(old.closes == 4 && foreigncalls == 2);
	[next _setVisible:YES]; CHECK(old.closes == 5 && !mkd_popup_hold_remove());
	method_setImplementation(close, predecessor);
	CHECK(mkd_popup_hold_remove() && method_getImplementation(close) == nativeclose && mkd_popup_hold_remove());
}

int
main(void)
{
	@autoreleasepool { verify(); verify_replay(); }
	puts("PASS: popup close ordering, visibility, explicit release, inherited close, "
	    "retained-window cleanup, exact retirement and foreign wrapper rehook");
	return 0;
}
