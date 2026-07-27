#import <AppKit/AppKit.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "presentation-cache.h"

struct mak4_task_counts
mak4_task_count_items(NSArray *items)
{
	struct mak4_task_counts counts = {0};
	NSDictionary *item;

	for (item in items) {
		if ([item[@"bundleIdentifier"] isEqual:@"com.apple.finder"])
			counts.launcher = 1;
		else
			++counts.tasks;
	}
	return counts;
}

int
mak4_task_frames_match(const struct mak4_task_frames *frames,
    const struct mak4_task_frame_key *key)
{
	const struct mak4_task_frame_key *previous = &frames->key;

	return frames->valid && previous->theme == key->theme &&
	    previous->state == key->state && previous->top == key->top &&
	    previous->width == key->width && previous->height == key->height &&
	    previous->scale == key->scale;
}

int
mak4_task_frames_set(struct mak4_task_frames *frames,
    const struct mak4_task_frame_key *key, CGImageRef normal,
    CGImageRef hover)
{
	CGImageRef sources[2] = {normal, hover};
	NSImage *images[2];
	NSImage *previous;
	NSSize size = NSMakeSize(key->width, key->height);
	unsigned i;

	if (!isfinite(key->width) || !isfinite(key->height) ||
	    key->width <= 0 || key->height <= 0 ||
	    (key->scale != 1 && key->scale != 2))
		return 0;
	@try {
		for (i = 0; i < 2; ++i) {
			previous = (__bridge NSImage *)frames->images[i];
			if (frames->sources[i] == sources[i] &&
			    (!sources[i] || NSEqualSizes(previous.size, size)))
				images[i] = previous;
			else
				images[i] = sources[i] ? [[NSImage alloc]
				    initWithCGImage:sources[i] size:size] : nil;
			if (sources[i] && !images[i])
				return 0;
		}
	} @catch (NSException *exception) {
		(void)exception;
		return 0;
	}
	for (i = 0; i < 2; ++i) {
		if (images[i])
			CFRetain((__bridge CFTypeRef)images[i]);
		if (frames->images[i])
			CFRelease(frames->images[i]);
		frames->images[i] = (__bridge CFTypeRef)images[i];
		frames->sources[i] = sources[i];
	}
	frames->key = *key;
	frames->valid = 1;
	return 1;
}

NSImage *
mak4_task_frames_image(const struct mak4_task_frames *frames, int hover)
{
	return (__bridge NSImage *)frames->images[!!hover];
}

void
mak4_task_frames_clear(struct mak4_task_frames *frames)
{
	unsigned i;

	for (i = 0; i < 2; ++i)
		if (frames->images[i])
			CFRelease(frames->images[i]);
	memset(frames, 0, sizeof(*frames));
}

NSArray *
mak4_task_button_array(NSArray *items, NSDictionary *buttons)
{
	NSMutableArray *result = [NSMutableArray new];
	NSDictionary *item;
	id button;

	for (item in items)
		if ((button = buttons[item[@"id"]]))
			[result addObject:button];
	return [result copy];
}

NSString *
mak4_panel_clock_label(struct mak4_clock_label *cache,
    CFStringRef date, CFStringRef time)
{
	NSString *label;

	if (!date)
		date = CFSTR("");
	if (!time)
		time = CFSTR("");
	if (cache->label && CFEqual(cache->date, date) &&
	    CFEqual(cache->time, time))
		return (__bridge NSString *)cache->label;
	label = [NSString stringWithFormat:@"%@ %@",
	    (__bridge NSString *)date, (__bridge NSString *)time];
	CFRetain(date);
	CFRetain(time);
	CFRetain((__bridge CFStringRef)label);
	mak4_panel_clock_label_clear(cache);
	cache->date = date;
	cache->time = time;
	cache->label = (__bridge CFStringRef)label;
	return label;
}

void
mak4_panel_clock_label_clear(struct mak4_clock_label *cache)
{
	if (cache->date)
		CFRelease(cache->date);
	if (cache->time)
		CFRelease(cache->time);
	if (cache->label)
		CFRelease(cache->label);
	memset(cache, 0, sizeof(*cache));
}
