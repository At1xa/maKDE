#import <AppKit/AppKit.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/panel/presentation-cache.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

int
main(void)
{
	@autoreleasepool {
		struct mak4_task_frames frames = {0};
		struct mak4_task_frame_key key = {1, 2, 1, 32, 24, 2};
		struct mak4_clock_label clock = {0};
		CGColorSpaceRef space;
		CGContextRef context;
		CGImageRef source;
		NSImage *normal, *hover;
		NSString *label, *same;
		NSArray *items, *buttons;
		NSObject *a = [NSObject new], *b = [NSObject new];

		CHECK(!mak4_task_frames_match(&frames, &key));
		space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
		context = CGBitmapContextCreate(NULL, 64, 48, 8, 64 * 4,
		    space, kCGImageAlphaPremultipliedLast);
		CGColorSpaceRelease(space);
		CHECK(context);
		source = CGBitmapContextCreateImage(context);
		CGContextRelease(context);
		CHECK(source);
		CHECK(mak4_task_frames_set(&frames, &key, source, source));
		CGImageRelease(source);
		normal = mak4_task_frames_image(&frames, 0);
		hover = mak4_task_frames_image(&frames, 1);
		CHECK(normal && hover && mak4_task_frames_match(&frames, &key));
		key.theme = 2;
		CHECK(!mak4_task_frames_match(&frames, &key));
		CHECK(mak4_task_frames_set(&frames, &key,
		    frames.sources[0], frames.sources[1]));
		CHECK(normal == mak4_task_frames_image(&frames, 0));
		key.width = -1;
		CHECK(!mak4_task_frames_set(&frames, &key, NULL, NULL));
		CHECK(normal == mak4_task_frames_image(&frames, 0));
		key.width = 40;
		CHECK(mak4_task_frames_set(&frames, &key,
		    frames.sources[0], frames.sources[1]));
		CHECK(normal != mak4_task_frames_image(&frames, 0));
		CHECK(mak4_task_frames_match(&frames, &key));
		key.scale = 1;
		CHECK(!mak4_task_frames_match(&frames, &key));
		key.scale = 2;
		key.state = 3;
		CHECK(!mak4_task_frames_match(&frames, &key));
		key.state = 2;
		key.top = 0;
		CHECK(!mak4_task_frames_match(&frames, &key));
		mak4_task_frames_clear(&frames);
		mak4_task_frames_clear(&frames);
		CHECK(normal.size.width == 32 && hover.size.height == 24);
		CHECK(mak4_task_frames_set(&frames, &key, NULL, NULL));
		CHECK(mak4_task_frames_match(&frames, &key));
		CHECK(!mak4_task_frames_image(&frames, 0));
		mak4_task_frames_clear(&frames);

		label = mak4_panel_clock_label(&clock, CFSTR("date"),
		    CFSTR("time"));
		same = mak4_panel_clock_label(&clock, CFSTR("date"),
		    (__bridge CFStringRef)[@"ti" stringByAppendingString:@"me"]);
		CHECK(label == same && [label isEqual:@"date time"]);
		CHECK([mak4_panel_clock_label(&clock, NULL, NULL)
		    isEqual:@" "]);
		mak4_panel_clock_label_clear(&clock);
		mak4_panel_clock_label_clear(&clock);
		CHECK([label isEqual:@"date time"]);
		CHECK([mak4_panel_clock_label(&clock, CFSTR("new"),
		    CFSTR("value")) isEqual:@"new value"]);
		mak4_panel_clock_label_clear(&clock);

		items = @[@{@"id":@"b"}, @{@"id":@"gone"}, @{@"id":@"a"}];
		buttons = mak4_task_button_array(items, @{@"a":a, @"b":b});
		CHECK(([buttons isEqual:@[b, a]]));
		CHECK(!mak4_task_button_array(@[], @{}).count);
		struct mak4_task_counts counts = mak4_task_count_items(@[
		    @{@"bundleIdentifier":@"com.apple.finder"},
		    @{@"bundleIdentifier":@"other"}, @{@"role":@"spacer"}]);
		CHECK(counts.launcher && counts.tasks == 2);
		counts = mak4_task_count_items(@[]);
		CHECK(!counts.launcher && !counts.tasks);
		puts("PASS: frame identity, retained lifetime, invalid-update"
		    " recovery, scale/state/theme changes, clock values and AX order");
	}
	return 0;
}
