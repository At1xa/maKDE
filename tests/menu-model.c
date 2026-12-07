#define TEST_APPKIT
#include "helpers.h"
#include <CoreText/CoreText.h>
#include <math.h>
#include <stddef.h>

#include "../src/menubar/menu-model.h"

struct fail_ctx {
	id items;
	int caught;
};

struct first_call {
	id item;
	int first;
};

static struct first_call seen[4];
static unsigned long seencount;

static id
arr_of(const id *items, unsigned long count)
{
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", const id *,
	            items, unsigned long, count);
}

static id
source(id item, int first)
{
	id attr;

	(void)first;
	attr = MSG(id, item, "attributedTitle");
	return mak4_length(attr) ? attr : MSG(id, item, "title");
}

static id
build(id items)
{
	return mak4_menu_model_create(
		items, source,
		MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", double, 16.0),
		MSG(id, CLS("NSColor"), "grayColor"),
		MSG(id, CLS("NSColor"), "whiteColor"), 7, 40);
}

static id
failsecond(id item, int first)
{
	if (!first)
		mak4_raise(STR("MenuModelFixture"), "source unavailable");
	return MSG(id, item, "title");
}

static void
fail_work(void *arg)
{
	struct fail_ctx *ctx = arg;

	mak4_menu_model_create(
		ctx->items, failsecond,
		MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", double, 16.0),
		MSG(id, CLS("NSColor"), "grayColor"),
		MSG(id, CLS("NSColor"), "whiteColor"), 7, 40);
}

static void
fail_catch(id exc, void *arg)
{
	struct fail_ctx *ctx = arg;

	ctx->caught = exc && MSG1(BOOL, MSG(id, exc, "name"), "isEqual:", id,
	                          STR("MenuModelFixture"));
}

static void
failure(void)
{
	id a, b, pair[2];
	struct fail_ctx ctx;

	a = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
	         "initWithTitle:action:keyEquivalent:", id, STR("A"), SEL,
	         (SEL)0, id, STR(""));
	b = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
	         "initWithTitle:action:keyEquivalent:", id, STR("B"), SEL,
	         (SEL)0, id, STR(""));
	pair[0] = a;
	pair[1] = b;
	ctx.items = arr_of(pair, 2);
	ctx.caught = 0;
	CHECK(mak4_try_catch(fail_work, &ctx, fail_catch) && ctx.caught);
	MSG(void, a, "release");
	MSG(void, b, "release");
}

static void
geometry(void)
{
	id first, hidden, last, styled, attrs, model, later, attributes;
	id keys[3], vals[3], three[3], two[2];
	const struct Mak4MenuEntry *a, *b;
	double width;

	first = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
	             "initWithTitle:action:keyEquivalent:", id, STR("First"),
	             SEL, (SEL)0, id, STR(""));
	hidden = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
	              "initWithTitle:action:keyEquivalent:", id, STR("Hidden"),
	              SEL, (SEL)0, id, STR(""));
	last = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
	            "initWithTitle:action:keyEquivalent:", id, STR("Last"),
	            SEL, (SEL)0, id, STR(""));
	keys[0] = STR("NSFont");
	keys[1] = STR("NSColor");
	keys[2] = STR("NSBaselineOffset");
	vals[0] = MSG1(id, CLS("NSFont"), "systemFontOfSize:", double, 50.0);
	vals[1] = MSG(id, CLS("NSColor"), "redColor");
	vals[2] = mak4_integer(20);
	attrs = MSG3(id, CLS("NSDictionary"),
	             "dictionaryWithObjects:forKeys:count:", const id *, vals,
	             const id *, keys, unsigned long, 3UL);
	styled = MSG2(id, MSG(id, CLS("NSAttributedString"), "alloc"),
	              "initWithString:attributes:", id, STR("Styled"), id,
	              attrs);

	MSG1(void, hidden, "setHidden:", BOOL, YES);
	MSG1(void, last, "setAttributedTitle:", id, styled);
	three[0] = first;
	three[1] = hidden;
	three[2] = last;
	model = build(arr_of(three, 3));
	CHECK(model && mak4_menu_model_count(model) == 2);
	a = mak4_menu_model_entry(model, 0);
	b = mak4_menu_model_entry(model, 1);
	CHECK(a->item == first && b->item == last && b->source == styled &&
	      MSG1(BOOL, a->title, "isEqual:", id, STR("First")) &&
	      MSG1(BOOL, b->title, "isEqual:", id, STR("Styled")));
	width = CTLineGetTypographicBounds(a->line, NULL, NULL, NULL);
	CHECK(CGRectGetMinX(a->rect) == 7 &&
	      CGRectGetWidth(a->rect) == ceil(width) + 12 &&
	      CGRectGetHeight(a->rect) == 40 &&
	      CGRectGetMinX(b->rect) == CGRectGetMaxX(a->rect) &&
	      mak4_menu_model_end(model, 0) == CGRectGetMaxX(b->rect) &&
	      !mak4_menu_model_entry(model, 2));
	attributes = (id)CTRunGetAttributes(
		CFArrayGetValueAtIndex(CTLineGetGlyphRuns(b->line), 0));
	CHECK(!mak4_get(attributes, "NSBaselineOffset") &&
	      MSG(double, mak4_get(attributes, "NSFont"), "pointSize") == 16);
	MSG1(void, first, "setTitle:", id, STR("Changed"));
	two[0] = first;
	two[1] = last;
	later = build(arr_of(two, 2));
	CHECK(MSG1(BOOL, a->title, "isEqual:", id, STR("First")) &&
	      MSG1(BOOL, mak4_menu_model_entry(later, 0)->title,
	           "isEqual:", id, STR("Changed")));
	MSG1(void, first, "setEnabled:", BOOL, NO);
	CHECK(!MSG(BOOL, a->item, "isEnabled") && !mak4_menu_model_clear());
	MSG(void, styled, "release");
	MSG(void, first, "release");
	MSG(void, hidden, "release");
	MSG(void, last, "release");
}

