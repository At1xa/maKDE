#define TEST_APPKIT
#include "helpers.h"
#include <dlfcn.h>
#include <mach-o/loader.h>

#include "../src/objc.h"
#include "../src/menubar/skylight-build.h"
#include "../src/menubar/spaces.h"
#include "check.h"

typedef CFArrayRef (*SpacesForWindowsFn)(uint32_t, uint32_t, CFArrayRef);
typedef int (*WindowTagsFn)(uint32_t, uint32_t, uint64_t *, int);
typedef uint32_t (*MainConnectionFn)(void);
static SpacesForWindowsFn spacesForWindows;
static WindowTagsFn windowTags;
static MainConnectionFn mainConnection;

static NSArray<NSNumber *> *
spacesOf(NSWindow *window)
{
	NSArray *ids = @[@(window.windowNumber)];
	return CFBridgingRelease(spacesForWindows(mainConnection(), 7, (__bridge CFArrayRef)ids));
}

static uint64_t
tagsOf(NSWindow *window)
{
	uint64_t tags = 0;
	return windowTags(mainConnection(), (uint32_t)window.windowNumber, &tags, 64) == 0 ? tags : 0;
}

static NSPanel *
hiddenPanel(void)
{
	NSPanel *panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 6, 6)
	    styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
	    backing:NSBackingStoreBuffered defer:NO];
	panel.releasedWhenClosed = NO;
	return panel;
}

static void
binding(NSPanel *source, const struct mak4_space_target *targets, size_t ntargets)
{
	NSView *root = source.contentView;
	NSInteger number = source.windowNumber;
	int alwaysOnTarget = 1, neverAllSpaces = 1, sameWindow = 1, neverFlattened = 1;
	NSWindowCollectionBehavior sticky = NSWindowCollectionBehaviorCanJoinAllSpaces |
	    NSWindowCollectionBehaviorFullScreenAuxiliary;

	check_section("Moving one window between desktops");
	for (int round = 0; round < 3; round++) {
		for (size_t i = 0; i < ntargets; i++) {
			NSArray *spaces;

			mak4_space_bind(source, &targets[i]);
			spaces = spacesOf(source);
			if (spaces.count != 1 || [spaces.firstObject unsignedLongLongValue] != targets[i].parent) {
				alwaysOnTarget = 0;
				printf("        round %d: wanted desktop %llu, got %s\n",
				    round, targets[i].parent, spaces.description.UTF8String);
			}
			if (!(source.collectionBehavior & NSWindowCollectionBehaviorStationary) ||
			    (source.collectionBehavior & NSWindowCollectionBehaviorManaged) ||
			    (source.collectionBehavior & sticky))
				neverAllSpaces = 0;
			if (!(tagsOf(source) & ((uint64_t)1 << 63)))
				neverFlattened = 0;
			if (source.windowNumber != number || source.contentView != root || source.visible)
				sameWindow = 0;
		}
	}
	check_that(alwaysOnTarget, "the window is on exactly its target desktop, every time");
	check_that(neverAllSpaces, "it never becomes an all-desktops window, and stays put in Mission Control");
	check_that(neverFlattened, "it marks the window non-flattening so backdrop blur persists across Mission Control");
	check_that(sameWindow, "it stays the same hidden window with the same content");
}

int
main(void)
{
	struct mak4_space_target a[2] = {0}, b[2];

	a[0].display = a[1].display = 1;
	a[0].space = 2; a[1].space = 3;
	b[0] = a[0]; b[1] = a[1];
	check_that(mak4_space_targets_equal(NULL, 0, NULL, 0), "empty target lists match");
	check_that(!mak4_space_targets_equal(a, 2, b, 1), "a removed desktop changes topology");
	b[0].parent = 50; b[0].fullscreen = 1;
	check_that(mak4_space_targets_equal(a, 2, b, 2), "presentation changes preserve desktop identity");
	b[0].display++;
	check_that(!mak4_space_targets_equal(a, 2, b, 2), "display identity matters");
	b[0] = a[1]; b[1] = a[0];
	check_that(!mak4_space_targets_equal(a, 2, b, 2), "desktop order matters");

	@autoreleasepool {
		struct mak4_space_target targets[64] = {0}, updated, stored, invalid = {0}, cur = {0};
		size_t ntargets;
		NSMutableSet<NSString *> *keys;
		NSPanel *source;
		NSUInteger windows;
		NSArray *assigned;

		test_app_init(1);
		spacesForWindows = (SpacesForWindowsFn)dlsym(RTLD_DEFAULT, "SLSCopySpacesForWindows");
		windowTags = (WindowTagsFn)dlsym(RTLD_DEFAULT, "SLSGetWindowTags");
		mainConnection = (MainConnectionFn)dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
		if (!mak4_skylight_build((void *)spacesForWindows) ||
		    !mak4_skylight_build((void *)windowTags)) {
			puts("SKIP: SkyLight is not the reverse-engineered build");
			return 2;
		}
		ntargets = mak4_space_targets(nil, targets, TEST_LEN(targets));
		if (!ntargets) return 2;
		keys = [NSMutableSet set];
		for (size_t i = 0; i < ntargets; i++) {
			char k[48];
			mak4_space_key(&targets[i], k);
			[keys addObject:@(k)];
		}
		check_equal_ull(keys.count, ntargets, "every desktop has a distinct identity");

		source = hiddenPanel();
		windows = NSApp.windows.count;
		binding(source, targets, ntargets);
		updated = targets[0];
		mak4_space_bind(source, &updated);
		updated.parent++; updated.fullscreen = !updated.fullscreen;
		mak4_space_bind(source, &updated);
		memset(&stored, 0, sizeof(stored));
		mak4_space_binding(source, &stored);
		check_equal_ull(stored.parent, updated.parent, "unchanged output refreshes its managed parent");
		check_that(stored.fullscreen == updated.fullscreen, "unchanged output refreshes fullscreen metadata");
		updated.display ^= 1;
		mak4_space_bind(source, &updated);
		assigned = spacesOf(source);
		check_that(assigned.count == 1 && [assigned.firstObject unsignedLongLongValue] == targets[0].parent,
		    "display identity change preserves the same Space assignment");
		mak4_space_bind(source, &targets[0]);
		memset(&stored, 0, sizeof(stored));
		mak4_space_binding(source, &stored);
		check_equal_ull(stored.parent, targets[0].parent, "restoring the binding restores its managed parent");
		check_that(!mak4_space_bind(source, &invalid), "missing target is rejected without rebinding");
		mak4_space_binding(source, &cur);
		check_equal_ull(cur.space, stored.space, "invalid target preserves the binding");
		check_equal_ull(NSApp.windows.count, windows, "Space rebinding creates no capture windows");
		[source close];
		return check_finish("Per-desktop windows");
	}
}
