#define TEST_APPKIT
#include "helpers.h"
#include <CoreText/CoreText.h>
#include <stddef.h>
#include <stdint.h>

#include "../src/menubar/menu-accessibility.h"
#include "../src/menubar/menu-model.h"
#include "../src/menubar/menu-view.h"

static unsigned changes, draws, opens;
static int observers, active = 1;
static long opened = -1;
static CGRect slot;

static void
changed(void)
{
	changes++;
}

static void
observer(int delta)
{
	observers += delta;
}

static void
clockdraw(CGContextRef c, CGRect b, CGRect d)
{
	(void)c;
	(void)b;
	(void)d;
	draws++;
}

static int
selected(id v, long i)
{
	(void)v;
	return i == opened;
}

static int
isactive(id v)
{
	(void)v;
	return active;
}

static CGRect
frame(id v)
{
	(void)v;
	return slot;
}

static void
openitem(id v, long i)
{
	(void)v;
	opened = i;
	opens++;
}

static void
press(id v, long i, double t)
{
	(void)t;
	openitem(v, i);
}

static id
label(id v, long i)
{
	const struct Mak4MenuEntry *e = mak4_menu_model_entry(
		mak4_menu_view_data(v)->entries, (unsigned long)i);

	return e ? e->title : nil;
}

static int
enabled(id v, long i)
{
	return label(v, i) != nil;
}

static int
geometry(id v, long i, struct Mak4MenuAXGeometry *g)
{
	const struct Mak4MenuEntry *e = mak4_menu_model_entry(
		mak4_menu_view_data(v)->entries, (unsigned long)i);

	if (!e)
		return 0;
	g->rect = e->rect;
	g->slot = slot;
	g->remote = 1;
	return 1;
}

static int
cancel(id v, long i)
{
	(void)v;
	(void)i;
	return 0;
}

static const struct Mak4MenuAXCalls ax = { label,    enabled,  selected,
                                           isactive, geometry, openitem,
                                           cancel };

static const struct Mak4MenuViewCalls calls = { changed,  observer, clockdraw,
                                                selected, isactive, frame,
                                                press,    openitem };

static id
source(id item, int first)
{
	(void)first;
	return MSG(id, item, "title");
}

