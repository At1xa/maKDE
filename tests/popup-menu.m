#define TEST_APPKIT
#include "helpers.h"
#import <dlfcn.h>
#import <objc/message.h>
#include <objc/runtime.h>

#include "../src/objc.h"
#include "../src/menubar/popup-anchor.h"
#include "../src/menubar/popup-menu.h"
#include "../src/menubar/popup-place.h"

static unsigned actions;
static __weak id sender;

@interface PopupTarget : NSObject
- (void)invoke:(id)item;
@end

@interface PopupDelegate : NSObject<NSMenuDelegate>
@property(nonatomic, weak) NSMenu *expected;
@property(nonatomic) BOOL fail;
@property(nonatomic) unsigned updates, opens, closes;
@property(nonatomic, weak) NSMenuItem *highlighted;
@property(nonatomic, copy) void (^onupdate)(void);
@end
@implementation PopupDelegate
- (void)menuNeedsUpdate:(NSMenu *)menu {
	CHECK(menu == self.expected);
	self.updates++;
	if (self.onupdate) self.onupdate();
	if (self.fail) [NSException raise:@"PopupFixture" format:@"source callback failed"];
}
- (void)menuWillOpen:(NSMenu *)menu { CHECK(menu == self.expected); self.opens++; }
- (void)menuDidClose:(NSMenu *)menu { CHECK(menu == self.expected); self.closes++; }
- (void)menu:(NSMenu *)menu willHighlightItem:(NSMenuItem *)item { CHECK(menu == self.expected); self.highlighted = item; }
- (BOOL)menuHasKeyEquivalent:(NSMenu *)menu forEvent:(NSEvent *)event target:(id *)target action:(SEL *)action {
	(void)event; CHECK(menu == self.expected);
	*target = self; *action = @selector(description);
	return YES;
}
- (NSRect)confinementRectForMenu:(NSMenu *)menu onScreen:(NSScreen *)screen {
	(void)screen; CHECK(menu == self.expected);
	return NSMakeRect(10, 20, 300, 400);
}
@end
@implementation PopupTarget
- (void)invoke:(id)item { actions++; sender = item; }
@end

@interface NextMenuMock : NSMenu
@property(nonatomic, strong) NSMenu *nextMenu;
@property(nonatomic) NSSize forcedSize;
@end
@implementation NextMenuMock
- (NSMenu *)_nextMenu { return self.nextMenu; }
- (NSSize)size { return self.forcedSize; }
@end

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
	(void)mak4_popup_menu_present(m, x, edge, top);
	return shown;
}

static void
mapping(void)
{
	NSMenu *source, *shown, *copy, *child;
	NSMenuItem *item, *parent, *stale;
	NSObject *popup;
	PopupTarget *target;
	__block unsigned willsend = 0, didsend = 0;
	id will, did;

	target = [PopupTarget new];
	source = [NSMenu new];
	source.autoenablesItems = NO;
	item = [source addItemWithTitle:@"First" action:@selector(invoke:) keyEquivalent:@"f"];
	item.target = target;
	parent = [source addItemWithTitle:@"Child" action:NULL keyEquivalent:@""];
	child = [NSMenu new];
	[child addItemWithTitle:@"Nested" action:NULL keyEquivalent:@""];
	parent.submenu = child;
	popup = mak4_popup_menu_create(source, [source copy]);
	CHECK(popup);
	shown = mak4_popup_menu_display(popup);
	CHECK(shown && shown != source && shown.numberOfItems == 2);
	CHECK(mak4_popup_menu_owns(popup, source) && mak4_popup_menu_owns(popup, child) &&
	    !mak4_popup_menu_owns(popup, [NSMenu new]));
	CHECK([shown itemAtIndex:1].submenu != child);
	will = [NSNotificationCenter.defaultCenter addObserverForName:NSMenuWillSendActionNotification
	    object:source queue:nil usingBlock:^(NSNotification *n) { (void)n; willsend++; }];
	did = [NSNotificationCenter.defaultCenter addObserverForName:NSMenuDidSendActionNotification
	    object:source queue:nil usingBlock:^(NSNotification *n) { (void)n; didsend++; }];
	[shown performActionForItemAtIndex:0];
	CHECK(actions == 1 && sender == item && willsend == 1 && didsend == 1);
	item.enabled = NO; [shown performActionForItemAtIndex:0]; CHECK(actions == 1);
	item.enabled = YES; item.hidden = YES; [shown performActionForItemAtIndex:0]; CHECK(actions == 1);
	item.hidden = NO;
	item.title = @"Renamed"; item.toolTip = @"Hint"; item.tag = 42; item.indentationLevel = 2;
	[shown update];
	CHECK([[shown itemAtIndex:0].title isEqual:@"Renamed"] &&
	    [[shown itemAtIndex:0].toolTip isEqual:@"Hint"] &&
	    [shown itemAtIndex:0].tag == 42 && [shown itemAtIndex:0].indentationLevel == 2);
	stale = [shown itemAtIndex:0];
	[source removeItem:item];
	CHECK(shown.numberOfItems == 1);
	[NSApp sendAction:stale.action to:stale.target from:stale];
	CHECK(actions == 1);
	copy = [shown copy];
	CHECK(copy && copy.numberOfItems == shown.numberOfItems && !mak4_popup_menu_clear());
	{
		CGPoint botPt = mak4_popup_menu_location(shown, 20, 48, 0);
		CGFloat expected = 48 + shown.size.height - mak4_popup_menu_top_padding(shown);
		CHECK(fabs(botPt.x - 20) < 1e-6 && fabs(botPt.y - expected) < 1e-6);
	}
	{
		NextMenuMock *head = [NextMenuMock new], *tail = [NextMenuMock new];
		CGRect scr = NSScreen.mainScreen.frame;
		CGFloat pad, exp;
		CGPoint pt;

		[head addItemWithTitle:@"Search" action:NULL keyEquivalent:@""];
		head.forcedSize = NSMakeSize(220, 34);
		tail.forcedSize = NSMakeSize(220, 120);
		head.nextMenu = tail;
		pad = mak4_popup_menu_top_padding(head);
		pt = mak4_popup_menu_location(head, CGRectGetMinX(scr) + 20, CGRectGetMinY(scr) + 48, 0);
		exp = CGRectGetMinY(scr) + 48 + 34 - pad;
		CHECK(fabs(pt.y - exp) < 1e-6);

		head.forcedSize = NSMakeSize(220, CGRectGetHeight(scr) + 200);
		head.nextMenu = nil;
		pt = mak4_popup_menu_location(head, CGRectGetMinX(scr) + 20, CGRectGetMinY(scr) + 48, 0);
		CHECK(fabs(pt.y - (CGRectGetMaxY(scr) - pad)) < 1e-6);
	}
	{
		CGRect scr = CGRectMake(0, 0, 1440, 900);
		CGRect bslot = CGRectMake(1200, 8, 32, 32);
		struct PopupMargin m = {20, 20, 75.5, 20};
		CGPoint pt = popup_place(bslot, 44, scr, CGSizeMake(360, 400), m, 8);
		CHECK(fabs(pt.y - (44 + 400 - 75.5)) < 1e-6);
		pt = popup_place(bslot, 44, scr, CGSizeMake(360, 1200), m, 8);
		CHECK(fabs(pt.y - (900 - 8 + 20)) < 1e-6);
	}
	[NSNotificationCenter.defaultCenter removeObserver:will];
	[NSNotificationCenter.defaultCenter removeObserver:did];
}

