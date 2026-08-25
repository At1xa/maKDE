#import <Foundation/Foundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned allocations;
static int refuse;

static void *
resize(void *value, size_t bytes)
{
	++allocations;
	return refuse ? NULL : realloc(value, bytes);
}

#define realloc resize
#include "../src/menubar/menu-window-set.c"
#undef realloc

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

static unsigned requests;
static int fail;
static uint32_t last[32], last_count;

static int
request(uint32_t connection, const uint32_t *ids, uint32_t count)
{
	CHECK(connection == 17 && count <= 32);
	CHECK(count ? ids != NULL : ids == NULL);
	++requests;
	if (fail)
		return 1;
	last_count = count;
	if (count)
		memcpy(last, ids, count * sizeof(*ids));
	return 0;
}

static NSDictionary *
window(NSNumber *identity, NSString *name, NSNumber *layer, NSNumber *visible)
{
	return @{
	    (__bridge id)kCGWindowNumber: identity,
	    (__bridge id)kCGWindowName: name,
	    (__bridge id)kCGWindowLayer: layer,
	    (__bridge id)kCGWindowIsOnscreen: visible
	};
}

int
main(void)
{
	@autoreleasepool {
		struct mak4_menu_window_set windows = {0};
		NSMutableString *name = [NSMutableString stringWithString:@"Menu"];
		NSArray *snapshot, *changed;
		NSMutableArray *many = [NSMutableArray new];
		NSDictionary *visible;
		uint32_t extra[3];
		unsigned i, before;

		[name appendString:@"bar"];
		snapshot = @[
		    window(@(UINT32_MAX), name, @24, @NO),
		    window(@2, @"Menubar", @24, @YES),
		    window(@2, @"Menubar", @24, @YES),
		    window(@3, @"ordinary", @0, @YES),
		    window(@4, @"Menubar", @0, @YES),
		    window(@0, @"Menubar", @24, @YES),
		    window(@(UINT64_MAX), @"Menubar", @24, @YES)
		];
		CHECK(mak4_menu_windows_refresh(&windows,
		    (__bridge CFArrayRef)snapshot, 17, request) == 1);
		CHECK(requests == 1 && last_count == 2 && last[0] == 2);
		CHECK(last[1] == UINT32_MAX && windows.count == 2);
		CHECK(mak4_menu_windows_contains(&windows, UINT32_MAX));
		CHECK(!mak4_menu_windows_contains(&windows, 3));
		CHECK(mak4_menu_windows_refresh(&windows,
		    (__bridge CFArrayRef)snapshot, 17, request) == 0);
		before = allocations;
		for (i = 0; i < 1000; i++)
			CHECK(mak4_menu_windows_refresh(&windows,
			    (__bridge CFArrayRef)snapshot, 17, request) == 0);
		CHECK(allocations == before && requests == 1);
		CHECK(mak4_menu_windows_refresh(&windows, NULL, 17, request) < 0);
		CHECK(windows.count == 2 && requests == 1);
		changed = @[window(@5, @"Menubar", @24, @YES)];
		fail = 1;
		CHECK(mak4_menu_windows_refresh(&windows,
		    (__bridge CFArrayRef)changed, 17, request) < 0);
		CHECK(windows.count == 2 && requests == 2);
		CHECK(mak4_menu_windows_contains(&windows, UINT32_MAX));
		fail = 0;
		CHECK(mak4_menu_windows_refresh(&windows,
		    (__bridge CFArrayRef)changed, 17, request) == 1);
		CHECK(last_count == 1 && last[0] == 5 && requests == 3);
		for (i = 10; i < 20; i++)
			[many addObject:window(@(i), name, @24, @NO)];
		refuse = 1;
		CHECK(mak4_menu_windows_refresh(&windows,
		    (__bridge CFArrayRef)many, 17, request) < 0);
		CHECK(windows.count == 1 && requests == 3);
		CHECK(mak4_menu_windows_contains(&windows, 5));
		refuse = 0;
		CHECK(mak4_menu_windows_refresh(&windows,
		    (__bridge CFArrayRef)many, 17, request) == 1);
		CHECK(last_count == 10 && windows.count == 10);
		visible = (__bridge NSDictionary *)mak4_menu_window_visible(
		    (__bridge CFArrayRef)snapshot, 2);
		CHECK(visible == snapshot[1]);
		CHECK(!mak4_menu_window_visible((__bridge CFArrayRef)snapshot,
		    UINT32_MAX));
		CHECK(!mak4_menu_window_visible(NULL, 2));
		extra[0] = 30, extra[1] = 12, extra[2] = 30;
		CHECK(mak4_menu_windows_extra(&windows, extra, 3, 17,
		    request) == 1);
		CHECK(last_count == 11 && last[1] == 11 && last[2] == 12);
		CHECK(last[3] == 13 && last[10] == 30);
		CHECK(mak4_menu_windows_extra_contains(&windows, 30));
		CHECK(!mak4_menu_windows_contains(&windows, 30));
		CHECK(!mak4_menu_windows_extra_contains(&windows, 11));
		before = requests;
		CHECK(mak4_menu_windows_extra(&windows, extra, 3, 17,
		    request) == 0);
		CHECK(requests == before);
		fail = 1;
		CHECK(mak4_menu_windows_extra(&windows, extra, 1, 17,
		    request) < 0);
		CHECK(windows.extra_count == 2);
		fail = 0;
		CHECK(mak4_menu_windows_refresh(&windows,
		    (__bridge CFArrayRef)@[], 17, request) == 1);
		CHECK(last_count == 2 && last[0] == 12 && last[1] == 30);
		CHECK(windows.count == 0);
		CHECK(mak4_menu_windows_extra(&windows, NULL, 0, 17,
		    request) == 1);
		CHECK(last_count == 0);
		before = requests;
		mak4_menu_windows_stop(&windows, 17, request);
		CHECK(requests == before + 1 && !windows.ids && !windows.scratch);
		mak4_menu_windows_stop(&windows, 17, request);
		CHECK(requests == before + 1);
		CHECK(mak4_menu_windows_refresh(&windows,
		    (__bridge CFArrayRef)snapshot, 17, request) == 1);
		mak4_menu_windows_stop(&windows, 17, request);
		puts("PASS: sorted/deduplicated native IDs, off-screen discovery, "
		    "1000 buffer-reusing refreshes, extra windows requested "
		    "with them, failure recovery and restart");
	}
	return 0;
}
