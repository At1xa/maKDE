#define TEST_APPKIT
#include "helpers.h"
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <stdint.h>

#include "../src/menubar/skylight-build.h"
#include "../src/menubar/spaces.h"
#include "check.h"

typedef CFArrayRef (*SpacesForWindowsFn)(uint32_t, uint32_t, CFArrayRef);
typedef int (*WindowTagsFn)(uint32_t, uint32_t, uint64_t *, int);
typedef uint32_t (*MainConnectionFn)(void);

static SpacesForWindowsFn spacesForWindows;
static WindowTagsFn windowTags;
static MainConnectionFn mainConnection;

static CFArrayRef
spacesOf(id window)
{
	id one[1], ids;

	one[0] = mak4_integer(MSG(long, window, "windowNumber"));
	ids = MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", const id *,
	           one, unsigned long, 1UL);
	return spacesForWindows(mainConnection(), 7, (CFArrayRef)ids);
}

static uint64_t
tagsOf(id window)
{
	uint64_t tags = 0;

	return windowTags(mainConnection(),
	                  (uint32_t)MSG(long, window, "windowNumber"), &tags,
	                  64) == 0 ?
	               tags :
	               0;
}

static id
hiddenPanel(void)
{
	id panel;

	panel = MSG4(id, MSG(id, CLS("NSPanel"), "alloc"),
	             "initWithContentRect:styleMask:backing:defer:", CGRect,
	             CGRectMake(0, 0, 6, 6), unsigned long, 128UL,
	             unsigned long, 2UL, BOOL, NO);
	MSG1(void, panel, "setReleasedWhenClosed:", BOOL, NO);
	return panel;
}

static void
binding(id source, const struct mak4_space_target *targets, size_t ntargets)
{
	id root = MSG(id, source, "contentView");
	long number = MSG(long, source, "windowNumber");
	int alwaysOnTarget = 1, neverAllSpaces = 1, sameWindow = 1;
	int neverFlattened = 1;
	unsigned long sticky = 1UL | 256UL;
	int round;
	size_t i;

	check_section("Moving one window between desktops");
	for (round = 0; round < 3; round++) {
		for (i = 0; i < ntargets; i++) {
			CFArrayRef spaces;
			unsigned long behavior;
			unsigned long long first = 0;

			mak4_space_bind(source, &targets[i]);
			spaces = spacesOf(source);
			if (spaces && CFArrayGetCount(spaces) == 1)
				first = MSG(
					unsigned long long,
					(id)CFArrayGetValueAtIndex(spaces, 0),
					"unsignedLongLongValue");
			if (!spaces || CFArrayGetCount(spaces) != 1 ||
			    first != targets[i].parent) {
				id desc = spaces ? MSG(id, (id)spaces,
				                       "description") :
				                   nil;

				alwaysOnTarget = 0;
				printf("        round %d: wanted desktop "
				       "%llu, got %s\n",
				       round, targets[i].parent,
				       desc ? MSG(const char *, desc,
				                  "UTF8String") :
				              "(null)");
			}
			if (spaces)
				CFRelease(spaces);
			behavior = MSG(unsigned long, source,
			               "collectionBehavior");
			if (!(behavior & 16UL) || (behavior & 4UL) ||
			    (behavior & sticky))
				neverAllSpaces = 0;
			if (!(tagsOf(source) & ((uint64_t)1 << 63)))
				neverFlattened = 0;
			if (MSG(long, source, "windowNumber") != number ||
			    MSG(id, source, "contentView") != root ||
			    MSG(BOOL, source, "isVisible"))
				sameWindow = 0;
		}
	}
	check_that(alwaysOnTarget,
	           "the window is on exactly its target desktop, every time");
	check_that(neverAllSpaces, "it never becomes an all-desktops window, "
	                           "and stays put in Mission Control");
	check_that(neverFlattened,
	           "it marks the window non-flattening so backdrop blur "
	           "persists across Mission Control");
	check_that(sameWindow,
	           "it stays the same hidden window with the same content");
}

