#define TEST_APPKIT
#include "helpers.h"
#include <objc/runtime.h>

#include "../src/objc.h"
#include "../src/menubar/menu-accessibility.h"

static int available = 1, active = 1, shown = 1;
static NSInteger opened = -1;
static unsigned opens;

static NSString *label(NSView *view, NSInteger index) { (void)view; return index >= 0 && index < 3 ? @[@"A", @"B", @"C"][index] : nil; }
static int enabled(NSView *view, NSInteger index) { return available && label(view, index) != nil; }
static int selected(NSView *view, NSInteger index) { (void)view; return opened == index; }
static int isactive(NSView *view) { (void)view; return active; }
static int
geometry(NSView *view, NSInteger index, struct Mak4MenuAXGeometry *geom)
{
	if (!label(view, index)) return 0;
	geom->rect = NSMakeRect(index * 20, 0, 20, 24);
	geom->slot = shown ? NSMakeRect(100, 200, 60, 24) : NSZeroRect;
	geom->remote = 1;
	return 1;
}
static void openitem(NSView *view, NSInteger index) { (void)view; opened = index; opens++; }
static int
cancel(NSView *view, NSInteger index)
{
	(void)view;
	if (opened != index) return 0;
	opened = -1;
	return 1;
}
static const struct Mak4MenuAXCalls calls = {
	label, enabled, selected, isactive, geometry, openitem, cancel
};

static void
pump(void)
{
	int i;

	for (i = 0; i < 3; i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, true);
}

static void
requests(void)
{
	NSView *view = [NSView new];
	NSAccessibilityElement *a = mak4_menu_ax_create(view, 0, &calls);
	NSAccessibilityElement *b = mak4_menu_ax_create(view, 1, &calls);
	unsigned before;

	CHECK(a && b && a.isAccessibilityElement && [a.accessibilityRole isEqual:NSAccessibilityMenuBarItemRole]);
	CHECK(a.accessibilityParent == view && [a.accessibilityLabel isEqual:@"A"]);
	CHECK(NSEqualRects(a.accessibilityFrame, NSMakeRect(100, 200, 20, 24)));
	shown = 0; CHECK(NSIsEmptyRect(a.accessibilityFrame)); shown = 1;
	CHECK([a accessibilityPerformPress] && !opens && [a accessibilityPerformCancel]);
	pump();
	CHECK(!opens && [a accessibilityPerformPress] && [b accessibilityPerformPress]);
	pump();
	CHECK(opens == 1 && opened == 1 && b.isAccessibilitySelected);
	CHECK([b accessibilityPerformCancel] && ![b accessibilityPerformCancel]);
	available = 0; CHECK(!a.isAccessibilityEnabled && ![a accessibilityPerformPress]);
	available = 1; CHECK([a accessibilityPerformPress]); available = 0; pump();
	CHECK(opens == 1); available = 1;
	active = 0; CHECK(![a accessibilityPerformPress]);
	active = 1; CHECK([a accessibilityPerformPress]); active = 0; pump();
	CHECK(opens == 1); active = 1;
	CHECK([a accessibilityPerformPress]);
	mak4_menu_ax_bind(a, view, 2);
	pump();
	CHECK(opens == 2 && opened == 2 && [a.accessibilityLabel isEqual:@"C"] && [b accessibilityPerformPress]);
	mak4_menu_ax_bind(b, view, -1);
	pump();
	CHECK(opens == 2 && !b.isAccessibilityEnabled && !b.accessibilityLabel);
	before = opens;
	@autoreleasepool {
		NSAccessibilityElement *released = mak4_menu_ax_create(view, 0, &calls);
		CHECK([released accessibilityPerformPress]);
	}
	pump();
	CHECK(opens == before && !mak4_menu_ax_clear());
}

static void
weakowner(void)
{
	NSAccessibilityElement *element;
	__weak NSView *released;

	@autoreleasepool {
		NSView *view = [NSView new];
		released = view;
		element = mak4_menu_ax_create(view, 0, &calls);
		CHECK([element accessibilityPerformPress]);
	}
	CHECK(!released && !element.accessibilityParent && !element.accessibilityLabel &&
	    !element.isAccessibilityEnabled && NSIsEmptyRect(element.accessibilityFrame));
	pump();
	CHECK(![element accessibilityPerformPress]);
}

static id identity(const void *context, NSUInteger index) { return ((__bridge NSArray *)context)[index]; }

static void
reconcile(void)
{
	NSView *view = [NSView new];
	NSArray *first = @[@1, @2], *second = @[first[1], first[0]], *last = @[first[0]];
	NSArray *elements, *updated;
	NSAccessibilityElement *kept, *removed;
	struct Mak4MenuAXModel empty = {NULL, 0, identity},
	    before = {(__bridge void *)first, 2, identity},
	    after = {(__bridge void *)second, 2, identity};
	unsigned count;

	elements = mak4_menu_ax_update(view, @[], &empty, &before, &calls);
	CHECK(elements.count == 2);
	kept = elements[0];
	count = opens;
	CHECK([kept accessibilityPerformPress]);
	updated = mak4_menu_ax_update(view, elements, &before, &after, &calls);
	CHECK(updated[1] == kept && updated[0] == elements[1]);
	pump();
	CHECK(opens == count + 1 && opened == 1);
	removed = updated[0];
	CHECK([removed accessibilityPerformPress]);
	before = after;
	after = (struct Mak4MenuAXModel){(__bridge void *)last, 1, identity};
	elements = mak4_menu_ax_update(view, updated, &before, &after, &calls);
	CHECK(elements.count == 1 && elements[0] == kept);
	pump();
	CHECK(opens == count + 1 && !removed.isAccessibilityEnabled &&
	    !removed.accessibilityLabel && NSIsEmptyRect(removed.accessibilityFrame));
}

int
main(void)
{
	@autoreleasepool {
		test_app_init(0);
		requests();
		reconcile();
		weakowner();
		pump();
	}
	CHECK(mak4_menu_ax_clear());
	@autoreleasepool {
		NSAccessibilityElement *element = mak4_menu_ax_create(nil, -1, &calls);
		CHECK(element && !element.accessibilityParent);
	}
	CHECK(mak4_menu_ax_clear());
	puts("PASS: weak AX owners, current geometry, deferred press/cancel, "
	    "supersession, stale requests, remapping and class lifetime");
	return 0;
}
