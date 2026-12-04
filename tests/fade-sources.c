#define TEST_FOUNDATION
#include <CoreGraphics/CoreGraphics.h>
#include <stdint.h>
#include "helpers.h"

#include "../src/panel/fade-sources.h"

struct fixture {
	unsigned queries;
	id inventory;
	id requested;
};

static CFArrayRef
fixture_snapshot(CFArrayRef windows, void *ctx)
{
	struct fixture *f = ctx;
	id copy;

	f->queries++;
	copy = windows ? MSG(id, (id)windows, "copy") : nil;
	mak4_assign(&f->requested, copy);
	if (copy)
		CFRelease(copy);
	return f->inventory ? (CFArrayRef)CFRetain(f->inventory) : NULL;
}

static id
num_u(unsigned v)
{
	return MSG1(id, CLS("NSNumber"),
	            "numberWithUnsignedInt:", unsigned int, v);
}

static id
num_ull(unsigned long long v)
{
	return MSG1(id, CLS("NSNumber"),
	            "numberWithUnsignedLongLong:", unsigned long long, v);
}

static id
arr_of(id *objs, unsigned long n)
{
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", const id *,
	            objs, unsigned long, n);
}

static id
win_info(unsigned wid, unsigned pid)
{
	id d = MSG(id, CLS("NSMutableDictionary"), "dictionary");

	MSG2(void, d, "setObject:forKey:", id, num_u(wid), id,
	     (id)kCGWindowNumber);
	MSG2(void, d, "setObject:forKey:", id, num_u(pid), id,
	     (id)kCGWindowOwnerPID);
	return d;
}

static id
item_wc(unsigned wid, unsigned ctx)
{
	id d = MSG(id, CLS("NSMutableDictionary"), "dictionary");

	mak4_put(d, "window", num_u(wid));
	mak4_put(d, "context", num_u(ctx));
	return d;
}

static id
surf1(unsigned pid, id *items, unsigned long n)
{
	id d = MSG(id, CLS("NSMutableDictionary"), "dictionary");

	MSG2(void, d, "setObject:forKey:", id, arr_of(items, n), id,
	     num_u(pid));
	return d;
}

static int
str_eq(id s, const char *want)
{
	return s && MSG1(BOOL, s, "isEqual:", id, STR(want));
}

