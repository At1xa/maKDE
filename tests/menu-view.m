#import <AppKit/AppKit.h>
#include <CoreText/CoreText.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/objc.h"
#include "../src/menubar/menu-accessibility.h"
#include "../src/objc.h"
#include "../src/menubar/menu-model.h"
#include "../src/menubar/menu-view.h"

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		exit(1); \
	} \
} while (0)

static unsigned changes, draws, opens;
static int observers, active = 1;
static NSInteger opened = -1;
static NSRect slot;

static void changed(void) { changes++; }
static void observer(int delta) { observers += delta; }
static void clockdraw(CGContextRef c, NSRect b, NSRect d)
{
	(void)c; (void)b; (void)d;
	draws++;
}
static int selected(NSView *v, NSInteger i) { (void)v; return i == opened; }
static int isactive(NSView *v) { (void)v; return active; }
static NSRect frame(NSView *v) { (void)v; return slot; }
static void openitem(NSView *v, NSInteger i) { (void)v; opened = i; opens++; }
static void press(NSView *v, NSInteger i, double t)
{
	(void)t;
	openitem(v, i);
}
static NSString *label(NSView *v, NSInteger i)
{
	const struct Mak4MenuEntry *entry;

	entry = mak4_menu_model_entry(mak4_menu_view_data(v)->entries, i);
	return entry ? entry->title : nil;
}
static int enabled(NSView *v, NSInteger i) { return label(v, i) != nil; }
static int geometry(NSView *v, NSInteger i, struct Mak4MenuAXGeometry *g)
{
	const struct Mak4MenuEntry *entry;

	entry = mak4_menu_model_entry(mak4_menu_view_data(v)->entries, i);
	if (!entry)
		return 0;
	g->rect = entry->rect; g->slot = slot; g->remote = 1;
	return 1;
}
static int cancel(NSView *v, NSInteger i) { (void)v; (void)i; return 0; }
static const struct Mak4MenuAXCalls ax = {
	label, enabled, selected, isactive, geometry, openitem, cancel
};
static const struct Mak4MenuViewCalls calls = {
	changed, observer, clockdraw, selected, isactive, frame, press, openitem
};
static id source(NSMenuItem *item, int first) { (void)first; return item.title; }

static NSData *
pixels(NSView *view)
{
	CGColorSpaceRef space;
	CGContextRef context;
	NSGraphicsContext *before;
	NSData *result;

	space = CGColorSpaceCreateDeviceRGB();
	context = CGBitmapContextCreate(NULL, 300, 40, 8, 1200, space,
	    kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(space);
	CHECK(context);
	before = NSGraphicsContext.currentContext;
	NSGraphicsContext.currentContext = [NSGraphicsContext
	    graphicsContextWithCGContext:context flipped:NO];
	[view drawRect:view.bounds];
	NSGraphicsContext.currentContext = before;
	result = [NSData dataWithBytes:CGBitmapContextGetData(context)
	    length:48000];
	CGContextRelease(context);
	return result;
}

static void
verify(void)
{
	NSView *view;
	NSObject *model;
	NSMenuItem *a, *b;
	NSArray *elements;
	NSTrackingArea *foreign;
	NSData *plain;
	unsigned before;
	NSMenu *saved;
	struct Mak4MenuView *s;

	saved = NSApp.mainMenu;
	view = mak4_menu_view_create(NSMakeRect(0, 0, 300, 40), &calls, &ax);
	CHECK(view && observers == 1 && !view.opaque && !view.flipped);
	CHECK(mak4_menu_view_managed(view));
	CHECK(!mak4_menu_view_managed([NSView new]));
	s = mak4_menu_view_data(view);
	CHECK(s->attached && s->hovered == -1);
	a = [[NSMenuItem alloc] initWithTitle:@"First" action:NULL keyEquivalent:@""];
	b = [[NSMenuItem alloc] initWithTitle:@"Second" action:NULL keyEquivalent:@""];
	model = mak4_menu_model_create(@[a, b], source, [NSFont menuBarFontOfSize:16],
	    NSColor.grayColor, NSColor.whiteColor, 0, 40);
	CHECK(model);
	[view adopt:model];
	CHECK(view.trackingAreas.count == 2 && view.accessibilityChildren.count == 2);
	elements = view.accessibilityChildren;
	CHECK(![elements isKindOfClass:NSMutableArray.class]);
	[view adopt:model];
	CHECK(view.accessibilityChildren == elements);
	s->remote = YES;
	slot = NSMakeRect(100, 200, 300, 40);
	CHECK([view indexAtScreenPoint:NSMakePoint(101, 201)] == 0);
	CHECK([view accessibilityHitTest:NSMakePoint(101, 201)] == elements[0]);
	active = 0;
	CHECK(!view.accessibilityChildren.count);
	active = 1;
	plain = pixels(view);
	view.hovered = 0;
	CHECK(![plain isEqual:pixels(view)] && draws == 2);
	[view invoke:1];
	CHECK(opens == 1 && opened == 1);
	foreign = [[NSTrackingArea alloc] initWithRect:NSZeroRect
	    options:NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways
	    owner:NSApp userInfo:nil];
	[view addTrackingArea:foreign];
	before = changes;
	NSApp.mainMenu = [NSMenu new];
	CHECK(changes > before);
	[view detach];
	[view detach];
	CHECK(!observers && !s->entries && !s->elements && !s->attached);
	CHECK(view.trackingAreas.count == 1 && view.trackingAreas[0] == foreign);
	CHECK(![elements[0] accessibilityParent]);
	CHECK([view indexAtScreenPoint:NSMakePoint(101, 201)] == -1);
	[view openIndex:0];
	CHECK(opens == 1);
	before = changes;
	NSApp.mainMenu = saved;
	CHECK(changes == before);
	CHECK(!mak4_menu_view_clear());
}

int
main(void)
{
	@autoreleasepool {
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		verify();
	}
	CHECK(!observers && mak4_menu_view_clear());
	CHECK(mak4_menu_ax_clear() && mak4_menu_model_clear());
	@autoreleasepool {
		NSView *view = mak4_menu_view_create(NSZeroRect, &calls, &ax);

		CHECK(view && observers == 1);
	}
	CHECK(!observers && mak4_menu_view_clear());
	puts("PASS: menu view drawing, hover, remote hit testing, AX identity, "
	    "KVO/tracking teardown, detached actions and class recreation");
	return 0;
}
