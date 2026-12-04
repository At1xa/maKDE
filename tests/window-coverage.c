#define TEST_APPKIT
#include "helpers.h"
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <math.h>
#include <stdint.h>

#include "../src/menubar/skylight-build.h"
#include "../src/menubar/window-coverage.h"

typedef uint32_t (*ConnFn)(void);
typedef CFArrayRef (*SpacesFn)(uint32_t);

static int
ns_empty_rect(CGRect r)
{
	return r.size.width <= 0 || r.size.height <= 0;
}

static int
ns_intersects_rect(CGRect a, CGRect b)
{
	if (ns_empty_rect(a) || ns_empty_rect(b))
		return 0;
	return a.origin.x < b.origin.x + b.size.width &&
	       b.origin.x < a.origin.x + a.size.width &&
	       a.origin.y < b.origin.y + b.size.height &&
	       b.origin.y < a.origin.y + a.size.height;
}

static int
reference(id info, CGRect region, double primary_height)
{
	CGRect bounds = CGRectNull;
	CGRect frame;
	id layer, alpha, bdict;

	layer = mak4_get_key(info, kCGWindowLayer);
	alpha = mak4_get_key(info, kCGWindowAlpha);
	bdict = mak4_get_key(info, kCGWindowBounds);
	if (ns_empty_rect(region) ||
	    (layer ? MSG(int, layer, "intValue") : 0) != 0 ||
	    mak4_double(alpha) <= 0)
		return 0;
	if (!bdict || !CGRectMakeWithDictionaryRepresentation(
			      (CFDictionaryRef)bdict, &bounds))
		return 0;
	frame = CGRectMake(bounds.origin.x,
	                   primary_height - bounds.origin.y -
	                           bounds.size.height,
	                   bounds.size.width, bounds.size.height);
	return ns_intersects_rect(frame, region);
}

static id
dict_of(const id *keys, const id *vals, unsigned long count)
{
	return MSG3(id, CLS("NSDictionary"),
	            "dictionaryWithObjects:forKeys:count:", const id *, vals,
	            const id *, keys, unsigned long, count);
}

static id
dict_one(const char *k, id v)
{
	id keys[1], vals[1];

	keys[0] = STR(k);
	vals[0] = v;
	return dict_of(keys, vals, 1);
}