int
main(void)
{
	struct fixture fx = { 0 };
	id sources, first, replacement, sorted, expect, it, bad, surf;
	id arr[5], exp[2], inv[4];
	unsigned i, queries;
	void *pool = objc_autoreleasePoolPush();

	sources = mak4_fade_sources_create();
	mak4_fade_sources_set_snapshot(sources, fixture_snapshot, &fx);

	arr[0] = item_wc(10, 1);
	arr[1] = item_wc(11, 2);
	mak4_put(arr[1], "raster", mak4_boolean(1));
	arr[2] = item_wc(12, 3);
	arr[3] = item_wc(10, 1);
	first = surf1(100, arr, 4);

	arr[0] = item_wc(13, 3);
	replacement = surf1(100, arr, 1);

	inv[0] = win_info(10, 100);
	inv[1] = win_info(11, 100);
	inv[2] = win_info(12, 200);
	inv[3] = win_info(13, 100);
	fx.inventory = arr_of(inv, 4);

	CHECK(mak4_fade_sources_update(sources, first));
	sorted = MSG1(id, fx.requested, "sortedArrayUsingSelector:", SEL,
	              sel_registerName("compare:"));
	exp[0] = num_u(10);
	exp[1] = num_u(12);
	expect = arr_of(exp, 2);
	CHECK(MSG1(BOOL, sorted, "isEqual:", id, expect));
	CHECK(str_eq(mak4_fade_sources_windows(sources, 7), "10 7\n"));
	CHECK(str_eq(mak4_fade_sources_windows(sources, 8), "10 8\n"));
	CHECK(str_eq(mak4_fade_sources_windows(sources, 0), ""));

	queries = fx.queries;
	CHECK(mak4_fade_sources_pending(sources) &&
	      mak4_fade_sources_update(sources, first) &&
	      fx.queries == queries);
	mak4_fade_sources_set_pending(sources, 0);
	for (i = 0; i < 100; i++)
		CHECK(!mak4_fade_sources_update(sources, first) &&
		      str_eq(mak4_fade_sources_windows(sources, 7), "10 7\n"));
	CHECK(fx.queries == queries);

	/* Changed pixels and geometry do not change transaction membership. */
	arr[0] = item_wc(10, 50);
	mak4_put(arr[0], "x", mak4_integer(900));
	arr[1] = item_wc(12, 3);
	mak4_fade_sources_update(sources, surf1(100, arr, 2));
	CHECK(fx.queries == queries);

	fx.inventory = nil;
	mak4_fade_sources_update(sources, replacement);
	CHECK(str_eq(mak4_fade_sources_windows(sources, 7), ""));

	inv[0] = win_info(13, 100);
	fx.inventory = arr_of(inv, 1);
	mak4_fade_sources_update(sources, replacement);
	CHECK(str_eq(mak4_fade_sources_windows(sources, 7), "13 7\n"));

	fx.inventory = MSG(id, CLS("NSArray"), "array");
	arr[0] = item_wc(14, 4);
	replacement = surf1(100, arr, 1);
	mak4_fade_sources_update(sources, replacement);
	CHECK(str_eq(mak4_fade_sources_windows(sources, 7), ""));

	inv[0] = win_info(14, 100);
	fx.inventory = arr_of(inv, 1);
	mak4_fade_sources_update(sources, replacement);
	CHECK(str_eq(mak4_fade_sources_windows(sources, 7), "14 7\n"));

	arr[0] = item_wc(13, 3);
	replacement = surf1(100, arr, 1);
	inv[0] = win_info(13, 100);
	fx.inventory = arr_of(inv, 1);
	mak4_fade_sources_update(sources, replacement);
	fx.inventory = nil;
	arr[0] = item_wc(13, 3);
	arr[1] = item_wc(14, 4);
	mak4_fade_sources_update(sources, surf1(100, arr, 2));
	CHECK(str_eq(mak4_fade_sources_windows(sources, 7), "13 7\n"));

	inv[0] = win_info(13, 200);
	fx.inventory = arr_of(inv, 1);
	mak4_fade_sources_update(sources, replacement);
	CHECK(str_eq(mak4_fade_sources_windows(sources, 7), ""));

	surf = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	arr[0] = item_wc(13, 1);
	MSG2(void, surf, "setObject:forKey:", id, arr_of(arr, 1), id,
	     num_u(100));
	arr[0] = item_wc(13, 2);
	MSG2(void, surf, "setObject:forKey:", id, arr_of(arr, 1), id,
	     num_u(200));
	mak4_fade_sources_update(sources, surf);
	CHECK(str_eq(mak4_fade_sources_windows(sources, 7), ""));

	it = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(it, "window", mak4_integer(-1));
	mak4_put(it, "context", num_u(1));
	arr[0] = it;

	it = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(it, "window", num_ull(0x100000000ULL));
	mak4_put(it, "context", num_u(1));
	arr[1] = it;

	it = item_wc(13, 2);
	mak4_put(it, "raster", STR("bad"));
	arr[2] = it;

	arr[3] = item_wc(13, 0);
	arr[4] = MSG(id, CLS("NSNull"), "null");
	bad = surf1(100, arr, 5);
	mak4_fade_sources_update(sources, bad);
	CHECK(str_eq(mak4_fade_sources_windows(sources, 7), ""));

	mak4_fade_sources_update(sources,
	                         MSG(id, CLS("NSDictionary"), "dictionary"));
	CHECK(str_eq(mak4_fade_sources_windows(sources, 7), ""));

	mak4_assign(&fx.requested, nil);
	objc_autoreleasePoolPop(pool);
	puts("PASS: hosted fade ownership, raster exclusion, unchanged "
	     "membership, snapshot failure and recovery, removal and identity "
	     "replacement");
	return 0;
}
