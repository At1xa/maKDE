#define TEST_APPKIT
#include <stdint.h>
#include "helpers.h"

#include "../src/panel/presentation-cache.h"

static id
dict1(const char *k, id v)
{
	id d = MSG(id, CLS("NSMutableDictionary"), "dictionary");

	mak4_put(d, k, v);
	return d;
}

static id
arr_of(id *objs, unsigned long n)
{
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", const id *,
	            objs, unsigned long, n);
}

int
main(void)
{
	struct mak4_task_frames frames = { 0 };
	struct mak4_task_frame_key key = { 1, 2, 1, 32, 24, 2 };
	struct mak4_clock_label clock = { 0 };
	struct mak4_task_counts counts;
	CGColorSpaceRef space;
	CGContextRef context;
	CGImageRef source;
	id normal, hover, label, same, items, buttons, expected, map;
	id a, b, list[3], exp[2], empty, t;
	void *pool = objc_autoreleasePoolPush();

	a = MSG(id, MSG(id, CLS("NSObject"), "new"), "autorelease");
	b = MSG(id, MSG(id, CLS("NSObject"), "new"), "autorelease");

	CHECK(!mak4_task_frames_match(&frames, &key));
	space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	context = CGBitmapContextCreate(NULL, 64, 48, 8, 64 * 4, space,
	                                kCGImageAlphaPremultipliedLast);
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
	CFRetain(normal);
	CFRetain(hover);
	key.theme = 2;
	CHECK(!mak4_task_frames_match(&frames, &key));
	CHECK(mak4_task_frames_set(&frames, &key, frames.sources[0],
	                           frames.sources[1]));
	CHECK(normal == mak4_task_frames_image(&frames, 0));
	key.width = -1;
	CHECK(!mak4_task_frames_set(&frames, &key, NULL, NULL));
	CHECK(normal == mak4_task_frames_image(&frames, 0));
	key.width = 40;
	CHECK(mak4_task_frames_set(&frames, &key, frames.sources[0],
	                           frames.sources[1]));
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
	CHECK(MSG(CGSize, normal, "size").width == 32 &&
	      MSG(CGSize, hover, "size").height == 24);
	CFRelease(normal);
	CFRelease(hover);
	CHECK(mak4_task_frames_set(&frames, &key, NULL, NULL));
	CHECK(mak4_task_frames_match(&frames, &key));
	CHECK(!mak4_task_frames_image(&frames, 0));
	mak4_task_frames_clear(&frames);

	label = mak4_panel_clock_label(&clock, CFSTR("date"), CFSTR("time"));
	t = MSG1(id, STR("ti"), "stringByAppendingString:", id, STR("me"));
	same = mak4_panel_clock_label(&clock, CFSTR("date"), (CFStringRef)t);
	CHECK(label == same &&
	      MSG1(BOOL, label, "isEqual:", id, STR("date time")));
	CHECK(MSG1(BOOL, mak4_panel_clock_label(&clock, NULL, NULL),
	           "isEqual:", id, STR(" ")));
	mak4_panel_clock_label_clear(&clock);
	mak4_panel_clock_label_clear(&clock);
	CHECK(MSG1(BOOL, label, "isEqual:", id, STR("date time")));
	CHECK(MSG1(
		BOOL,
		mak4_panel_clock_label(&clock, CFSTR("new"), CFSTR("value")),
		"isEqual:", id, STR("new value")));
	mak4_panel_clock_label_clear(&clock);

	list[0] = dict1("id", STR("b"));
	list[1] = dict1("id", STR("gone"));
	list[2] = dict1("id", STR("a"));
	items = arr_of(list, 3);
	map = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(map, "a", a);
	mak4_put(map, "b", b);
	buttons = mak4_task_button_array(items, map);
	exp[0] = b;
	exp[1] = a;
	expected = arr_of(exp, 2);
	CHECK(MSG1(BOOL, buttons, "isEqual:", id, expected));
	empty = MSG(id, CLS("NSArray"), "array");
	CHECK(!mak4_count(mak4_task_button_array(
		empty, MSG(id, CLS("NSDictionary"), "dictionary"))));

	list[0] = dict1("bundleIdentifier", STR("com.apple.finder"));
	list[1] = dict1("bundleIdentifier", STR("other"));
	list[2] = dict1("role", STR("spacer"));
	counts = mak4_task_count_items(arr_of(list, 3));
	CHECK(counts.launcher && counts.tasks == 2);
	counts = mak4_task_count_items(empty);
	CHECK(!counts.launcher && !counts.tasks);

	objc_autoreleasePoolPop(pool);
	puts("PASS: frame identity, retained lifetime, invalid-update"
	     " recovery, scale/state/theme changes, clock values and AX "
	     "order");
	return 0;
}
