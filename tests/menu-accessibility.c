#define TEST_APPKIT
#include "helpers.h"

#include "../src/menubar/menu-accessibility.h"

static int available = 1, active = 1, shown = 1;
static long opened = -1;
static unsigned opens;

static id
label(id view, long index)
{
	static const char *const names[3] = { "A", "B", "C" };

	(void)view;
	return index >= 0 && index < 3 ? STR(names[index]) : nil;
}

static int
enabled(id view, long index)
{
	return available && label(view, index) != nil;
}

static int
selected(id view, long index)
{
	(void)view;
	return opened == index;
}

static int
isactive(id view)
{
	(void)view;
	return active;
}

static int
geometry(id view, long index, struct Mak4MenuAXGeometry *geom)
{
	if (!label(view, index))
		return 0;
	geom->rect = CGRectMake(index * 20, 0, 20, 24);
	geom->slot = shown ? CGRectMake(100, 200, 60, 24) : CGRectZero;
	geom->remote = 1;
	return 1;
}

static void
openitem(id view, long index)
{
	(void)view;
	opened = index;
	opens++;
}

static int
cancel(id view, long index)
{
	(void)view;
	if (opened != index)
		return 0;
	opened = -1;
	return 1;
}

static const struct Mak4MenuAXCalls calls = { label,    enabled,  selected,
                                              isactive, geometry, openitem,
                                              cancel };

static int
empty_rect(CGRect r)
{
	return r.size.width <= 0 || r.size.height <= 0;
}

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
	id view, a, b, released;
	unsigned before;
	void *inner;

	view = MSG(id, CLS("NSView"), "new");
	a = mak4_menu_ax_create(view, 0, &calls);
	b = mak4_menu_ax_create(view, 1, &calls);

	CHECK(a && b && MSG(BOOL, a, "isAccessibilityElement") &&
	      MSG1(BOOL, MSG(id, a, "accessibilityRole"), "isEqual:", id,
	           STR("AXMenuBarItem")));
	CHECK(MSG(id, a, "accessibilityParent") == view &&
	      MSG1(BOOL, MSG(id, a, "accessibilityLabel"), "isEqual:", id,
	           STR("A")));
	CHECK(CGRectEqualToRect(MSG(CGRect, a, "accessibilityFrame"),
	                        CGRectMake(100, 200, 20, 24)));
	shown = 0;
	CHECK(empty_rect(MSG(CGRect, a, "accessibilityFrame")));
	shown = 1;
	CHECK(MSG(BOOL, a, "accessibilityPerformPress") && !opens &&
	      MSG(BOOL, a, "accessibilityPerformCancel"));
	pump();
	CHECK(!opens && MSG(BOOL, a, "accessibilityPerformPress") &&
	      MSG(BOOL, b, "accessibilityPerformPress"));
	pump();
	CHECK(opens == 1 && opened == 1 &&
	      MSG(BOOL, b, "isAccessibilitySelected"));
	CHECK(MSG(BOOL, b, "accessibilityPerformCancel") &&
	      !MSG(BOOL, b, "accessibilityPerformCancel"));
	available = 0;
	CHECK(!MSG(BOOL, a, "isAccessibilityEnabled") &&
	      !MSG(BOOL, a, "accessibilityPerformPress"));
	available = 1;
	CHECK(MSG(BOOL, a, "accessibilityPerformPress"));
	available = 0;
	pump();
	CHECK(opens == 1);
	available = 1;
	active = 0;
	CHECK(!MSG(BOOL, a, "accessibilityPerformPress"));
	active = 1;
	CHECK(MSG(BOOL, a, "accessibilityPerformPress"));
	active = 0;
	pump();
	CHECK(opens == 1);
	active = 1;
	CHECK(MSG(BOOL, a, "accessibilityPerformPress"));
	mak4_menu_ax_bind(a, view, 2);
	pump();
	CHECK(opens == 2 && opened == 2 &&
	      MSG1(BOOL, MSG(id, a, "accessibilityLabel"), "isEqual:", id,
	           STR("C")) &&
	      MSG(BOOL, b, "accessibilityPerformPress"));
	mak4_menu_ax_bind(b, view, -1);
	pump();
	CHECK(opens == 2 && !MSG(BOOL, b, "isAccessibilityEnabled") &&
	      !MSG(id, b, "accessibilityLabel"));
	before = opens;
	inner = objc_autoreleasePoolPush();
	released = mak4_menu_ax_create(view, 0, &calls);
	CHECK(MSG(BOOL, released, "accessibilityPerformPress"));
	objc_autoreleasePoolPop(inner);
	pump();
	MSG(void, view, "release");
	CHECK(opens == before && !mak4_menu_ax_clear());
}

