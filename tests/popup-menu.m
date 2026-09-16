#import <AppKit/AppKit.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/objc.h"
#include "../src/menubar/popup-menu.h"

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		exit(1); \
	} \
} while (0)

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
	if (self.onupdate)
		self.onupdate();
	if (self.fail)
		[NSException raise:@"PopupFixture" format:@"source callback failed"];
}
- (void)menuWillOpen:(NSMenu *)menu {
	CHECK(menu == self.expected);
	self.opens++;
}
- (void)menuDidClose:(NSMenu *)menu {
	CHECK(menu == self.expected);
	self.closes++;
}
- (void)menu:(NSMenu *)menu willHighlightItem:(NSMenuItem *)item {
	CHECK(menu == self.expected);
	self.highlighted = item;
}
- (BOOL)menuHasKeyEquivalent:(NSMenu *)menu forEvent:(NSEvent *)event
    target:(id *)target action:(SEL *)action {
	(void)event;
	CHECK(menu == self.expected);
	*target = self;
	*action = @selector(description);
	return YES;
}
- (NSRect)confinementRectForMenu:(NSMenu *)menu onScreen:(NSScreen *)screen {
	(void)screen;
	CHECK(menu == self.expected);
	return NSMakeRect(10, 20, 300, 400);
}
@end
@implementation PopupTarget
- (void)invoke:(id)item {
	actions++;
	sender = item;
}
@end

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
	item = [source addItemWithTitle:@"First" action:@selector(invoke:)
	    keyEquivalent:@"f"];
	item.target = target;
	parent = [source addItemWithTitle:@"Child" action:NULL keyEquivalent:@""];
	child = [NSMenu new];
	[child addItemWithTitle:@"Nested" action:NULL keyEquivalent:@""];
	parent.submenu = child;
	popup = mak4_popup_menu_create(source, [source copy]);
	CHECK(popup);
	shown = mak4_popup_menu_display(popup);
	CHECK(shown && shown != source && shown.numberOfItems == 2);
	CHECK(mak4_popup_menu_owns(popup, source));
	CHECK(mak4_popup_menu_owns(popup, child));
	CHECK(!mak4_popup_menu_owns(popup, [NSMenu new]));
	CHECK([shown itemAtIndex:1].submenu != child);
	will = [NSNotificationCenter.defaultCenter
	    addObserverForName:NSMenuWillSendActionNotification object:source
	    queue:nil usingBlock:^(NSNotification *note) {
		(void)note;
		willsend++;
	}];
	did = [NSNotificationCenter.defaultCenter
	    addObserverForName:NSMenuDidSendActionNotification object:source
	    queue:nil usingBlock:^(NSNotification *note) {
		(void)note;
		didsend++;
	}];
	[shown performActionForItemAtIndex:0];
	CHECK(actions == 1 && sender == item && willsend == 1 && didsend == 1);
	item.enabled = NO;
	[shown performActionForItemAtIndex:0];
	CHECK(actions == 1);
	item.enabled = YES;
	item.hidden = YES;
	[shown performActionForItemAtIndex:0];
	CHECK(actions == 1);
	item.hidden = NO;
	item.title = @"Renamed";
	item.toolTip = @"Hint";
	item.tag = 42;
	item.indentationLevel = 2;
	[shown update];
	CHECK([[shown itemAtIndex:0].title isEqual:@"Renamed"]);
	CHECK([[shown itemAtIndex:0].toolTip isEqual:@"Hint"]);
	CHECK([shown itemAtIndex:0].tag == 42);
	CHECK([shown itemAtIndex:0].indentationLevel == 2);
	stale = [shown itemAtIndex:0];
	[source removeItem:item];
	CHECK(shown.numberOfItems == 1);
	[NSApp sendAction:stale.action to:stale.target from:stale];
	CHECK(actions == 1);
	copy = [shown copy];
	CHECK(copy && copy.numberOfItems == shown.numberOfItems);
	CHECK(!mak4_popup_menu_clear());
	[NSNotificationCenter.defaultCenter removeObserver:will];
	[NSNotificationCenter.defaultCenter removeObserver:did];
}

static void
cleanup(void)
{
	NSMenu *source, *shown;
	__weak NSObject *released;

	source = [NSMenu new];
	[source addItemWithTitle:@"Kept" action:NULL keyEquivalent:@""];
	@autoreleasepool {
		NSObject *popup;

		popup = mak4_popup_menu_create(source, [source copy]);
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
	NSMenu *source, *shown;
	NSObject *popup;
	PopupDelegate *target;
	id<NSMenuDelegate> delegate;
	id keytarget;
	NSEvent *event;
	SEL action;
	int caught = 0;

	source = [NSMenu new];
	source.autoenablesItems = NO;
	[source addItemWithTitle:@"Kept" action:NULL keyEquivalent:@""];
	target = [PopupDelegate new];
	target.expected = source;
	source.delegate = target;
	popup = mak4_popup_menu_create(source, [source copy]);
	shown = mak4_popup_menu_display(popup);
	delegate = shown.delegate;
	CHECK(![delegate respondsToSelector:@selector(numberOfItemsInMenu:)]);
	[delegate menuWillOpen:shown];
	[delegate menuDidClose:shown];
	[delegate menu:shown willHighlightItem:[shown itemAtIndex:0]];
	CHECK(target.opens == 1 && target.closes == 1);
	CHECK(target.highlighted == [source itemAtIndex:0]);
	event = [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
	    modifierFlags:0 timestamp:1 windowNumber:0 context:nil characters:@"k"
	    charactersIgnoringModifiers:@"k" isARepeat:NO keyCode:40];
	CHECK([delegate menuHasKeyEquivalent:shown forEvent:event
	    target:&keytarget action:&action]);
	CHECK(keytarget == target && action == @selector(description));
	CHECK(NSEqualRects([delegate confinementRectForMenu:shown onScreen:nil],
	    NSMakeRect(10, 20, 300, 400)));
	target.fail = YES;
	@try {
		[delegate menuNeedsUpdate:shown];
	} @catch (NSException *exception) {
		caught = [exception.name isEqual:@"PopupFixture"];
	}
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
	NSMenu *source, *shown;
	PopupDelegate *target;
	__block NSObject *kept;
	__weak NSObject *released;
	__unsafe_unretained id<NSMenuDelegate> proxy;

	source = [NSMenu new];
	[source addItemWithTitle:@"Kept" action:NULL keyEquivalent:@""];
	target = [PopupDelegate new];
	target.expected = source;
	source.delegate = target;
	@autoreleasepool {
		kept = mak4_popup_menu_create(source, [source copy]);
		released = kept;
		proxy = (id<NSMenuDelegate>)kept;
		shown = mak4_popup_menu_display(kept);
	}
	target.onupdate = ^{
		kept = nil;
		CHECK(released);
	};
	[proxy menuNeedsUpdate:shown];
	CHECK(!released && !shown.delegate);
	target.onupdate = nil;
}

int
main(void)
{
	@autoreleasepool {
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		mapping();
		forwarding();
		reentrant();
		cleanup();
	}
	CHECK(mak4_popup_menu_clear());
	CHECK(mak4_popup_menu_clear());
	@autoreleasepool {
		NSMenu *source = [NSMenu new];

		CHECK(mak4_popup_menu_create(source, [source copy]));
	}
	CHECK(mak4_popup_menu_clear());
	puts("PASS: original action identity, notifications, live attributes, "
	    "submenus, stale items, menu copying and complete observer cleanup");
	return 0;
}
