#define TEST_APPKIT
#include "helpers.h"
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <math.h>
#include <unistd.h>

#include "../src/menubar/skylight-build.h"
#include "../src/menubar/window-coverage.h"

static int
reference(NSDictionary *info, NSRect region, double primary_height)
{
	CGRect bounds = CGRectNull;
	NSRect frame;

	if (NSIsEmptyRect(region) ||
	    [info[(__bridge id)kCGWindowLayer] intValue] != 0 ||
	    [info[(__bridge id)kCGWindowAlpha] doubleValue] <= 0)
		return 0;
	if (!CGRectMakeWithDictionaryRepresentation(
	    (__bridge CFDictionaryRef)info[(__bridge id)kCGWindowBounds],
	    &bounds))
		return 0;
	frame = NSMakeRect(bounds.origin.x,
	    primary_height - bounds.origin.y - bounds.size.height,
	    bounds.size.width, bounds.size.height);
	return NSIntersectsRect(frame, region);
}

int
main(void)
{
	@autoreleasepool {
		NSRect rects[] = {
			{ {0, 0}, {1440, 900} },
			{ {0, 875}, {1440, 24} },
			{ {-800, -40}, {400, 600} },
			{ {10, 0}, {20, 875} },
			{ {0, 899}, {1440, 1} },
			{ {0, 0}, {0, 0} },
			{ {0, 0}, {-40, 80} },
			{ {0, 0}, {40, -80} }
		};
		NSArray *layers = @[@0, @1, @24, @(-1), @0.5, @(-0.5), @NO];
		NSArray *alphas = @[@0, @1, @(-1), @0.5, @(NAN), @YES];
		double heights[] = {-1080, 0, 900, 1080};
		NSDictionary *info;
		NSArray *list, *live;
		unsigned i, j, h, checks = 0;
		int expected;
		CGRect screen = CGRectMake(-100, -200, 800, 600);

		CHECK(CGRectEqualToRect(mak4_coverage_region(
		    CGRectMake(-100, 376, 800, 24), screen, "top", 1),
		    CGRectMake(-100, 375, 800, 24)));
		CHECK(CGRectEqualToRect(mak4_coverage_region(
		    CGRectMake(-100, -200, 800, 24), screen, "bottom", 1),
		    CGRectMake(-100, -199, 800, 24)));
		CHECK(CGRectEqualToRect(mak4_coverage_region(
		    CGRectMake(1000, 1000, 20, 20), screen, NULL, 1), CGRectZero));

		for (NSNumber *layer in layers) for (NSNumber *alpha in alphas)
		for (i = 0; i < sizeof(rects) / sizeof(*rects); i++) {
			info = @{
			    (__bridge id)kCGWindowLayer: layer,
			    (__bridge id)kCGWindowAlpha: alpha,
			    (__bridge id)kCGWindowBounds: CFBridgingRelease(
			    CGRectCreateDictionaryRepresentation(
			    NSRectToCGRect(rects[i])))
			};
			list = @[info];
			for (h = 0; h < sizeof(heights) / sizeof(*heights); h++)
			for (j = 0; j < sizeof(rects) / sizeof(*rects); j++) {
				expected = reference(info, rects[j], heights[h]);
				CHECK(mak4_window_covers((__bridge CFDictionaryRef)info,
				    NSRectToCGRect(rects[j]), heights[h]) == expected);
				CHECK(mak4_windows_cover((__bridge CFArrayRef)list,
				    NSRectToCGRect(rects[j]), heights[h]) == expected);
				++checks;
			}
		}
		CHECK(!mak4_windows_cover(NULL, CGRectMake(0, 0, 10, 10), 900));
		CHECK(!mak4_coverage_needed(NULL));
		CHECK(mak4_coverage_needed((__bridge CFDictionaryRef)@{}));
		CHECK(mak4_coverage_needed((__bridge CFDictionaryRef)
		    @{@"opacityMode": @"adaptive"}));
		for (NSDictionary *configuration in @[
		    @{@"panelCovered": @NO}, @{@"panelCovered": @YES},
		    @{@"opacityMode": @"opaque"}, @{@"opacityMode": @"translucent"}]) {
			CHECK(!mak4_coverage_needed((__bridge CFDictionaryRef)configuration));
			CHECK(!mak4_background_coverage((__bridge CFDictionaryRef)configuration));
		}
		CHECK(!mak4_window_covers((__bridge CFDictionaryRef)@{},
		    CGRectMake(0, 0, 10, 10), 900));
		test_app_init(0);
		CHECK(!mak4_coverage_owner_eligible(0));
		CHECK(!mak4_coverage_owner_eligible(-1));
		CHECK(!mak4_coverage_owner_eligible(getpid()));
		for (NSRunningApplication *app in NSWorkspace.sharedWorkspace.runningApplications) {
			pid_t pid = app.processIdentifier;
			int want = pid > 0 && pid != getpid() &&
			    app.activationPolicy == NSApplicationActivationPolicyRegular &&
			    !app.isHidden;
			CHECK(mak4_coverage_owner_eligible(pid) == want);
		}
		CHECK(!mak4_space_coverage_windows(0));
		{
			typedef uint32_t (*ConnFn)(void);
			typedef CFArrayRef (*SpacesFn)(uint32_t);
			ConnFn conn = (ConnFn)dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
			SpacesFn spaces = (SpacesFn)dlsym(RTLD_DEFAULT,
			    "SLSCopyManagedDisplaySpaces");
			if (mak4_skylight_build((void *)conn) &&
			    mak4_skylight_build((void *)spaces)) {
				NSArray *displays = CFBridgingRelease(spaces(conn()));
				uint64_t sid = 0;
				for (NSDictionary *d in displays) {
					NSNumber *n = d[@"Current Space"][@"id64"];
					if (n.unsignedLongLongValue) {
						sid = n.unsignedLongLongValue;
						break;
					}
				}
				if (sid) {
					NSArray *sw = CFBridgingRelease(
					    mak4_space_coverage_windows(sid));
					CHECK(sw != nil);
					for (id entry in sw)
						CHECK([entry isKindOfClass:NSDictionary.class] &&
						    entry[(id)kCGWindowNumber] != nil);
				}
			}
		}
		live = CFBridgingRelease(mak4_coverage_windows());
		CHECK(live.count);
		for (info in live)
		for (h = 0; h < sizeof(heights) / sizeof(*heights); h++)
		for (j = 0; j < sizeof(rects) / sizeof(*rects); j++)
			CHECK(mak4_window_covers((__bridge CFDictionaryRef)info,
			    NSRectToCGRect(rects[j]), heights[h]) ==
			    reference(info, rects[j], heights[h]));
		printf("PASS: %u coverage comparisons against Cocoa, "
		    "including boundaries, negative/empty geometry and numeric types\n",
		    checks);
	}
	return 0;
}
