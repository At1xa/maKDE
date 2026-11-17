#import <AppKit/AppKit.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/objc.h"
#include "../src/menubar/popup-hold.h"

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		exit(1); \
	} \
} while (0)

@interface HoldBase : NSObject
@property(nonatomic) unsigned closes, shows;
- (void)close;
@end
@implementation HoldBase
- (void)close { self.closes++; }
@end
@interface HoldPopup : HoldBase
- (void)_setVisible:(BOOL)visible;
@end
@implementation HoldPopup
- (void)_setVisible:(BOOL)visible { if (visible) self.shows++; }
@end
@interface HoldWrong : HoldBase
- (void)_setVisible:(int)visible;
@end
@implementation HoldWrong
- (void)_setVisible:(int)visible { (void)visible; }
@end

static IMP predecessor;
static unsigned foreigncalls;
static void
foreignclose(id object, SEL selector)
{
	foreigncalls++;
	((void (*)(id, SEL))predecessor)(object, selector);
}

static void
verify(void)
{
	HoldPopup *old, *next;
	HoldBase *other;
	Method close, visible;
	IMP nativeclose, nativevisible;
	struct Mak4PopupHold before;
	__weak HoldPopup *released;

	old = [HoldPopup new];
	next = [HoldPopup new];
	other = [HoldBase new];
	close = class_getInstanceMethod(HoldPopup.class, @selector(close));
	visible = class_getInstanceMethod(HoldPopup.class,
	    @selector(_setVisible:));
	nativeclose = method_getImplementation(close);
	nativevisible = method_getImplementation(visible);
	CHECK(!mak4_popup_hold_begin(HoldWrong.class));
	CHECK(!mak4_popup_hold_begin(Nil));
	before = mak4_popup_hold_status();
	CHECK(mak4_popup_hold_begin(HoldPopup.class));
	CHECK(mak4_popup_hold_begin(HoldPopup.class));
	CHECK(mak4_popup_hold_status().switches == before.switches + 1);
	[old close];
	CHECK(!old.closes && mak4_popup_hold_status().count == 1);
	[other close];
	CHECK(other.closes == 1);
	[old _setVisible:YES];
	CHECK(!old.closes && old.shows == 1);
	[next _setVisible:NO];
	CHECK(!old.closes);
	[next _setVisible:YES];
	CHECK(old.closes == 1 && next.shows == 1);
	CHECK(!mak4_popup_hold_status().holding);
	CHECK(mak4_popup_hold_status().shown == before.shown + 1);
	CHECK(mak4_popup_hold_begin(HoldPopup.class));
	[old close];
	mak4_popup_hold_end(1);
	CHECK(old.closes == 2 && mak4_popup_hold_status().early == before.early + 1);
	mak4_popup_hold_end(1);
	CHECK(old.closes == 2 && mak4_popup_hold_status().early == before.early + 1);
	CHECK(mak4_popup_hold_begin(HoldPopup.class));
	[old close];
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.2, false);
	CHECK(old.closes == 2 && mak4_popup_hold_status().holding);
	mak4_popup_hold_end(1);
	CHECK(old.closes == 3 && !mak4_popup_hold_status().holding);
	CHECK(mak4_popup_hold_status().early == before.early + 2);
	CHECK(mak4_popup_hold_begin(HoldPopup.class));
	@autoreleasepool {
		HoldPopup *temporary = [HoldPopup new];

		released = temporary;
		[temporary close];
	}
	CHECK(released);
	CHECK(mak4_popup_hold_remove());
	CHECK(!released && !mak4_popup_hold_status().holding);
	CHECK(method_getImplementation(class_getInstanceMethod(HoldPopup.class,
	    @selector(close))) == nativeclose);
	CHECK(method_getImplementation(visible) == nativevisible);
	CHECK(mak4_popup_hold_begin(HoldPopup.class));
	close = class_getInstanceMethod(HoldPopup.class, @selector(close));
	predecessor = method_setImplementation(close, (IMP)foreignclose);
	CHECK(!mak4_popup_hold_remove());
	CHECK(method_getImplementation(close) == (IMP)foreignclose);
	[old close];
	CHECK(old.closes == 4 && foreigncalls == 1);
	CHECK(mak4_popup_hold_begin(HoldPopup.class));
	[old close];
	CHECK(old.closes == 4 && foreigncalls == 2);
	[next _setVisible:YES];
	CHECK(old.closes == 5);
	CHECK(!mak4_popup_hold_remove());
	method_setImplementation(close, predecessor);
	CHECK(mak4_popup_hold_remove());
	CHECK(method_getImplementation(close) == nativeclose);
	CHECK(mak4_popup_hold_remove());
}

int
main(void)
{
	@autoreleasepool {
		verify();
	}
	puts("PASS: popup close ordering, visibility, explicit release, inherited close, "
	    "retained-window cleanup, exact retirement and foreign wrapper rehook");
	return 0;
}