int
main(void)
{
	struct mak4_space_target a[2] = { 0 }, b[2];
	struct mak4_space_target targets[64] = { 0 };
	struct mak4_space_target updated, stored, invalid = { 0 }, cur = { 0 };
	size_t ntargets, i;
	void *pool;
	id app, keys, source;
	unsigned long windows;
	CFArrayRef assigned;
	unsigned long long first = 0;
	int rc;

	a[0].display = a[1].display = 1;
	a[0].space = 2;
	a[1].space = 3;
	b[0] = a[0];
	b[1] = a[1];
	check_that(mak4_space_targets_equal(NULL, 0, NULL, 0),
	           "empty target lists match");
	check_that(!mak4_space_targets_equal(a, 2, b, 1),
	           "a removed desktop changes topology");
	b[0].parent = 50;
	b[0].fullscreen = 1;
	check_that(mak4_space_targets_equal(a, 2, b, 2),
	           "presentation changes preserve desktop identity");
	b[0].display++;
	check_that(!mak4_space_targets_equal(a, 2, b, 2),
	           "display identity matters");
	b[0] = a[1];
	b[1] = a[0];
	check_that(!mak4_space_targets_equal(a, 2, b, 2),
	           "desktop order matters");

	pool = objc_autoreleasePoolPush();
	test_app_init(1);
	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	spacesForWindows = (SpacesForWindowsFn)dlsym(
		RTLD_DEFAULT, "SLSCopySpacesForWindows");
	windowTags = (WindowTagsFn)dlsym(RTLD_DEFAULT, "SLSGetWindowTags");
	mainConnection =
		(MainConnectionFn)dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
	if (!mak4_skylight_build((void *)spacesForWindows) ||
	    !mak4_skylight_build((void *)windowTags)) {
		puts("SKIP: SkyLight is not the reverse-engineered build");
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	ntargets = mak4_space_targets(nil, targets, TEST_LEN(targets));
	if (!ntargets) {
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	keys = MSG(id, CLS("NSMutableSet"), "set");
	for (i = 0; i < ntargets; i++) {
		char k[48];

		mak4_space_key(&targets[i], k);
		MSG1(void, keys, "addObject:", id, STR(k));
	}
	check_equal_ull(mak4_count(keys), ntargets,
	                "every desktop has a distinct identity");

	source = hiddenPanel();
	windows = mak4_count(MSG(id, app, "windows"));
	binding(source, targets, ntargets);
	updated = targets[0];
	mak4_space_bind(source, &updated);
	updated.parent++;
	updated.fullscreen = !updated.fullscreen;
	mak4_space_bind(source, &updated);
	memset(&stored, 0, sizeof(stored));
	mak4_space_binding(source, &stored);
	check_equal_ull(stored.parent, updated.parent,
	                "unchanged output refreshes its managed parent");
	check_that(stored.fullscreen == updated.fullscreen,
	           "unchanged output refreshes fullscreen metadata");
	updated.display ^= 1;
	mak4_space_bind(source, &updated);
	assigned = spacesOf(source);
	if (assigned && CFArrayGetCount(assigned) == 1)
		first = MSG(unsigned long long,
		            (id)CFArrayGetValueAtIndex(assigned, 0),
		            "unsignedLongLongValue");
	check_that(
		assigned && CFArrayGetCount(assigned) == 1 &&
			first == targets[0].parent,
		"display identity change preserves the same Space assignment");
	if (assigned)
		CFRelease(assigned);
	mak4_space_bind(source, &targets[0]);
	memset(&stored, 0, sizeof(stored));
	mak4_space_binding(source, &stored);
	check_equal_ull(stored.parent, targets[0].parent,
	                "restoring the binding restores its managed parent");
	check_that(!mak4_space_bind(source, &invalid),
	           "missing target is rejected without rebinding");
	mak4_space_binding(source, &cur);
	check_equal_ull(cur.space, stored.space,
	                "invalid target preserves the binding");
	check_equal_ull(mak4_count(MSG(id, app, "windows")), windows,
	                "Space rebinding creates no capture windows");
	MSG(void, source, "close");
	MSG(void, source, "release");
	rc = check_finish("Per-desktop windows");
	objc_autoreleasePoolPop(pool);
	return rc;
}