static void
weakowner(void)
{
	id element, released = nil, view, probe;
	void *inner;

	inner = objc_autoreleasePoolPush();
	view = MSG(id, CLS("NSView"), "new");
	objc_storeWeak(&released, view);
	element = MSG(id, mak4_menu_ax_create(view, 0, &calls), "retain");
	CHECK(MSG(BOOL, element, "accessibilityPerformPress"));
	MSG(void, view, "release");
	objc_autoreleasePoolPop(inner);
	probe = objc_loadWeakRetained(&released);
	CHECK(!probe && !MSG(id, element, "accessibilityParent") &&
	      !MSG(id, element, "accessibilityLabel") &&
	      !MSG(BOOL, element, "isAccessibilityEnabled") &&
	      empty_rect(MSG(CGRect, element, "accessibilityFrame")));
	pump();
	CHECK(!MSG(BOOL, element, "accessibilityPerformPress"));
	objc_storeWeak(&released, nil);
	MSG(void, element, "release");
}

static id
identity(const void *context, unsigned long index)
{
	return mak4_at((id)context, index);
}

static void
reconcile(void)
{
	id view, first, second, last, empty_arr, elements, updated;
	id kept, removed;
	id fvals[2], svals[2], lvals[1];
	struct Mak4MenuAXModel empty, before, after;
	unsigned count;

	view = MSG(id, CLS("NSView"), "new");
	fvals[0] = mak4_integer(1);
	fvals[1] = mak4_integer(2);
	first = MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", const id *,
	             fvals, unsigned long, 2UL);
	svals[0] = fvals[1];
	svals[1] = fvals[0];
	second =
		MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", const id *,
		     svals, unsigned long, 2UL);
	lvals[0] = fvals[0];
	last = MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", const id *,
	            lvals, unsigned long, 1UL);
	empty_arr =
		MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", const id *,
		     NULL, unsigned long, 0UL);

	empty = (struct Mak4MenuAXModel){ NULL, 0, identity };
	before = (struct Mak4MenuAXModel){ first, 2, identity };
	after = (struct Mak4MenuAXModel){ second, 2, identity };

	elements =
		mak4_menu_ax_update(view, empty_arr, &empty, &before, &calls);
	CHECK(mak4_count(elements) == 2);
	kept = mak4_at(elements, 0);
	count = opens;
	CHECK(MSG(BOOL, kept, "accessibilityPerformPress"));
	updated = mak4_menu_ax_update(view, elements, &before, &after, &calls);
	CHECK(mak4_at(updated, 1) == kept &&
	      mak4_at(updated, 0) == mak4_at(elements, 1));
	pump();
	CHECK(opens == count + 1 && opened == 1);
	removed = mak4_at(updated, 0);
	CHECK(MSG(BOOL, removed, "accessibilityPerformPress"));
	before = after;
	after = (struct Mak4MenuAXModel){ last, 1, identity };
	elements = mak4_menu_ax_update(view, updated, &before, &after, &calls);
	CHECK(mak4_count(elements) == 1 && mak4_at(elements, 0) == kept);
	pump();
	CHECK(opens == count + 1 &&
	      !MSG(BOOL, removed, "isAccessibilityEnabled") &&
	      !MSG(id, removed, "accessibilityLabel") &&
	      empty_rect(MSG(CGRect, removed, "accessibilityFrame")));
	MSG(void, view, "release");
}

int
main(void)
{
	void *pool;
	id element;

	pool = objc_autoreleasePoolPush();
	test_app_init(0);
	requests();
	reconcile();
	weakowner();
	pump();
	objc_autoreleasePoolPop(pool);
	CHECK(mak4_menu_ax_clear());
	pool = objc_autoreleasePoolPush();
	element = mak4_menu_ax_create(nil, -1, &calls);
	CHECK(element && !MSG(id, element, "accessibilityParent"));
	objc_autoreleasePoolPop(pool);
	CHECK(mak4_menu_ax_clear());
	puts("PASS: weak AX owners, current geometry, deferred press/cancel, "
	     "supersession, stale requests, remapping and class lifetime");
	return 0;
}