static id
pixels(id view)
{
	CGColorSpaceRef space;
	CGContextRef context;
	id before, gctx, result;

	space = CGColorSpaceCreateDeviceRGB();
	context = CGBitmapContextCreate(
		NULL, 300, 40, 8, 1200, space,
		(CGBitmapInfo)kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(space);
	CHECK(context);
	before = MSG(id, CLS("NSGraphicsContext"), "currentContext");
	gctx = MSG2(id, CLS("NSGraphicsContext"),
	            "graphicsContextWithCGContext:flipped:", CGContextRef,
	            context, BOOL, NO);
	MSG1(void, CLS("NSGraphicsContext"), "setCurrentContext:", id, gctx);
	MSG1(void, view, "drawRect:", CGRect, MSG(CGRect, view, "bounds"));
	MSG1(void, CLS("NSGraphicsContext"), "setCurrentContext:", id, before);
	result = MSG2(id, CLS("NSData"), "dataWithBytes:length:", const void *,
	              CGBitmapContextGetData(context), unsigned long, 48000UL);
	CGContextRelease(context);
	return result;
}

static void
verify(void)
{
	id app, view, dummy, model, a, b, items_arr, elements, foreign, plain;
	id saved, tmp_menu, areas;
	id pair[2];
	unsigned before;
	struct Mak4MenuView *s;

	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	view = mak4_menu_view_create(CGRectMake(0, 0, 300, 40), &calls, &ax);
	saved = MSG(id, app, "mainMenu");
	if (saved)
		CFRetain(saved);

	CHECK(view && observers == 1 && !MSG(BOOL, view, "isOpaque") &&
	      !MSG(BOOL, view, "isFlipped"));
	dummy = MSG(id, CLS("NSView"), "new");
	CHECK(mak4_menu_view_managed(view) && !mak4_menu_view_managed(dummy));
	MSG(void, dummy, "release");
	s = mak4_menu_view_data(view);
	CHECK(s->attached && s->hovered == -1);
	a = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
	         "initWithTitle:action:keyEquivalent:", id, STR("First"), SEL,
	         (SEL)0, id, STR(""));
	b = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
	         "initWithTitle:action:keyEquivalent:", id, STR("Second"), SEL,
	         (SEL)0, id, STR(""));
	pair[0] = a;
	pair[1] = b;
	items_arr =
		MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", const id *,
		     pair, unsigned long, 2UL);
	model = mak4_menu_model_create(
		items_arr, source,
		MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", double, 16.0),
		MSG(id, CLS("NSColor"), "grayColor"),
		MSG(id, CLS("NSColor"), "whiteColor"), 0, 40);
	CHECK(model);
	MSG1(void, view, "adopt:", id, model);
	CHECK(mak4_count(MSG(id, view, "trackingAreas")) == 2 &&
	      mak4_count(MSG(id, view, "accessibilityChildren")) == 2);
	elements = MSG(id, view, "accessibilityChildren");
	CFRetain(elements);
	CHECK(!mak4_kind(elements, "NSMutableArray"));
	MSG1(void, view, "adopt:", id, model);
	CHECK(MSG(id, view, "accessibilityChildren") == elements);
	s->remote = YES;
	slot = CGRectMake(100, 200, 300, 40);
	CHECK(MSG1(long, view, "indexAtScreenPoint:", CGPoint,
	           CGPointMake(101, 201)) == 0 &&
	      MSG1(id, view, "accessibilityHitTest:", CGPoint,
	           CGPointMake(101, 201)) == mak4_at(elements, 0));
	active = 0;
	CHECK(!mak4_count(MSG(id, view, "accessibilityChildren")));
	active = 1;
	plain = pixels(view);
	MSG1(void, view, "setHovered:", long, 0);
	CHECK(!MSG1(BOOL, plain, "isEqual:", id, pixels(view)) && draws == 2);
	MSG1(void, view, "invoke:", unsigned long, 1UL);
	CHECK(opens == 1 && opened == 1);
	foreign =
		MSG4(id, MSG(id, CLS("NSTrackingArea"), "alloc"),
		     "initWithRect:options:owner:userInfo:", CGRect,
		     CGRectZero, unsigned long, 1UL | 128UL, id, app, id, nil);
	MSG1(void, view, "addTrackingArea:", id, foreign);
	before = changes;
	tmp_menu = MSG(id, CLS("NSMenu"), "new");
	MSG1(void, app, "setMainMenu:", id, tmp_menu);
	MSG(void, tmp_menu, "release");
	CHECK(changes > before);
	MSG(void, view, "detach");
	MSG(void, view, "detach");
	CHECK(!observers && !s->entries && !s->elements && !s->attached);
	areas = MSG(id, view, "trackingAreas");
	CHECK(mak4_count(areas) == 1 && mak4_at(areas, 0) == foreign &&
	      !MSG(id, mak4_at(elements, 0), "accessibilityParent"));
	CFRelease(elements);
	CHECK(MSG1(long, view, "indexAtScreenPoint:", CGPoint,
	           CGPointMake(101, 201)) == -1);
	MSG1(void, view, "openIndex:", long, 0);
	CHECK(opens == 1);
	before = changes;
	MSG1(void, app, "setMainMenu:", id, saved);
	if (saved)
		CFRelease(saved);
	MSG(void, foreign, "release");
	MSG(void, a, "release");
	MSG(void, b, "release");
	CHECK(changes == before && !mak4_menu_view_clear());
}

int
main(void)
{
	void *pool;
	id view;

	pool = objc_autoreleasePoolPush();
	test_app_init(0);
	verify();
	objc_autoreleasePoolPop(pool);
	CHECK(!observers && mak4_menu_view_clear() && mak4_menu_ax_clear() &&
	      mak4_menu_model_clear());
	pool = objc_autoreleasePoolPush();
	view = mak4_menu_view_create(CGRectZero, &calls, &ax);
	CHECK(view && observers == 1);
	objc_autoreleasePoolPop(pool);
	CHECK(!observers && mak4_menu_view_clear());
	puts("PASS: menu view drawing, hover, remote hit testing, AX "
	     "identity, "
	     "KVO/tracking teardown, detached actions and class recreation");
	return 0;
}