static CTLineRef
ownership(void)
{
	void *inner;
	id model, released = nil, item, probe, one[1];
	CTLineRef held;

	inner = objc_autoreleasePoolPush();
	item = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
	            "initWithTitle:action:keyEquivalent:", id, STR("Held"),
	            SEL, (SEL)0, id, STR(""));
	objc_storeWeak(&released, item);
	one[0] = item;
	model = MSG(id, build(arr_of(one, 1)), "retain");
	held = (CTLineRef)CFRetain(mak4_menu_model_entry(model, 0)->line);
	MSG(void, item, "release");
	objc_autoreleasePoolPop(inner);
	probe = objc_loadWeakRetained(&released);
	CHECK(probe != nil);
	CFRelease(probe);
	MSG(void, model, "release");
	probe = objc_loadWeakRetained(&released);
	CHECK(probe == nil);
	objc_storeWeak(&released, nil);
	return held;
}

static id
firstcapture(id item, int first)
{
	if (seencount < sizeof(seen) / sizeof(*seen)) {
		seen[seencount].item = item;
		seen[seencount].first = first;
	}
	seencount++;
	return first ? STR("FirstFlag") : MSG(id, item, "title");
}

static void
hiddenfirst(void)
{
	id items[3], model;
	const struct Mak4MenuEntry *a, *b;
	unsigned long i;

	items[0] = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
	                "initWithTitle:action:keyEquivalent:", id,
	                STR("Hidden"), SEL, (SEL)0, id, STR(""));
	items[1] = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
	                "initWithTitle:action:keyEquivalent:", id,
	                STR("VisibleFirst"), SEL, (SEL)0, id, STR(""));
	items[2] = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
	                "initWithTitle:action:keyEquivalent:", id,
	                STR("VisibleSecond"), SEL, (SEL)0, id, STR(""));
	MSG1(void, items[0], "setHidden:", BOOL, YES);
	seencount = 0;
	model = mak4_menu_model_create(
		arr_of(items, 3), firstcapture,
		MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", double, 16.0),
		MSG(id, CLS("NSColor"), "grayColor"),
		MSG(id, CLS("NSColor"), "whiteColor"), 7, 40);
	CHECK(model && seencount == 2 && mak4_menu_model_count(model) == 2);
	CHECK(seen[0].item == items[1] && seen[0].first == 1);
	CHECK(seen[1].item == items[2] && seen[1].first == 0);
	a = mak4_menu_model_entry(model, 0);
	b = mak4_menu_model_entry(model, 1);
	CHECK(a->item == items[1] && b->item == items[2] &&
	      MSG1(BOOL, a->title, "isEqual:", id, STR("FirstFlag")) &&
	      MSG1(BOOL, b->title, "isEqual:", id, STR("VisibleSecond")));
	for (i = 0; i < 3; i++)
		MSG(void, items[i], "release");
}

int
main(void)
{
	void *pool;
	CTLineRef held;
	id empty;

	pool = objc_autoreleasePoolPush();
	geometry();
	hiddenfirst();
	held = ownership();
	failure();
	objc_autoreleasePoolPop(pool);
	CHECK(mak4_menu_model_clear() &&
	      CTLineGetTypographicBounds(held, NULL, NULL, NULL) > 0);
	CFRelease(held);
	CHECK(!mak4_menu_model_count(nil) && !mak4_menu_model_entry(nil, 0) &&
	      mak4_menu_model_end(nil, 7) == 7);
	pool = objc_autoreleasePoolPush();
	empty = build(arr_of(NULL, 0));
	CHECK(empty && !mak4_menu_model_count(empty) &&
	      mak4_menu_model_end(empty, 7) == 7);
	objc_autoreleasePoolPop(pool);
	CHECK(mak4_menu_model_clear());
	puts("PASS: menu model geometry, hidden items, panel text style, "
	     "immutable titles, live enabled state and retained line "
	     "lifetime");
	return 0;
}