static void
cleanup(void)
{
	NSMenu *source = [NSMenu new], *shown;
	__weak NSObject *released;

	[source addItemWithTitle:@"Kept" action:NULL keyEquivalent:@""];
	@autoreleasepool {
		NSObject *popup = mak4_popup_menu_create(source, [source copy]);
		CHECK(popup);
		released = popup;
		shown = mak4_popup_menu_display(popup);
	}
	CHECK(!released && !shown.delegate);
	[source addItemWithTitle:@"Later" action:NULL keyEquivalent:@""];
	CHECK(shown.numberOfItems == 1);
	[shown performActionForItemAtIndex:0];
}

static void
forwarding(void)
{
	NSMenu *source = [NSMenu new], *shown;
	NSObject *popup;
	PopupDelegate *target = [PopupDelegate new];
	id<NSMenuDelegate> delegate;
	id keytarget;
	NSEvent *event;
	SEL action;
	int caught = 0;

	source.autoenablesItems = NO;
	[source addItemWithTitle:@"Kept" action:NULL keyEquivalent:@""];
	target.expected = source;
	source.delegate = target;
	popup = mak4_popup_menu_create(source, [source copy]);
	shown = mak4_popup_menu_display(popup);
	delegate = shown.delegate;
	CHECK(![delegate respondsToSelector:@selector(numberOfItemsInMenu:)]);
	[delegate menuWillOpen:shown];
	[delegate menuDidClose:shown];
	[delegate menu:shown willHighlightItem:[shown itemAtIndex:0]];
	CHECK(target.opens == 1 && target.closes == 1 && target.highlighted == [source itemAtIndex:0]);
	event = [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0
	    timestamp:1 windowNumber:0 context:nil characters:@"k"
	    charactersIgnoringModifiers:@"k" isARepeat:NO keyCode:40];
	CHECK([delegate menuHasKeyEquivalent:shown forEvent:event target:&keytarget action:&action]);
	CHECK(keytarget == target && action == @selector(description));
	CHECK(NSEqualRects([delegate confinementRectForMenu:shown onScreen:nil], NSMakeRect(10, 20, 300, 400)));
	target.fail = YES;
	@try { [delegate menuNeedsUpdate:shown]; }
	@catch (NSException *exception) { caught = [exception.name isEqual:@"PopupFixture"]; }
	CHECK(caught);
	target.fail = NO;
	[source addItemWithTitle:@"Recovered" action:NULL keyEquivalent:@""];
	CHECK(shown.numberOfItems == 2);
	[delegate menuNeedsUpdate:shown];
	CHECK(target.updates >= 2);
}

static void
reentrant(void)
{
	NSMenu *source = [NSMenu new], *shown;
	PopupDelegate *target = [PopupDelegate new];
	__block NSObject *kept;
	__weak NSObject *released;
	__unsafe_unretained id<NSMenuDelegate> proxy;

	[source addItemWithTitle:@"Kept" action:NULL keyEquivalent:@""];
	target.expected = source;
	source.delegate = target;
	@autoreleasepool {
		kept = mak4_popup_menu_create(source, [source copy]);
		released = kept;
		proxy = (id<NSMenuDelegate>)kept;
		shown = mak4_popup_menu_display(kept);
	}
	target.onupdate = ^{ kept = nil; CHECK(released); };
	[proxy menuNeedsUpdate:shown];
	CHECK(!released && !shown.delegate);
	target.onupdate = nil;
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
			mak4_popup_menu_prepare(hm);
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
		mapping();
		forwarding();
		reentrant();
		cleanup();
		bottom_present();
	}
	CHECK(mak4_popup_menu_clear() && mak4_popup_menu_clear());
	@autoreleasepool {
		NSMenu *source = [NSMenu new];
		CHECK(mak4_popup_menu_create(source, [source copy]));
	}
	CHECK(mak4_popup_menu_clear());
	puts("PASS: original action identity, notifications, live attributes, "
	    "submenus, stale items, menu copying and complete observer cleanup");
	return 0;
}