int
main(void)
{
	static const CGRect rects[] = {
		{ { 0, 0 }, { 1440, 900 } },     { { 0, 875 }, { 1440, 24 } },
		{ { -800, -40 }, { 400, 600 } }, { { 10, 0 }, { 20, 875 } },
		{ { 0, 899 }, { 1440, 1 } },     { { 0, 0 }, { 0, 0 } },
		{ { 0, 0 }, { -40, 80 } },       { { 0, 0 }, { 40, -80 } }
	};
	static const double heights[] = { -1080, 0, 900, 1080 };
	void *pool, *inner;
	id layers[7], alphas[6], configs[4];
	id empty_dict, adaptive_dict, ws, apps, info, list;
	CFArrayRef live;
	CFIndex idx, nlive;
	unsigned li, ai, i, j, h, checks = 0;
	int expected;
	CGRect screen = CGRectMake(-100, -200, 800, 600);
	ConnFn conn;
	SpacesFn spaces;

	pool = objc_autoreleasePoolPush();
	layers[0] = mak4_integer(0);
	layers[1] = mak4_integer(1);
	layers[2] = mak4_integer(24);
	layers[3] = mak4_integer(-1);
	layers[4] = mak4_number(0.5);
	layers[5] = mak4_number(-0.5);
	layers[6] = mak4_boolean(0);

	alphas[0] = mak4_integer(0);
	alphas[1] = mak4_integer(1);
	alphas[2] = mak4_integer(-1);
	alphas[3] = mak4_number(0.5);
	alphas[4] = mak4_number(NAN);
	alphas[5] = mak4_boolean(1);

	CHECK(CGRectEqualToRect(
		mak4_coverage_region(CGRectMake(-100, 376, 800, 24), screen,
		                     "top", 1),
		CGRectMake(-100, 375, 800, 24)));
	CHECK(CGRectEqualToRect(
		mak4_coverage_region(CGRectMake(-100, -200, 800, 24), screen,
		                     "bottom", 1),
		CGRectMake(-100, -199, 800, 24)));
	CHECK(CGRectEqualToRect(
		mak4_coverage_region(CGRectMake(1000, 1000, 20, 20), screen,
		                     NULL, 1),
		CGRectZero));

	for (li = 0; li < TEST_LEN(layers); li++)
		for (ai = 0; ai < TEST_LEN(alphas); ai++)
			for (i = 0; i < TEST_LEN(rects); i++) {
				CFDictionaryRef bdict;
				id ks[3], vs[3], items[1];

				inner = objc_autoreleasePoolPush();
				bdict = CGRectCreateDictionaryRepresentation(
					rects[i]);
				ks[0] = (id)kCGWindowLayer;
				ks[1] = (id)kCGWindowAlpha;
				ks[2] = (id)kCGWindowBounds;
				vs[0] = layers[li];
				vs[1] = alphas[ai];
				vs[2] = (id)bdict;
				info = dict_of(ks, vs, 3);
				CFRelease(bdict);
				items[0] = info;
				list = MSG2(
					id, CLS("NSArray"),
					"arrayWithObjects:count:", const id *,
					items, unsigned long, 1UL);
				for (h = 0; h < TEST_LEN(heights); h++)
					for (j = 0; j < TEST_LEN(rects); j++) {
						expected = reference(
							info, rects[j],
							heights[h]);
						CHECK(mak4_window_covers(
							      (CFDictionaryRef)
								      info,
							      rects[j],
							      heights[h]) ==
						      expected);
						CHECK(mak4_windows_cover(
							      (CFArrayRef)list,
							      rects[j],
							      heights[h]) ==
						      expected);
						++checks;
					}
				objc_autoreleasePoolPop(inner);
			}

	CHECK(!mak4_windows_cover(NULL, CGRectMake(0, 0, 10, 10), 900));
	CHECK(!mak4_coverage_needed(NULL));
	empty_dict = dict_of(NULL, NULL, 0);
	CHECK(mak4_coverage_needed((CFDictionaryRef)empty_dict));
	adaptive_dict = dict_one("opacityMode", STR("adaptive"));
	CHECK(mak4_coverage_needed((CFDictionaryRef)adaptive_dict));

	configs[0] = dict_one("panelCovered", mak4_boolean(0));
	configs[1] = dict_one("panelCovered", mak4_boolean(1));
	configs[2] = dict_one("opacityMode", STR("opaque"));
	configs[3] = dict_one("opacityMode", STR("translucent"));
	for (i = 0; i < TEST_LEN(configs); i++) {
		CHECK(!mak4_coverage_needed((CFDictionaryRef)configs[i]));
		CHECK(!mak4_background_coverage((CFDictionaryRef)configs[i]));
	}
	CHECK(!mak4_window_covers((CFDictionaryRef)empty_dict,
	                          CGRectMake(0, 0, 10, 10), 900));

	test_app_init(0);
	CHECK(!mak4_coverage_owner_eligible(0));
	CHECK(!mak4_coverage_owner_eligible(-1));
	CHECK(!mak4_coverage_owner_eligible(getpid()));
	ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	apps = MSG(id, ws, "runningApplications");
	for (i = 0; i < mak4_count(apps); i++) {
		id app = mak4_at(apps, i);
		pid_t pid = MSG(int, app, "processIdentifier");
		int want = pid > 0 && pid != getpid() &&
		           MSG(long, app, "activationPolicy") == 0 &&
		           !MSG(BOOL, app, "isHidden");

		CHECK(mak4_coverage_owner_eligible(pid) == want);
	}
	CHECK(!mak4_space_coverage_windows(0));

	conn = (ConnFn)dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
	spaces = (SpacesFn)dlsym(RTLD_DEFAULT, "SLSCopyManagedDisplaySpaces");
	if (mak4_skylight_build((void *)conn) &&
	    mak4_skylight_build((void *)spaces)) {
		CFArrayRef displays = spaces(conn());
		uint64_t sid = 0;
		CFIndex di, nd;

		if (displays) {
			nd = CFArrayGetCount(displays);
			for (di = 0; di < nd; di++) {
				id d = (id)CFArrayGetValueAtIndex(displays,
				                                  di);
				id cur = mak4_get(d, "Current Space");
				id n = mak4_get(cur, "id64");
				unsigned long long val =
					n ? MSG(unsigned long long, n,
					        "unsignedLongLongValue") :
					    0;

				if (val) {
					sid = val;
					break;
				}
			}
			CFRelease(displays);
		}
		if (sid) {
			CFArrayRef sw = mak4_space_coverage_windows(sid);
			CFIndex si, nsw;

			CHECK(sw != NULL);
			nsw = CFArrayGetCount(sw);
			for (si = 0; si < nsw; si++) {
				id entry = (id)CFArrayGetValueAtIndex(sw, si);

				CHECK(mak4_kind(entry, "NSDictionary") &&
				      mak4_get_key(entry, kCGWindowNumber) !=
				              nil);
			}
			CFRelease(sw);
		}
	}

	live = mak4_coverage_windows();
	CHECK(live && CFArrayGetCount(live));
	nlive = CFArrayGetCount(live);
	for (idx = 0; idx < nlive; idx++) {
		info = (id)CFArrayGetValueAtIndex(live, idx);
		for (h = 0; h < TEST_LEN(heights); h++)
			for (j = 0; j < TEST_LEN(rects); j++)
				CHECK(mak4_window_covers((CFDictionaryRef)info,
				                         rects[j],
				                         heights[h]) ==
				      reference(info, rects[j], heights[h]));
	}
	CFRelease(live);
	printf("PASS: %u coverage comparisons against Cocoa, "
	       "including boundaries, negative/empty geometry and numeric "
	       "types\n",
	       checks);
	objc_autoreleasePoolPop(pool);
	return 0;
}
