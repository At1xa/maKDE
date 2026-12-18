#define TEST_APPKIT
#include "helpers.h"
#import <dlfcn.h>
#import <objc/message.h>
#include <objc/runtime.h>

#include "../src/menubar/popup-anchor.h"

@interface DynamicMenuDelegate : NSObject<NSMenuDelegate>
@end
@implementation DynamicMenuDelegate
- (void)menuWillOpen:(NSMenu *)menu {
	int i;
	for (i = 0; i < 6; i++)
		[menu addItemWithTitle:[NSString stringWithFormat:@"Dynamic %d", i] action:NULL keyEquivalent:@""];
}
@end

static NSMenu *
makeMenu(NSString *title, int count)
{
	NSMenu *m = [[NSMenu alloc] initWithTitle:title];
	int i;
	for (i = 0; i < count; i++)
		[m addItemWithTitle:[NSString stringWithFormat:@"Item %d", i + 1] action:NULL keyEquivalent:@""];
	return m;
}

static CGRect
visiblePopupFrame(void)
{
	for (NSWindow *w in NSApp.windows)
		if (w.isVisible && [NSStringFromClass(w.class) isEqualToString:@"NSPopupMenuWindow"])
			return w.frame;
	return CGRectZero;
}

static CGRect
presentAndCapture(NSMenu *m, CGFloat x, CGFloat edge, int top, void (^whileOpen)(NSMenu *))
{
	__block CGRect shown = CGRectZero;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(80 * NSEC_PER_MSEC)),
	    dispatch_get_main_queue(), ^{
		    if (whileOpen) {
			    whileOpen(m);
			    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(80 * NSEC_PER_MSEC)),
				dispatch_get_main_queue(), ^{
					shown = visiblePopupFrame();
					[m cancelTrackingWithoutAnimation];
				});
		    } else {
			    shown = visiblePopupFrame();
			    [m cancelTrackingWithoutAnimation];
		    }
	    });
	(void)mkd_popup_menu_present(m, x, edge, top);
	return shown;
}

static void
bottom_present(void)
{
	CGRect scr = NSScreen.mainScreen.frame, f;
	CGFloat e48 = CGRectGetMinY(scr) + 48, e60 = CGRectGetMinY(scr) + 60, x = CGRectGetMinX(scr) + 120;
	NSMenu *m1, *malt, *mdyn, *mtall, *mlive, *hm, *prev, *ctx;
	NSMenuItem *alt;
	DynamicMenuDelegate *del;
	void *h;
	void (*fn)(void);
	__block CGRect ctxFrame = CGRectZero;

	m1 = makeMenu(@"One", 1);
	f = presentAndCapture(m1, x, e48, 0, nil);
	CHECK(!CGRectIsEmpty(f) && fabs(NSMinY(f) - e48) < 0.5);
	f = presentAndCapture(m1, x, e60, 0, nil);
	CHECK(!CGRectIsEmpty(f) && fabs(NSMinY(f) - e60) < 0.5);

	malt = makeMenu(@"Alt", 2);
	alt = [malt addItemWithTitle:@"Alt Item" action:NULL keyEquivalent:@""];
	alt.alternate = YES;
	alt.keyEquivalentModifierMask = NSEventModifierFlagOption;
	[malt addItemWithTitle:@"Quit" action:NULL keyEquivalent:@"q"];
	alt = [malt addItemWithTitle:@"Quit and Keep Windows" action:NULL keyEquivalent:@"q"];
	alt.alternate = YES;
	alt.keyEquivalentModifierMask = NSEventModifierFlagOption | NSEventModifierFlagCommand;
	f = presentAndCapture(malt, x, e48, 0, nil);
	CHECK(!CGRectIsEmpty(f) && fabs(NSMinY(f) - e48) < 0.5);

	mdyn = makeMenu(@"Dyn", 1);
	del = [DynamicMenuDelegate new];
	mdyn.delegate = del;
	f = presentAndCapture(mdyn, x, e48, 0, nil);
	CHECK(!CGRectIsEmpty(f) && fabs(NSMinY(f) - e48) < 0.5);

	mtall = makeMenu(@"Tall", 45);
	f = presentAndCapture(mtall, x, e48, 0, nil);
	CHECK(!CGRectIsEmpty(f) && NSMinY(f) >= e48 - 0.5 && NSMaxY(f) <= CGRectGetMaxY(scr) + 0.5);

	mlive = makeMenu(@"Live", 2);
	f = presentAndCapture(mlive, x, e48, 0, ^(NSMenu *open) {
		[open addItemWithTitle:@"Added 1" action:NULL keyEquivalent:@""];
		[open addItemWithTitle:@"Added 2" action:NULL keyEquivalent:@""];
		[open addItemWithTitle:@"Added 3" action:NULL keyEquivalent:@""];
	});
	CHECK(!CGRectIsEmpty(f) && fabs(NSMinY(f) - e48) < 0.5 && f.size.height > 80);

	h = dlopen("/System/Library/PrivateFrameworks/Shortcut.framework/Shortcut", RTLD_LAZY);
	fn = h ? (void (*)(void))dlsym(h, "SCTInitShortcut") : NULL;
	if (fn) {
		fn();
		hm = makeMenu(@"Help", 2);
		[NSApp setHelpMenu:hm];
		[NSNotificationCenter.defaultCenter postNotificationName:NSMenuDidBeginTrackingNotification object:hm];
		prev = [hm respondsToSelector:sel_registerName("_previousMenu")] ?
		    ((id (*)(id, SEL))objc_msgSend)(hm, sel_registerName("_previousMenu")) : nil;
		if (prev && prev != hm) {
			mkd_popup_menu_prepare(hm);
			f = presentAndCapture(prev, x + 80, e48, 0, nil);
			CHECK(!CGRectIsEmpty(f) && fabs(NSMinY(f) - e48) < 0.5);
		}
		[NSNotificationCenter.defaultCenter postNotificationName:NSMenuDidEndTrackingNotification object:hm];
		[NSApp setHelpMenu:nil];
	}

	ctx = makeMenu(@"Context", 2);
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(80 * NSEC_PER_MSEC)),
	    dispatch_get_main_queue(), ^{
		    ctxFrame = visiblePopupFrame();
		    [ctx cancelTrackingWithoutAnimation];
	    });
	[ctx popUpMenuPositioningItem:nil atLocation:NSMakePoint(x + 120, CGRectGetMinY(scr) + 500) inView:nil];
	CHECK(!CGRectIsEmpty(ctxFrame) && NSMinY(ctxFrame) > CGRectGetMinY(scr) + 300);
}

int
main(void)
{
	@autoreleasepool {
		test_app_init(0);
		bottom_present();
	}
	CHECK(mkd_popup_anchor_clear() && mkd_popup_anchor_clear());
	puts("PASS: bottom popup presentation and anchor hook cleanup");
	return 0;
}
